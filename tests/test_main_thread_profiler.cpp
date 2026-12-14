#include "a3perf/main_thread_profiler.hpp"
#include "a3perf/present_wait_timer.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

static int fail(const char* msg) {
    std::fprintf(stderr, "[FAIL] %s\n", msg);
    return 1;
}

int main() {
    using namespace a3perf;
    {
        PresentWaitTimer timer;
        using Scope = PresentWaitTimer::Scope;
        Scope(timer, 0, 7).finish(1, 100);
        Scope(timer, 7, 8).finish(1, 100);
        if (timer.drain()) return fail("unknown or worker wait counted");
        {
            Scope outer(timer, 7, 7);
            Scope nested(timer, 7, 7);
            if (!outer || nested) return fail("nested wait acquired timing");
            nested.finish(15, 25);
            outer.finish(10, 40);
            outer.finish(10, 40);
        }
        { Scope interrupted(timer, 7, 7); }
        Scope(timer, 7, 7).finish(50, 40);
        Scope(timer, 7, 7).finish(50, 55);
        if (timer.drain() != 35 || timer.drain()) return fail("wait intervals double counted or lost");
    }

    std::atomic<uint32_t> target_tid{0};
    std::atomic<bool> stop_worker{false};

    std::thread busy_thread([&]() {
        target_tid.store(GetCurrentThreadId(), std::memory_order_release);
        volatile double acc = 1.0;
        while (!stop_worker.load(std::memory_order_relaxed)) {
            for (int i = 0; i < 1000; ++i) {
                acc = std::sin(acc + 0.001) + std::cos(acc);
            }
        }
    });

    while (target_tid.load(std::memory_order_acquire) == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    MainThreadProfiler profiler;
    profiler.set_target_tid(target_tid.load(std::memory_order_acquire));
    profiler.start(10); // 100 Hz for fast test

    std::this_thread::sleep_for(std::chrono::milliseconds(350));

    profiler.stop();
    stop_worker.store(true, std::memory_order_relaxed);
    busy_thread.join();

    const auto snap = profiler.snapshot(5, 5);
    std::printf("[INFO] MainThreadProfiler collected %llu samples on TID %u\n",
                static_cast<unsigned long long>(snap.total_samples), snap.target_tid);
    for (const auto& m : snap.top_modules) {
        std::printf("[INFO]   Module: %s = %.1f%% (%llu)\n",
                    m.module_name.c_str(), m.pct, static_cast<unsigned long long>(m.samples));
    }
    for (const auto& r : snap.top_rvas) {
        std::printf("[INFO]   Hot RVA: %s+0x%llX = %.1f%%\n",
                    r.module_name.c_str(), static_cast<unsigned long long>(r.rva_bucket), r.pct);
    }

    if (snap.total_samples < 10) return fail("Too few profiler samples collected");
    if (snap.top_modules.empty() || snap.top_rvas.empty()) return fail("No module/RVA hotspots resolved");

    bool found_self = false;
    for (const auto& m : snap.top_modules) {
        if (m.module_name.find("test_main_thread_profiler") != std::string::npos) {
            found_self = true;
        }
    }
    if (!found_self) return fail("Expected test_main_thread_profiler.exe in top sampled modules");

    std::printf("[PASS] MainThreadProfiler RIP sampling & RVA bucketing test passed!\n");
    return 0;
}
