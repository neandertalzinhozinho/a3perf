#include "a3perf/job_system.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <algorithm>
#include <latch>

namespace a3perf {

void BudgetedCommandQueue::push(std::function<void()> cmd) {
    std::lock_guard<std::mutex> lock(mutex_);
    queue_.push_back(std::move(cmd));
}

void BudgetedCommandQueue::push_batch(std::vector<std::function<void()>>& cmds) {
    if (cmds.empty()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& c : cmds) {
        queue_.push_back(std::move(c));
    }
    cmds.clear();
}

BudgetDrainResult BudgetedCommandQueue::drain(float budget_ms) {
    BudgetDrainResult res{};
    const auto start = std::chrono::steady_clock::now();

    for (;;) {
        std::function<void()> cmd;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (queue_.empty()) {
                res.remaining = 0;
                break;
            }
            cmd = std::move(queue_.front());
            queue_.pop_front();
        }

        if (cmd) {
            cmd();
            ++res.executed;
        }

        const float elapsed = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        res.elapsed_ms = elapsed;

        if (elapsed >= budget_ms) {
            std::lock_guard<std::mutex> lock(mutex_);
            res.remaining = static_cast<uint32_t>(queue_.size());
            break;
        }
    }

    res.elapsed_ms = std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    return res;
}

size_t BudgetedCommandQueue::pending_count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size();
}

void BudgetedCommandQueue::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    queue_.clear();
}

WorkerPool::~WorkerPool() {
    stop();
}

void WorkerPool::start(uint32_t thread_count, uint64_t affinity_mask) {
    if (running_.load(std::memory_order_acquire)) {
        return;
    }

    if (thread_count == 0) {
        const uint32_t hw = std::thread::hardware_concurrency();
        thread_count = (hw > 2) ? (hw - 1) : 2;
    }
    thread_count = std::clamp(thread_count, 1u, 32u);

    running_.store(true, std::memory_order_release);
    workers_.reserve(thread_count);
    for (uint32_t i = 0; i < thread_count; ++i) {
        workers_.emplace_back(&WorkerPool::worker_loop, this, i, affinity_mask);
    }
}

void WorkerPool::stop() {
    if (!running_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    cv_.notify_all();
    for (auto& t : workers_) {
        if (t.joinable()) {
            t.join();
        }
    }
    workers_.clear();
    std::lock_guard<std::mutex> lock(mutex_);
    tasks_.clear();
}

void WorkerPool::enqueue(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        tasks_.push_back(std::move(task));
    }
    cv_.notify_one();
}

void WorkerPool::parallel_for(size_t count, size_t min_grain, const std::function<void(size_t, size_t)>& fn) {
    if (count == 0) return;
    if (min_grain == 0) min_grain = 1;

    const size_t num_workers = workers_.size();
    if (!running_.load(std::memory_order_acquire) || num_workers <= 1 || count <= min_grain) {
        fn(0, count);
        return;
    }

    const size_t max_chunks = std::min(num_workers, (count + min_grain - 1) / min_grain);
    const size_t chunk_size = (count + max_chunks - 1) / max_chunks;

    std::atomic<size_t> remaining{max_chunks};
    std::mutex done_mtx;
    std::condition_variable done_cv;

    for (size_t c = 0; c < max_chunks; ++c) {
        const size_t begin = c * chunk_size;
        const size_t end = std::min(count, begin + chunk_size);
        if (begin >= end) {
            if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                std::lock_guard<std::mutex> lk(done_mtx);
                done_cv.notify_one();
            }
            continue;
        }
        enqueue([begin, end, &fn, &remaining, &done_mtx, &done_cv]() {
            fn(begin, end);
            if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                std::lock_guard<std::mutex> lk(done_mtx);
                done_cv.notify_one();
            }
        });
    }

    std::unique_lock<std::mutex> lk(done_mtx);
    done_cv.wait(lk, [&]() { return remaining.load(std::memory_order_acquire) == 0; });
}

void WorkerPool::worker_loop(uint32_t worker_idx, uint64_t affinity_mask) {
    if (affinity_mask != 0) {
        SetThreadAffinityMask(GetCurrentThread(), static_cast<DWORD_PTR>(affinity_mask));
    }
    (void)worker_idx;

    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() {
                return !running_.load(std::memory_order_acquire) || !tasks_.empty();
            });
            if (!running_.load(std::memory_order_acquire) && tasks_.empty()) {
                return;
            }
            if (tasks_.empty()) continue;
            task = std::move(tasks_.front());
            tasks_.pop_front();
        }
        if (task) {
            task();
        }
    }
}

} // namespace a3perf
