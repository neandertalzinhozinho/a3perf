#pragma once

#include "a3perf/types.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <vector>

namespace a3perf {

class CpuTelemetry {
public:
    CpuTelemetry();

    // Samples per-logical-processor CPU utilization via NtQuerySystemInformation.
    // Returns true when a valid delta sample was computed (2nd call onward).
    bool sample(CpuSnapshot& out);

    uint32_t logical_cpu_count() const noexcept { return logical_count_; }

private:
    struct RawTimes {
        int64_t idle = 0;
        int64_t kernel = 0;
        int64_t user = 0;
    };

    uint32_t logical_count_ = 0;
    bool has_prev_ = false;
    std::vector<RawTimes> prev_;
    std::chrono::steady_clock::time_point start_tp_;
};

class FrameTimeTracker {
public:
    static constexpr size_t kWindowSize = 240;

    FrameTimeTracker() = default;

    // Call once per frame; returns elapsed frame delta in milliseconds.
    float tick();

    // Push an explicit frame time sample (useful for deterministic unit tests).
    void push_sample_ms(float dt_ms);

    float last_ms() const noexcept { return last_ms_; }
    float avg_ms() const noexcept;
    float p95_ms() const noexcept;
    float fps() const noexcept;
    uint64_t frame_count() const noexcept { return frame_count_; }

private:
    bool initialized_ = false;
    std::chrono::steady_clock::time_point last_tp_{};
    std::array<float, kWindowSize> samples_{};
    size_t write_idx_ = 0;
    size_t count_ = 0;
    float last_ms_ = 0.0f;
    uint64_t frame_count_ = 0;
};

} // namespace a3perf
