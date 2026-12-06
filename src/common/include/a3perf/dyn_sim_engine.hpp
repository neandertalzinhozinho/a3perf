#pragma once

#include "a3perf/job_system.hpp"
#include "a3perf/types.hpp"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace a3perf {

struct DynSimEntityInput {
    uint64_t id = 0;
    Vec3 pos{};
    bool is_vehicle = false;
    bool is_air = false;
    bool has_player = false;
    bool in_combat = false;
};

struct DynSimParams {
    float infantry_dist_m = 950.0f;
    float vehicle_dist_m = 1600.0f;
    float air_dist_m = 3200.0f;
    float hysteresis_margin_m = 120.0f; // Extra buffer before suspending again
    double combat_grace_sec = 30.0;
    double now_sec = 0.0;
};

struct DynSimDiff {
    uint64_t id = 0;
    bool enable_simulation = true;
};

struct DynSimEvalResult {
    std::vector<DynSimDiff> diffs;
    uint32_t simulated_count = 0;
    uint32_t suspended_count = 0;
};

class DynSimEngine {
public:
    void reset();

    DynSimEvalResult evaluate_parallel(
        WorkerPool& pool,
        const std::vector<Vec3>& viewer_positions,
        const std::vector<DynSimEntityInput>& entities,
        const DynSimParams& params);

    std::vector<DynSimDiff> enable_all();

private:
    struct EntityState {
        bool simulated = true;
        double last_combat_sec = -1000.0;
        uint64_t last_seen_epoch = 0;
    };

    std::unordered_map<uint64_t, EntityState> states_;
    uint64_t epoch_ = 0;
};

struct AutoVdParams {
    float target_fps = 60.0f;
    float min_view_distance = 800.0f;
    float max_view_distance = 2600.0f;
    float object_distance_ratio = 0.75f;
    float deadband_ms = 1.2f;       // Avoid jitter near target frame time
    float max_step_down_m = 120.0f; // Fast relief under heavy combat spike
    float max_step_up_m = 45.0f;    // Gentle recovery when frame time stabilizes
};

struct AutoVdOutput {
    float view_distance = 1600.0f;
    float object_distance = 1200.0f;
    bool changed = false;
};

// Smooth, anti-oscillation dynamic View Distance / Object View Distance controller.
class AutoViewDistanceController {
public:
    void reset(float initial_vd = 1600.0f);

    // Call periodically (e.g. every 0.5 s) with smoothed main-thread avg frame time (ms).
    AutoVdOutput update(float avg_frame_ms, float p95_frame_ms, const AutoVdParams& params);

    float current_view_distance() const noexcept { return current_vd_; }
    float current_object_distance() const noexcept { return current_obj_vd_; }

private:
    float current_vd_ = 1600.0f;
    float current_obj_vd_ = 1200.0f;
    float last_applied_vd_ = -1.0f;
    float ema_frame_ms_ = 16.6f;
    bool initialized_ = false;
};

} // namespace a3perf
