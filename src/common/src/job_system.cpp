#include "a3perf/job_system.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <exception>
#include <latch>
#include <memory>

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
    {
        // Synchronize the predicate change with worker_loop's check-and-wait.
        // Release before notifying and joining so workers can drain the queue.
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_.exchange(false, std::memory_order_acq_rel)) return;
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
    if (!running_.load(std::memory_order_acquire) || num_workers == 0 || count <= min_grain) {
        fn(0, count);
        return;
    }

    // Work-helping with HEAP-shared state (P0 fix): the previous version captured
    // stack locals by reference in every enqueued copy and required ALL copies to run
    // (participants == num_workers+1). When called FROM a pool worker (the real
    // culling/dynsim path) or nested, a leftover copy could execute after return on
    // destroyed stack frames (reproduced crash 0xC0000409). Now: state lives in a
    // shared_ptr captured BY VALUE, completion is counted by CHUNKS (not copies),
    // and a late copy that starts after completion just sees index >= num_chunks
    // and exits harmlessly on heap state.
    const size_t participants = num_workers + 1;
    const size_t max_chunks_by_grain = (count + min_grain - 1) / min_grain;
    const size_t max_chunks = std::max<size_t>(1, std::min(participants, max_chunks_by_grain));
    const size_t chunk_size = (count + max_chunks - 1) / max_chunks;
    const size_t num_chunks = (count + chunk_size - 1) / chunk_size;
    if (num_chunks <= 1) {
        fn(0, count);
        return;
    }

    struct PfState {
        std::atomic<size_t> next{0};
        std::atomic<int64_t> remaining_chunks{0};
        std::function<void(size_t, size_t)> fn;
        size_t count = 0;
        size_t chunk_size = 1;
        size_t num_chunks = 0;
        std::exception_ptr eptr;
        std::mutex mu;
        std::condition_variable cv;
    };
    auto st = std::make_shared<PfState>();
    st->fn = fn;
    st->count = count;
    st->chunk_size = chunk_size;
    st->num_chunks = num_chunks;
    st->remaining_chunks.store(static_cast<int64_t>(num_chunks), std::memory_order_relaxed);

    auto work_loop = [st]() {
        for (;;) {
            const size_t index = st->next.fetch_add(1, std::memory_order_relaxed);
            if (index >= st->num_chunks) break;
            const size_t begin = index * st->chunk_size;
            const size_t end = std::min(st->count, begin + st->chunk_size);
            try {
                st->fn(begin, end);
            } catch (...) {
                std::lock_guard<std::mutex> lk(st->mu);
                if (!st->eptr) st->eptr = std::current_exception();
            }
            if (st->remaining_chunks.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                std::lock_guard<std::mutex> lk(st->mu);
                st->cv.notify_all();
            }
        }
    };

    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (size_t i = 0; i < num_workers; ++i) {
            tasks_.emplace_back([work_loop]() { work_loop(); });
        }
    }
    cv_.notify_all();

    // Caller participates (was idle before).
    work_loop();

    {
        std::unique_lock<std::mutex> lk(st->mu);
        st->cv.wait(lk, [&]() { return st->remaining_chunks.load(std::memory_order_acquire) <= 0; });
    }

    std::exception_ptr to_rethrow;
    {
        std::lock_guard<std::mutex> lk(st->mu);
        to_rethrow = st->eptr;
    }
    if (to_rethrow) std::rethrow_exception(to_rethrow);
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
