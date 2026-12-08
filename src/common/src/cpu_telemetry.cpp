#include "a3perf/cpu_telemetry.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <winternl.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace a3perf {

namespace {
using NtQuerySystemInformationFn = NTSTATUS(NTAPI*)(
    SYSTEM_INFORMATION_CLASS SystemInformationClass,
    PVOID SystemInformation,
    ULONG SystemInformationLength,
    PULONG ReturnLength);

NtQuerySystemInformationFn resolve_nt_query_system_information() {
    static NtQuerySystemInformationFn fn = []() -> NtQuerySystemInformationFn {
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (!ntdll) return nullptr;
        return reinterpret_cast<NtQuerySystemInformationFn>(
            GetProcAddress(ntdll, "NtQuerySystemInformation"));
    }();
    return fn;
}
} // namespace

CpuTelemetry::CpuTelemetry()
    : start_tp_(std::chrono::steady_clock::now()) {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    logical_count_ = si.dwNumberOfProcessors;
    if (logical_count_ > kMaxLogicalCpus) {
        logical_count_ = kMaxLogicalCpus;
    }
    prev_.resize(logical_count_);
}

bool CpuTelemetry::sample(CpuSnapshot& out) {
    out.logical_count = logical_count_;
    out.timestamp_sec = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - start_tp_).count();

    auto nt_query = resolve_nt_query_system_information();
    if (!nt_query || logical_count_ == 0) {
        return false;
    }

    std::vector<SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION> info(logical_count_);
    ULONG ret_len = 0;
    const NTSTATUS status = nt_query(
        SystemProcessorPerformanceInformation,
        info.data(),
        static_cast<ULONG>(info.size() * sizeof(SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION)),
        &ret_len);

    if (status < 0) {
        return false;
    }

    const uint32_t returned_count = static_cast<uint32_t>(
        ret_len / sizeof(SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION));
    const uint32_t n = (returned_count < logical_count_) ? returned_count : logical_count_;

    if (!has_prev_) {
        for (uint32_t i = 0; i < n; ++i) {
            prev_[i].idle = info[i].IdleTime.QuadPart;
            prev_[i].kernel = info[i].KernelTime.QuadPart;
            prev_[i].user = info[i].UserTime.QuadPart;
        }
        has_prev_ = true;
        return false;
    }

    double sum_pct = 0.0;
    for (uint32_t i = 0; i < n; ++i) {
        const int64_t idle_d = info[i].IdleTime.QuadPart - prev_[i].idle;
        const int64_t kernel_d = info[i].KernelTime.QuadPart - prev_[i].kernel;
        const int64_t user_d = info[i].UserTime.QuadPart - prev_[i].user;

        prev_[i].idle = info[i].IdleTime.QuadPart;
        prev_[i].kernel = info[i].KernelTime.QuadPart;
        prev_[i].user = info[i].UserTime.QuadPart;

        // KernelTime in Windows includes IdleTime.
        const int64_t total_d = kernel_d + user_d;
        const int64_t busy_d = total_d - idle_d;

        float pct = 0.0f;
        if (total_d > 0) {
            pct = static_cast<float>((static_cast<double>(busy_d) / static_cast<double>(total_d)) * 100.0);
            pct = std::clamp(pct, 0.0f, 100.0f);
        }
        out.core_usage_pct[i] = pct;
        sum_pct += pct;
    }

    out.total_usage_pct = (n > 0) ? static_cast<float>(sum_pct / static_cast<double>(n)) : 0.0f;
    return true;
}

float FrameTimeTracker::tick() {
    const auto now = std::chrono::steady_clock::now();
    if (!initialized_) {
        initialized_ = true;
        last_tp_ = now;
        return 0.0f;
    }
    const float dt_ms = std::chrono::duration<float, std::milli>(now - last_tp_).count();
    last_tp_ = now;
    // Ignore extreme Alt-Tab / loading stalls (>250ms) so rolling FPS/p95 reflect real gameplay
    if (dt_ms <= 250.0f) {
        push_sample_ms(dt_ms);
    }
    return dt_ms;
}

void FrameTimeTracker::push_sample_ms(float dt_ms) {
    if (dt_ms < 0.0f || !std::isfinite(dt_ms)) {
        return;
    }
    last_ms_ = dt_ms;
    samples_[write_idx_] = dt_ms;
    write_idx_ = (write_idx_ + 1) % kWindowSize;
    if (count_ < kWindowSize) {
        ++count_;
    }
    ++frame_count_;
}

float FrameTimeTracker::avg_ms() const noexcept {
    if (count_ == 0) return 0.0f;
    double sum = 0.0;
    for (size_t i = 0; i < count_; ++i) {
        sum += samples_[i];
    }
    return static_cast<float>(sum / static_cast<double>(count_));
}

float FrameTimeTracker::p95_ms() const noexcept {
    if (count_ == 0) return 0.0f;
    std::array<float, kWindowSize> sorted{};
    std::copy_n(samples_.begin(), count_, sorted.begin());
    std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(count_));
    const size_t idx = static_cast<size_t>(std::ceil(0.95 * static_cast<double>(count_))) - 1;
    return sorted[std::min(idx, count_ - 1)];
}

float FrameTimeTracker::fps() const noexcept {
    const float avg = avg_ms();
    if (avg <= 0.0001f) return 0.0f;
    return 1000.0f / avg;
}

} // namespace a3perf
