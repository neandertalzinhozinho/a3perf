#include "a3perf/dyn_sim_engine.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace a3perf {

// ---------------------------------------------------------------------------
// DynSimEngine
// ---------------------------------------------------------------------------
void DynSimEngine::reset() {
    states_.clear();
    epoch_ = 0;
}

DynSimEvalResult DynSimEngine::evaluate_parallel(
    WorkerPool& pool,
    const std::vector<Vec3>& viewer_positions,
    const std::vector<DynSimEntityInput>& entities,
    const DynSimParams& params) {

    DynSimEvalResult res{};
    ++epoch_;
    if (entities.empty() || viewer_positions.empty()) {
        return res;
    }

    // 1. Parallel nearest-viewer distance computation across WorkerPool
    std::vector<float> nearest_dist(entities.size(), std::numeric_limits<float>::max());
    pool.parallel_for(entities.size(), 32, [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            const Vec3 p = entities[i].pos;
            float best_d2 = std::numeric_limits<float>::max();
            for (const auto& vp : viewer_positions) {
                const float dx = p.x - vp.x;
                const float dy = p.y - vp.y;
                const float d2 = dx * dx + dy * dy;
                if (d2 < best_d2) best_d2 = d2;
            }
            nearest_dist[i] = std::sqrt(best_d2);
        }
    });

    // 2. Apply per-entity thresholds, combat grace, and spatial hysteresis
    for (size_t i = 0; i < entities.size(); ++i) {
        const auto& e = entities[i];
        auto& st = states_[e.id];
        st.last_seen_epoch = epoch_;

        if (e.in_combat) {
            st.last_combat_sec = params.now_sec;
        }

        const bool in_combat_grace = (params.now_sec - st.last_combat_sec) < params.combat_grace_sec;
        float base_radius = params.infantry_dist_m;
        if (e.is_air) {
            base_radius = params.air_dist_m;
        } else if (e.is_vehicle) {
            base_radius = params.vehicle_dist_m;
        }

        const float dist = nearest_dist[i];
        bool desired_sim = st.simulated;

        if (e.has_player || in_combat_grace) {
            desired_sim = true;
        } else if (st.simulated) {
            // Currently active -> require exceeding radius + hysteresis margin before suspending
            if (dist > (base_radius + params.hysteresis_margin_m)) {
                desired_sim = false;
            }
        } else {
            // Currently suspended -> wake immediately once within base_radius
            if (dist <= base_radius) {
                desired_sim = true;
            }
        }

        if (desired_sim != st.simulated) {
            st.simulated = desired_sim;
            res.diffs.push_back({e.id, desired_sim});
        }

        if (st.simulated) {
            ++res.simulated_count;
        } else {
            ++res.suspended_count;
        }
    }

    if ((epoch_ % 16) == 0) {
        for (auto it = states_.begin(); it != states_.end();) {
            if (it->second.last_seen_epoch != epoch_) {
                it = states_.erase(it);
            } else {
                ++it;
            }
        }
    }

    return res;
}

std::vector<DynSimDiff> DynSimEngine::enable_all() {
    std::vector<DynSimDiff> out;
    for (auto& [id, st] : states_) {
        if (!st.simulated) {
            st.simulated = true;
            out.push_back({id, true});
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// AutoViewDistanceController
// ---------------------------------------------------------------------------
void AutoViewDistanceController::reset(float initial_vd) {
    current_vd_ = initial_vd;
    current_obj_vd_ = initial_vd * 0.75f;
    last_applied_vd_ = -1.0f;
    ema_frame_ms_ = 16.6f;
    initialized_ = false;
}

AutoVdOutput AutoViewDistanceController::update(
    float avg_frame_ms, float p95_frame_ms, const AutoVdParams& params) {

    AutoVdOutput out{};
    const float safe_target_fps = std::clamp(params.target_fps, 20.0f, 165.0f);
    const float target_ms = 1000.0f / safe_target_fps;
    const float min_vd = std::max(300.0f, params.min_view_distance);
    const float max_vd = std::max(min_vd + 50.0f, params.max_view_distance);
    const float obj_ratio = std::clamp(params.object_distance_ratio, 0.4f, 1.0f);

    const float effective_ms = 0.75f * avg_frame_ms + 0.25f * p95_frame_ms;
    if (!initialized_) {
        initialized_ = true;
        ema_frame_ms_ = effective_ms;
        current_vd_ = std::clamp(current_vd_, min_vd, max_vd);
    } else {
        ema_frame_ms_ = 0.75f * ema_frame_ms_ + 0.25f * effective_ms;
    }

    const float error_ms = ema_frame_ms_ - target_ms;
    if (error_ms > params.deadband_ms) {
        // Main thread overloaded -> scale reduction proportionally up to max_step_down_m
        const float severity = std::clamp((error_ms - params.deadband_ms) / std::max(4.0f, target_ms * 0.5f), 0.15f, 1.0f);
        current_vd_ -= params.max_step_down_m * severity;
    } else if (error_ms < -params.deadband_ms) {
        // Headroom available -> recover smoothly up to max_step_up_m
        const float headroom = std::clamp((-error_ms - params.deadband_ms) / std::max(4.0f, target_ms * 0.5f), 0.15f, 1.0f);
        current_vd_ += params.max_step_up_m * headroom;
    }

    current_vd_ = std::clamp(current_vd_, min_vd, max_vd);
    // Quantize to 25 m steps to avoid spamming setViewDistance for sub-meter drift
    const float quantized_vd = std::round(current_vd_ / 25.0f) * 25.0f;
    const float quantized_obj = std::round((quantized_vd * obj_ratio) / 25.0f) * 25.0f;

    current_obj_vd_ = quantized_obj;
    out.view_distance = quantized_vd;
    out.object_distance = quantized_obj;

    if (last_applied_vd_ < 0.0f || std::fabs(quantized_vd - last_applied_vd_) >= 25.0f) {
        last_applied_vd_ = quantized_vd;
        out.changed = true;
    } else {
        out.changed = false;
    }

    return out;
}

} // namespace a3perf
