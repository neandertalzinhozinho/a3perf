#pragma once

#include "a3perf/config.hpp"
#include "a3perf/hc_balancer.hpp"
#include "a3perf/ipc.hpp"
#include "a3perf/job_system.hpp"
#include "a3perf/types.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <unordered_map>

namespace a3perf {

// Engine-facing runtime coordinator for Headless Clients and Dedicated/HostLAN Server.
// Snapshots groups on main thread, runs HcBalancer in WorkerPool, applies setGroupOwner in BudgetedCommandQueue.
class HcRuntime {
public:
    void reset();

    // Call periodically from intercept::on_frame()
    void tick(
        ProcessRole role,
        const SharedConfigPod& cfg,
        float current_fps,
        float current_frame_ms,
        IpcChannel& ipc,
        WorkerPool& workers,
        BudgetedCommandQueue& apply_queue);

private:
    void tick_headless_client(float fps, float frame_ms, IpcChannel& ipc);
    void tick_server(
        const SharedConfigPod& cfg,
        float fps,
        float frame_ms,
        IpcChannel& ipc,
        WorkerPool& workers,
        BudgetedCommandQueue& apply_queue);

    std::chrono::steady_clock::time_point last_hc_pub_{};
    std::chrono::steady_clock::time_point last_rebalance_{};
    std::atomic<bool> balance_in_flight_{false};
    uint32_t total_transferred_ = 0;
    uint32_t total_rebalances_ = 0;
    int32_t hc_slot_index_ = -1;
    std::unordered_map<uint64_t, double> last_transfer_time_;
};

} // namespace a3perf
