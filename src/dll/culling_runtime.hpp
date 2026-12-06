#pragma once

#include "a3perf/config.hpp"
#include "a3perf/culling_engine.hpp"
#include "a3perf/job_system.hpp"
#include "a3perf/types.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>

namespace a3perf {

// Client-side bridge between Arma 3 engine (main thread) and CullingEngine (WorkerPool).
class CullingRuntime {
public:
    void reset();

    void tick(
        ProcessRole role,
        const SharedConfigPod& cfg,
        WorkerPool& workers,
        BudgetedCommandQueue& apply_queue);

    uint32_t last_tracked() const noexcept { return last_tracked_.load(std::memory_order_relaxed); }
    uint32_t last_culled() const noexcept { return last_culled_.load(std::memory_order_relaxed); }

private:
    void stream_terrain_and_occluders(const Vec3& cam_pos);

    CullingEngine engine_;
    std::atomic<bool> eval_in_flight_{false};
    std::atomic<uint32_t> last_tracked_{0};
    std::atomic<uint32_t> last_culled_{0};
    std::chrono::steady_clock::time_point last_eval_tp_{};
    Vec3 last_occluder_cam_pos_{1e9f, 1e9f, 0.0f};
    bool was_enabled_ = false;
};

} // namespace a3perf
