#include "culling_runtime.hpp"

#include "a3perf/logger.hpp"

#include <intercept.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <unordered_map>
#include <vector>

namespace a3perf {

void CullingRuntime::reset() {
    evaluation_.reset();
    last_tracked_.store(0, std::memory_order_relaxed);
    last_culled_.store(0, std::memory_order_relaxed);
    last_diffs_.store(0, std::memory_order_relaxed);
    last_eval_ms_.store(0.0f, std::memory_order_relaxed);
    eval_count_.store(0, std::memory_order_relaxed);
    last_eval_tp_ = {};
    last_log_tp_ = {};
    last_occluder_cam_pos_ = {1e9f, 1e9f, 0.0f};
    was_enabled_ = false;
}

void CullingRuntime::stream_terrain_and_occluders(const Vec3& cam_pos) {
    // 1. Lazily stream up to 16 uncached heightmap grid points around camera each tick
    auto& hm = evaluation_.engine().heightmap();
    const float cs = hm.cell_size();
    const int32_t cx0 = static_cast<int32_t>(std::floor(cam_pos.x / cs));
    const int32_t cy0 = static_cast<int32_t>(std::floor(cam_pos.y / cs));

    int budget = 16;
    constexpr int32_t kRadiusCells = 24; // 600 m radius around camera incrementally cached
    for (int32_t r = 0; r <= kRadiusCells && budget > 0; ++r) {
        for (int32_t dy = -r; dy <= r && budget > 0; ++dy) {
            for (int32_t dx = -r; dx <= r && budget > 0; ++dx) {
                if (std::abs(dx) != r && std::abs(dy) != r) continue;
                const int32_t gx = cx0 + dx;
                const int32_t gy = cy0 + dy;
                if (!hm.has_sample(gx, gy)) {
                    const float wx = static_cast<float>(gx) * cs;
                    const float wy = static_cast<float>(gy) * cs;
                    const float h = intercept::sqf::get_terrain_height_asl(intercept::types::vector2(wx, wy));
                    hm.set_sample(gx, gy, h);
                    --budget;
                }
            }
        }
    }

    // 2. Refresh nearby building/wall AABBs when camera has moved > 80 m
    const Vec3 d = cam_pos - last_occluder_cam_pos_;
    if (d.x * d.x + d.y * d.y >= 80.0f * 80.0f) {
        last_occluder_cam_pos_ = cam_pos;
        const std::vector<intercept::types::sqf_string> types = {"HOUSE", "BUILDING", "WALL", "BUNKER", "FORTRESS"};
        const auto objs = intercept::sqf::nearest_terrain_objects(
            intercept::types::vector3(cam_pos.x, cam_pos.y, cam_pos.z), types, 450.0f, false, true);

        std::vector<AABB> boxes;
        boxes.reserve(objs.size());
        for (const auto& obj : objs) {
            if (obj.is_null()) continue;
            const auto pos = intercept::sqf::get_pos_asl(obj);
            const auto bb = intercept::sqf::bounding_box_real(obj);
            const float dx_size = std::fabs(bb.max.x - bb.min.x);
            const float dy_size = std::fabs(bb.max.y - bb.min.y);
            const float dz_size = std::fabs(bb.max.z - bb.min.z);
            // Ignore tiny fences/props; keep meaningful occluders (>= 3m tall and >= 4m wide)
            if (dz_size < 3.0f || (dx_size < 4.0f && dy_size < 4.0f)) continue;

            // Conservative axis-aligned world bounds from model extents
            const float half_xy = 0.5f * std::max(dx_size, dy_size);
            AABB box{};
            box.min = {pos.x - half_xy, pos.y - half_xy, pos.z + bb.min.z};
            box.max = {pos.x + half_xy, pos.y + half_xy, pos.z + bb.max.z};
            boxes.push_back(box);
        }
        evaluation_.engine().occluders().rebuild(std::move(boxes));
    }
}

void CullingRuntime::tick(
    ProcessRole role,
    const SharedConfigPod& cfg,
    WorkerPool& workers,
    BudgetedCommandQueue& apply_queue) {

    const bool is_client = (role == ProcessRole::ClientSP || role == ProcessRole::ClientMP || role == ProcessRole::HostLAN);
    if (!is_client) return;

    const bool active = (cfg.enabled != 0) && (cfg.culling_enabled != 0);
    if (!active) {
        if (was_enabled_) {
            was_enabled_ = false;
            // Unhide any locally hidden units safely when user disables culling
            try {
                const auto units = intercept::sqf::all_units();
                for (const auto& u : units) {
                    if (!u.is_null() && !intercept::sqf::is_player(u)) {
                        intercept::sqf::hide_object(u, false);
                    }
                }
            } catch (...) {
            }
            evaluation_.reset();
            last_occluder_cam_pos_ = {1e9f, 1e9f, 0.0f};
            last_culled_.store(0, std::memory_order_relaxed);
        }
        return;
    }
    was_enabled_ = true;

    try {
        evaluation_.poll();
    } catch (...) {
        evaluation_.reset();
        last_occluder_cam_pos_ = {1e9f, 1e9f, 0.0f};
        Logger::instance().warn("culling", "Evaluation discarded after exception");
        return;
    }
    if (evaluation_.pending()) return;
    // Evaluate at ~10 Hz (every 100 ms) so main thread snapshot overhead stays tiny
    const auto now = std::chrono::steady_clock::now();
    if (last_eval_tp_.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - last_eval_tp_).count() < 100) {
        return;
    }
    last_eval_tp_ = now;

