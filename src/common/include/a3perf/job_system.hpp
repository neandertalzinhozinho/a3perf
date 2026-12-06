#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <mutex>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace a3perf {

// Double-buffered snapshot container:
// Main thread writes to back buffer and calls publish(), workers safely copy/read front buffer.
template <typename T>
class DoubleBuffer {
public:
    T& write_buffer() noexcept {
        return buffers_[1 - front_index_.load(std::memory_order_relaxed)];
    }

    void publish() {
        std::lock_guard<std::mutex> lock(read_mutex_);
        const int next_front = 1 - front_index_.load(std::memory_order_relaxed);
        front_index_.store(next_front, std::memory_order_release);
        ++generation_;
    }

    uint64_t read_copy(T& out) const {
        std::lock_guard<std::mutex> lock(read_mutex_);
        out = buffers_[front_index_.load(std::memory_order_acquire)];
        return generation_;
    }

    uint64_t generation() const noexcept {
        std::lock_guard<std::mutex> lock(read_mutex_);
        return generation_;
    }

private:
    T buffers_[2]{};
    std::atomic<int> front_index_{0};
    mutable std::mutex read_mutex_;
    uint64_t generation_ = 0;
};

struct BudgetDrainResult {
    uint32_t executed = 0;
    uint32_t remaining = 0;
    float elapsed_ms = 0.0f;
};

// MPSC command queue drained on the main thread strictly within a per-frame time budget.
class BudgetedCommandQueue {
public:
    void push(std::function<void()> cmd);
    void push_batch(std::vector<std::function<void()>>& cmds);

    // Executes queued commands until queue is empty or budget_ms is reached.
    // Always executes at least 1 command if the queue is non-empty so progress is guaranteed.
    BudgetDrainResult drain(float budget_ms);

    size_t pending_count() const;
    void clear();

private:
    mutable std::mutex mutex_;
    std::deque<std::function<void()>> queue_;
};

// Dedicated multi-core worker thread pool with optional Windows CPU affinity mask.
class WorkerPool {
public:
    WorkerPool() = default;
    ~WorkerPool();

    WorkerPool(const WorkerPool&) = delete;
    WorkerPool& operator=(const WorkerPool&) = delete;

    // Starts `thread_count` workers (0 = auto: hardware_concurrency - 1, min 2).
    // If affinity_mask != 0, pins each worker to that mask (or spreads across its set bits).
    void start(uint32_t thread_count = 0, uint64_t affinity_mask = 0);
    void stop();

    uint32_t thread_count() const noexcept { return static_cast<uint32_t>(workers_.size()); }
    bool is_running() const noexcept { return running_.load(std::memory_order_acquire); }

    template <typename Fn>
    auto submit(Fn&& fn) -> std::future<std::invoke_result_t<Fn>> {
        using R = std::invoke_result_t<Fn>;
        auto task = std::make_shared<std::packaged_task<R()>>(std::forward<Fn>(fn));
        auto fut = task->get_future();
        enqueue([task = std::move(task)]() { (*task)(); });
        return fut;
    }

    void enqueue(std::function<void()> task);

    // Splits [0, count) into chunks and runs `fn(begin, end)` across all worker threads,
    // waiting until all chunks complete.
    void parallel_for(size_t count, size_t min_grain, const std::function<void(size_t, size_t)>& fn);

private:
    void worker_loop(uint32_t worker_idx, uint64_t affinity_mask);

    std::vector<std::thread> workers_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> tasks_;
    std::atomic<bool> running_{false};
};

} // namespace a3perf
