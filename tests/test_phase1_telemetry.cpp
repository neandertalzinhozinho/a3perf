#include "a3perf/cpu_telemetry.hpp"
#include "a3perf/logger.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <thread>

static int fail(const char* msg) {
    std::fprintf(stderr, "[FAIL] %s\n", msg);
    return 1;
}

int main() {
    using namespace a3perf;

    // 1. Logger test
    const auto tmp_log = std::filesystem::temp_directory_path() / "a3perf_test_phase1.log";
    Logger::instance().init(tmp_log, LogLevel::Debug);
    Logger::instance().info("Test", "Phase 1 logger verification");
    const auto lines = Logger::instance().recent_lines(10);
    if (lines.empty() || lines.back().find("Phase 1 logger verification") == std::string::npos) {
        return fail("Logger ring buffer did not capture message");
    }
    Logger::instance().shutdown();
    if (!std::filesystem::exists(tmp_log) || std::filesystem::file_size(tmp_log) == 0) {
        return fail("Logger did not flush to disk");
    }
    std::filesystem::remove(tmp_log);

    // 2. CpuTelemetry test (NtQuerySystemInformation across all logical CPUs)
    CpuTelemetry cpu;
    const uint32_t logical = cpu.logical_cpu_count();
    std::printf("[INFO] Detected logical CPUs: %u\n", logical);
    if (logical < 2) {
        return fail("Expected at least 2 logical CPUs");
    }

    CpuSnapshot s0{};
    if (cpu.sample(s0)) {
        return fail("First sample should warm up and return false");
    }

    // Spin a dedicated thread pinned to logical CPU 0 to verify real per-core load detection
    std::atomic<bool> stop_burn{false};
    std::thread burner([&]() {
        SetThreadAffinityMask(GetCurrentThread(), static_cast<DWORD_PTR>(1ULL << 0));
        volatile double acc = 1.0;
        while (!stop_burn.load(std::memory_order_relaxed)) {
            acc = std::sin(acc + 0.1234567);
        }
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    CpuSnapshot s1{};
    const bool ok = cpu.sample(s1);
    stop_burn.store(true, std::memory_order_relaxed);
    burner.join();

    if (!ok) {
        return fail("Second CPU telemetry sample failed");
    }
    if (s1.logical_count != logical) {
        return fail("Sample logical_count mismatch");
    }

    std::printf("[INFO] CPU Total: %.1f%% | Core 0 (pinned burner): %.1f%%\n",
                s1.total_usage_pct, s1.core_usage_pct[0]);
    for (uint32_t i = 0; i < s1.logical_count; ++i) {
        if (s1.core_usage_pct[i] < 0.0f || s1.core_usage_pct[i] > 100.0f) {
            return fail("Out-of-range core percentage");
        }
    }
    if (s1.core_usage_pct[0] < 35.0f) {
        return fail("Expected pinned CPU 0 burner to register >= 35% load");
    }

    // 3. FrameTimeTracker deterministic test
    FrameTimeTracker ft;
    for (int i = 0; i < 95; ++i) ft.push_sample_ms(10.0f);
    for (int i = 0; i < 5; ++i)  ft.push_sample_ms(30.0f);

    const float avg = ft.avg_ms();
    const float p95 = ft.p95_ms();
    const float fps = ft.fps();
    std::printf("[INFO] FrameTime avg=%.2fms p95=%.2fms fps=%.1f\n", avg, p95, fps);

    if (std::fabs(avg - 11.0f) > 0.05f) return fail("FrameTimeTracker avg_ms mismatch");
    if (std::fabs(p95 - 10.0f) > 0.05f) return fail("FrameTimeTracker p95_ms mismatch");
    if (std::fabs(fps - (1000.0f / 11.0f)) > 0.5f) return fail("FrameTimeTracker fps mismatch");

    std::printf("[PASS] Phase 1 telemetry and logger tests passed!\n");
    return 0;
}
