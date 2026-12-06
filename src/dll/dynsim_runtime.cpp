#include "dynsim_runtime.hpp"

#include "a3perf/ipc.hpp"

#include <intercept.hpp>

#include <memory>
#include <unordered_map>
#include <vector>

namespace a3perf {

void DynSimRuntime::reset() {
    dynsim_.reset();
    auto_vd_.reset(1600.0f);
    dynsim_in_flight_.store(false, std::memory_order_release);
    simulated_.store(0, std::memory_order_relaxed);
    suspended_.store(0, std::memory_order_relaxed);
    current_vd_.store(1600.0f, std::memory_order_relaxed);
    current_obj_vd_.store(1200.0f, std::memory_order_relaxed);
    last_dynsim_tp_ = {};
    last_vd_tp_ = {};
    was_dynsim_enabled_ = false;
}

void DynSimRuntime::tick(
    ProcessRole role,
    const SharedConfigPod& cfg,
    float avg_frame_ms,
    float p95_frame_ms,
    WorkerPool& workers,
    BudgetedCommandQueue& apply_queue) {

    tick_dynsim(role, cfg, workers, apply_queue);
    tick_auto_vd(role, cfg, avg_frame_ms, p95_frame_ms, apply_queue);
}

void DynSimRuntime::tick_dynsim(
    ProcessRole role,
    const SharedConfigPod& cfg,
    WorkerPool& workers,
    BudgetedCommandQueue& apply_queue) {

    // Dynamic simulation authority lives on SP client, HostLAN, or DedicatedServer
    const bool authoritative =
        (role == ProcessRole::ClientSP || role == ProcessRole::HostLAN || role == ProcessRole::DedicatedServer);
    if (!authoritative) return;

    const bool active = (cfg.enabled != 0) && (cfg.dynsim_enabled != 0);
    if (!active) {
        if (was_dynsim_enabled_) {
            was_dynsim_enabled_ = false;
            try {
                const auto units = intercept::sqf::all_units();
                for (const auto& u : units) {
                    if (!u.is_null()) intercept::sqf::enable_simulation(u, true);
                }
            } catch (...) {
            }
            dynsim_.enable_all();
            suspended_.store(0, std::memory_order_relaxed);
        }
        return;
    }

    if (!was_dynsim_enabled_) {
        was_dynsim_enabled_ = true;
        try {
            intercept::sqf::enable_dynamic_simulation_system(true);
        } catch (...) {
        }
    }

    const auto now = std::chrono::steady_clock::now();
    if (last_dynsim_tp_.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - last_dynsim_tp_).count() < 1000) {
        return;
    }
    if (dynsim_in_flight_.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    last_dynsim_tp_ = now;

    std::vector<Vec3> viewers;
    std::vector<DynSimEntityInput> entities;
    auto group_map = std::make_shared<std::unordered_map<uint64_t, intercept::types::group>>();

    try {
        const auto players = intercept::sqf::all_players();
        for (const auto& p : players) {
            if (!p.is_null()) {
                const auto pos = intercept::sqf::get_pos_asl(p);
                viewers.push_back({pos.x, pos.y, pos.z});
            }
        }
        if (viewers.empty() && role == ProcessRole::ClientSP) {
            const auto cam = intercept::sqf::position_camera_to_world(intercept::types::vector3(0, 0, 0));
            viewers.push_back({cam.x, cam.y, cam.z});
        }

        const auto groups = intercept::sqf::all_groups();
        entities.reserve(groups.size());
        group_map->reserve(groups.size());

        for (const auto& g : groups) {
            if (g.is_null()) continue;
            const auto units = intercept::sqf::units(g);
            if (units.empty()) continue;

            const uint64_t gid = g.get_hash();
            if (gid == 0) continue;

            bool has_player = false;
            bool is_vehicle = false;
            bool is_air = false;
            for (const auto& u : units) {
                if (intercept::sqf::is_player(u)) {
                    has_player = true;
                    break;
                }
                const auto veh = intercept::sqf::vehicle(u);
                if (veh != u) {
                    is_vehicle = true;
                    if (intercept::sqf::is_kind_of(veh, "Air")) {
                        is_air = true;
                    }
                }
            }

            const auto leader = intercept::sqf::leader(g);
            if (leader.is_null()) continue;
            const auto lpos = intercept::sqf::get_pos_asl(leader);
            const auto beh = intercept::sqf::behaviour(leader);

            DynSimEntityInput in{};
            in.id = gid;
            in.pos = {lpos.x, lpos.y, lpos.z};
            in.has_player = has_player;
            in.is_vehicle = is_vehicle;
            in.is_air = is_air;
            in.in_combat = (beh == "COMBAT");

            (*group_map)[gid] = g;
            entities.push_back(in);
        }
    } catch (...) {
        dynsim_in_flight_.store(false, std::memory_order_release);
        return;
    }

    DynSimParams params{};
    params.infantry_dist_m = cfg.dynsim_infantry_dist_m;
    params.vehicle_dist_m = cfg.dynsim_vehicle_dist_m;
    params.air_dist_m = cfg.dynsim_vehicle_dist_m * 2.0f;
    params.combat_grace_sec = cfg.dynsim_combat_grace_sec;
    params.now_sec = static_cast<double>(IpcChannel::now_epoch_ms()) * 0.001;

    workers.enqueue([this, &workers, viewers = std::move(viewers), entities = std::move(entities),
                     params, group_map, &apply_queue]() {
        const auto res = dynsim_.evaluate_parallel(workers, viewers, entities, params);
        simulated_.store(res.simulated_count, std::memory_order_relaxed);
        suspended_.store(res.suspended_count, std::memory_order_relaxed);

        if (!res.diffs.empty()) {
            std::vector<std::function<void()>> cmds;
            cmds.reserve(res.diffs.size());
            for (const auto& d : res.diffs) {
                cmds.push_back([d, group_map]() {
                    const auto it = group_map->find(d.id);
                    if (it != group_map->end() && !it->second.is_null()) {
                        try {
                            const auto& g = it->second;
                            intercept::sqf::enable_dynamic_simulation(g, !d.enable_simulation);
                            const auto units = intercept::sqf::units(g);
                            for (const auto& u : units) {
                                if (!u.is_null() && !intercept::sqf::is_player(u)) {
                                    intercept::sqf::enable_simulation(u, d.enable_simulation);
                                }
                            }
                        } catch (...) {
                        }
                    }
                });
            }
            apply_queue.push_batch(cmds);
        }

        dynsim_in_flight_.store(false, std::memory_order_release);
    });
}

void DynSimRuntime::tick_auto_vd(
    ProcessRole role,
    const SharedConfigPod& cfg,
    float avg_frame_ms,
    float p95_frame_ms,
    BudgetedCommandQueue& apply_queue) {

    const bool is_client = (role == ProcessRole::ClientSP || role == ProcessRole::ClientMP || role == ProcessRole::HostLAN);
    if (!is_client || !cfg.enabled || !cfg.auto_vd_enabled || avg_frame_ms <= 0.1f) {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (last_vd_tp_.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - last_vd_tp_).count() < 500) {
        return;
    }
    last_vd_tp_ = now;

    AutoVdParams params{};
    params.target_fps = cfg.target_fps;
    params.min_view_distance = cfg.min_view_distance;
    params.max_view_distance = cfg.max_view_distance;
    params.object_distance_ratio = cfg.object_distance_ratio;

    const auto out = auto_vd_.update(avg_frame_ms, p95_frame_ms, params);
    current_vd_.store(out.view_distance, std::memory_order_relaxed);
    current_obj_vd_.store(out.object_distance, std::memory_order_relaxed);

    if (out.changed) {
        const float vd = out.view_distance;
        const float obj_vd = out.object_distance;
        apply_queue.push([vd, obj_vd]() {
            try {
                intercept::sqf::set_view_distance(vd);
                intercept::sqf::set_object_view_distance(obj_vd);
            } catch (...) {
            }
        });
    }
}

} // namespace a3perf
