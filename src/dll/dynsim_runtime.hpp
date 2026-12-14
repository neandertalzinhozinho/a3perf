#pragma once

#include "a3perf/config.hpp"
#include "a3perf/dyn_sim_engine.hpp"
#include "a3perf/job_system.hpp"
#include "a3perf/owner_evaluation.hpp"
#include "a3perf/types.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>

namespace a3perf {

class DynSimRuntime {
public:
    void reset();

    void tick(
        ProcessRole role,
        const SharedConfigPod& cfg,
        float avg_frame_ms,
        float p95_frame_ms,
        WorkerPool& workers,
        BudgetedCommandQueue& apply_queue);

    uint32_t groups_simulated() const noexcept { return simulated_.load(std::memory_order_relaxed); }
    uint32_t groups_suspended() const noexcept { return suspended_.load(std::memory_order_relaxed); }
    float current_view_distance() const noexcept { return current_vd_.load(std::memory_order_relaxed); }
    float current_object_distance() const noexcept { return current_obj_vd_.load(std::memory_order_relaxed); }
    float last_eval_ms() const noexcept { return last_eval_ms_.load(std::memory_order_relaxed); }
    uint32_t last_eval_count() const noexcept { return eval_count_.load(std::memory_order_relaxed); }

private:
    void tick_dynsim(
        ProcessRole role,
        const SharedConfigPod& cfg,
        WorkerPool& workers,
        BudgetedCommandQueue& apply_queue);

    void tick_auto_vd(
        ProcessRole role,
        const SharedConfigPod& cfg,
        float avg_frame_ms,
        float p95_frame_ms,
        BudgetedCommandQueue& apply_queue);

    struct TimedResult { DynSimEvalResult result; float elapsed_ms; };
    OwnerEvaluation<DynSimEngine, TimedResult> evaluation_;
    AutoViewDistanceController auto_vd_;

    std::atomic<uint32_t> simulated_{0};
    std::atomic<uint32_t> suspended_{0};
    std::atomic<uint32_t> eval_count_{0};
    std::atomic<float> last_eval_ms_{0.0f};
    std::atomic<float> current_vd_{1600.0f};
    std::atomic<float> current_obj_vd_{1200.0f};

    std::chrono::steady_clock::time_point last_dynsim_tp_{};
    std::chrono::steady_clock::time_point last_vd_tp_{};
    bool was_dynsim_enabled_ = false;
};

} // namespace a3perf
