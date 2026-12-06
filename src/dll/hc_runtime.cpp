#include "hc_runtime.hpp"

#include "a3perf/logger.hpp"

#include <intercept.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

namespace a3perf {

void HcRuntime::reset() {
    last_hc_pub_ = {};
    last_rebalance_ = {};
    balance_in_flight_.store(false, std::memory_order_release);
    total_transferred_ = 0;
    total_rebalances_ = 0;
    last_transfer_time_.clear();
}

void HcRuntime::tick(
    ProcessRole role,
    const SharedConfigPod& cfg,
    float current_fps,
    float current_frame_ms,
    IpcChannel& ipc,
    WorkerPool& workers,
    BudgetedCommandQueue& apply_queue) {

    if (!cfg.enabled || !cfg.hc_enabled) return;

    if (role == ProcessRole::HeadlessClient) {
        tick_headless_client(current_fps, current_frame_ms, ipc);
    } else if (role == ProcessRole::DedicatedServer || role == ProcessRole::HostLAN) {
        tick_server(cfg, current_fps, current_frame_ms, ipc, workers, apply_queue);
    }
}

void HcRuntime::tick_headless_client(float fps, float frame_ms, IpcChannel& ipc) {
    const auto now = std::chrono::steady_clock::now();
    if (last_hc_pub_.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - last_hc_pub_).count() < 1000) {
        return;
    }
    last_hc_pub_ = now;

    const DWORD pid = GetCurrentProcessId();
    // Claim an IPC HC slot stably by PID
    if (hc_slot_index_ < 0) {
        SharedServerSlot srv{};
        SharedHcSlot hcs[kMaxHeadlessClients]{};
        ipc.read_cluster(srv, hcs);
        const uint64_t now_ms = IpcChannel::now_epoch_ms();
        for (uint32_t i = 0; i < kMaxHeadlessClients; ++i) {
            if (hcs[i].pid == pid || !hcs[i].active || (now_ms - hcs[i].heartbeat_ms) > 5000) {
                hc_slot_index_ = static_cast<int32_t>(i);
                break;
            }
        }
        if (hc_slot_index_ < 0) hc_slot_index_ = 0;
    }

    int32_t owner_id = -1;
    uint32_t local_groups = 0;
    uint32_t local_units = 0;
    try {
        owner_id = static_cast<int32_t>(std::lround(intercept::sqf::client_owner()));
        const auto groups = intercept::sqf::all_groups();
        for (const auto& g : groups) {
            if (intercept::sqf::local(g)) {
                ++local_groups;
                local_units += static_cast<uint32_t>(intercept::sqf::units(g).size());
            }
        }
    } catch (...) {
        return;
    }

    SharedHcSlot slot{};
    slot.pid = pid;
    slot.owner_id = owner_id;
    slot.fps = fps;
    slot.frame_time_ms = frame_ms;
    slot.local_groups = local_groups;
    slot.local_units = local_units;
    slot.heartbeat_ms = IpcChannel::now_epoch_ms();
    slot.active = 1;
    ipc.publish_hc_slot(static_cast<uint32_t>(hc_slot_index_), slot);
}