    CameraSnapshot cam{};
    auto unit_handles = std::make_shared<std::unordered_map<uint64_t, intercept::types::object>>();
    std::vector<CullUnitInput> inputs;

    try {
        const auto cam_agl = intercept::sqf::position_camera_to_world(intercept::types::vector3(0.0f, 0.0f, 0.0f));
        const float cam_terr = intercept::sqf::get_terrain_height_asl(intercept::types::vector2(cam_agl.x, cam_agl.y));
        cam.pos = {cam_agl.x, cam_agl.y, cam_terr + cam_agl.z};

        stream_terrain_and_occluders(cam.pos);

        const auto units = intercept::sqf::all_units();
        inputs.reserve(units.size());
        unit_handles->reserve(units.size());

        for (const auto& u : units) {
            if (u.is_null()) continue;
            // Use underlying game_data pointer address as stable per-mission object ID
            const uint64_t uid = u.get_hash();
            if (uid == 0) continue;

            const auto pos = intercept::sqf::get_pos_asl(u);
            CullUnitInput in{};
            in.id = uid;
            in.pos = {pos.x, pos.y, pos.z};
            in.is_player = intercept::sqf::is_player(u);
            in.in_vehicle = (intercept::sqf::vehicle(u) != u);
            const auto beh = intercept::sqf::behaviour(u);
            in.combat_alert = (beh == "COMBAT");

            (*unit_handles)[uid] = u;
            inputs.push_back(in);
        }
    } catch (...) {
        return;
    }

    CullingParams params{};
    params.min_safe_dist_m = cfg.culling_min_safe_dist_m;
    params.max_dist_m = cfg.culling_max_dist_m;
    params.hysteresis_frames = cfg.culling_hysteresis_frames;
    params.ray_step_m = cfg.culling_ray_step_m;

    evaluation_.start(workers, [&workers, cam, inputs = std::move(inputs), params](CullingEngine& engine) {
        return engine.evaluate_parallel(workers, cam, inputs, params);
    }, [this, &workers, &apply_queue, unit_handles](CullEvalResult res) {
        const float eval_ms = res.worker_elapsed_ms;
        const auto epoch = evaluation_.epoch();
        last_eval_ms_.store(eval_ms, std::memory_order_relaxed);
        last_tracked_.store(res.total_tracked, std::memory_order_relaxed);
        last_culled_.store(res.total_hidden, std::memory_order_relaxed);
        last_diffs_.store(static_cast<uint32_t>(res.diffs.size()), std::memory_order_relaxed);
        eval_count_.fetch_add(1, std::memory_order_relaxed);

        if (!res.diffs.empty()) {
            std::vector<std::function<void()>> cmds;
            cmds.reserve(res.diffs.size());
            for (const auto& d : res.diffs) {
                cmds.push_back([d, unit_handles, epoch]() {
                    if (epoch.expired()) return;
                    const auto it = unit_handles->find(d.id);
                    if (it != unit_handles->end() && !it->second.is_null()) {
                        try {
                            intercept::sqf::hide_object(it->second, d.should_hide);
                        } catch (...) {
                        }
                    }
                });
            }
            apply_queue.push_batch(cmds);
        }
        const auto now = std::chrono::steady_clock::now();
        // periodic log (30s) to prove offload is active without spam
        static std::atomic<uint64_t> s_last_log_ms{0};
        const uint64_t now_ms = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
        uint64_t prev = s_last_log_ms.load(std::memory_order_relaxed);
        if (now_ms - prev >= 30000 && s_last_log_ms.compare_exchange_strong(prev, now_ms)) {
            char msg[256];
            std::snprintf(msg, sizeof(msg),
                "Culling offload: tracked=%u hidden=%u diffs=%zu eval=%.2fms pool=%u apply_pending=%zu evals=%llu",
                res.total_tracked, res.total_hidden, res.diffs.size(), eval_ms,
                workers.thread_count(), apply_queue.pending_count(),
                static_cast<unsigned long long>(eval_count_.load(std::memory_order_relaxed)));
            Logger::instance().info("CullingRT", msg);
        }
    });
}

} // namespace a3perf