void HcRuntime::tick_server(
    const SharedConfigPod& cfg,
    float fps,
    float frame_ms,
    IpcChannel& ipc,
    WorkerPool& workers,
    BudgetedCommandQueue& apply_queue) {

    const auto now = std::chrono::steady_clock::now();
    const float interval_ms = std::max(1000.0f, cfg.hc_rebalance_interval_sec * 1000.0f);
    if (last_rebalance_.time_since_epoch().count() != 0 &&
        std::chrono::duration<float, std::milli>(now - last_rebalance_).count() < interval_ms) {
        return;
    }
    if (balance_in_flight_.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    last_rebalance_ = now;

    // 1. Read live HC cluster slots from IPC
    SharedServerSlot srv_slot{};
    SharedHcSlot hcs_raw[kMaxHeadlessClients]{};
    ipc.read_cluster(srv_slot, hcs_raw);

    const uint64_t now_ms = IpcChannel::now_epoch_ms();
    std::vector<HcNodeState> hc_nodes;
    for (uint32_t i = 0; i < kMaxHeadlessClients; ++i) {
        if (hcs_raw[i].active && hcs_raw[i].owner_id > 2 && (now_ms - hcs_raw[i].heartbeat_ms) <= 6000) {
            hc_nodes.push_back({hcs_raw[i].owner_id, hcs_raw[i].fps, true});
        }
    }

    // 2. Main-thread lightweight snapshot of players and AI groups
    std::vector<intercept::types::vector3> player_positions;
    auto group_handles = std::make_shared<std::vector<intercept::types::group>>();
    std::vector<AiGroupInfo> group_infos;

    const double now_sec = static_cast<double>(now_ms) * 0.001;

    try {
        const auto players = intercept::sqf::all_players();
        player_positions.reserve(players.size());
        for (const auto& p : players) {
            player_positions.push_back(intercept::sqf::get_pos_asl(p));
        }

        const auto all_grps = intercept::sqf::all_groups();
        group_handles->reserve(all_grps.size());
        group_infos.reserve(all_grps.size());

        for (size_t idx = 0; idx < all_grps.size(); ++idx) {
            const auto& g = all_grps[idx];
            const auto units = intercept::sqf::units(g);
            if (units.empty()) continue;

            bool has_player = false;
            bool in_combat = false;
            float nearest_sq = 1e12f;

            for (const auto& u : units) {
                if (intercept::sqf::is_player(u)) {
                    has_player = true;
                    break;
                }
            }

            if (!has_player) {
                const auto leader = intercept::sqf::leader(g);
                if (!leader.is_null()) {
                    const auto lpos = intercept::sqf::get_pos_asl(leader);
                    for (const auto& pp : player_positions) {
                        const float dx = lpos.x - pp.x;
                        const float dy = lpos.y - pp.y;
                        const float d2 = dx * dx + dy * dy;
                        if (d2 < nearest_sq) nearest_sq = d2;
                    }
                    const auto beh = intercept::sqf::behaviour(leader);
                    if (beh == "COMBAT" || beh == "STEALTH") {
                        in_combat = true;
                    }
                }
            }

            const uint64_t handle_idx = static_cast<uint64_t>(group_handles->size());
            group_handles->push_back(g);

            AiGroupInfo info{};
            info.group_id = handle_idx;
            info.current_owner_id = static_cast<int32_t>(std::lround(intercept::sqf::group_owner(g)));
            info.unit_count = static_cast<uint32_t>(units.size());
            info.nearest_player_dist_m = std::sqrt(nearest_sq);
            info.in_combat = in_combat;
            info.has_player = has_player;
            info.pinned_to_server = false;
            const auto lt_it = last_transfer_time_.find(handle_idx);
            info.last_transfer_time_sec = (lt_it != last_transfer_time_.end()) ? lt_it->second : -1000.0;
            group_infos.push_back(info);
        }
    } catch (...) {
        balance_in_flight_.store(false, std::memory_order_release);
        return;
    }

    // Publish server telemetry slot to IPC
    SharedServerSlot srv_out{};
    srv_out.pid = GetCurrentProcessId();
    srv_out.fps = fps;
    srv_out.frame_time_ms = frame_ms;
    srv_out.total_ai_groups = static_cast<uint32_t>(group_infos.size());
    srv_out.transferred_groups = total_transferred_;
    srv_out.rebalances_count = total_rebalances_;
    srv_out.heartbeat_ms = now_ms;
    srv_out.active = 1;
    ipc.publish_server_slot(srv_out);

    if (hc_nodes.empty() || group_infos.empty()) {
        balance_in_flight_.store(false, std::memory_order_release);
        return;
    }

    HcBalanceParams params{};
    params.min_fps_threshold = cfg.hc_min_fps_threshold;
    params.max_load_imbalance = cfg.hc_max_load_imbalance;
    params.transfer_cooldown_sec = 15.0;
    params.now_sec = now_sec;
    params.max_transfers_per_cycle = 8;

    // 3. Run balancer off the main thread in WorkerPool
    workers.enqueue([this, hc_nodes = std::move(hc_nodes), group_infos = std::move(group_infos),
                     params, group_handles, &apply_queue]() {
        const auto transfers = HcBalancer::compute_transfers(hc_nodes, group_infos, params);
        if (!transfers.empty()) {
            std::vector<std::function<void()>> cmds;
            cmds.reserve(transfers.size());
            for (const auto& t : transfers) {
                cmds.push_back([this, t, group_handles, now_sec = params.now_sec]() {
                    if (t.group_id < group_handles->size()) {
                        try {
                            const auto& g = (*group_handles)[static_cast<size_t>(t.group_id)];
                            if (!g.is_null() && intercept::sqf::set_group_owner(g, t.target_owner_id)) {
                                ++total_transferred_;
                                last_transfer_time_[t.group_id] = now_sec;
                            }
                        } catch (...) {
                        }
                    }
                });
            }
            ++total_rebalances_;
            apply_queue.push_batch(cmds);
        }
        balance_in_flight_.store(false, std::memory_order_release);
    });
}

} // namespace a3perf
