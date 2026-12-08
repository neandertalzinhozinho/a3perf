#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace a3perf {

struct ModuleHotspot {
    std::string module_name;
    uint64_t samples = 0;
    float pct = 0.0f;
};

struct RvaHotspot {
    std::string module_name;
    uint64_t rva_bucket = 0; // 64-byte aligned RVA bucket
    uint64_t samples = 0;
    float pct = 0.0f;
};

struct ProfilerSnapshot {
    uint32_t target_tid = 0;
    uint64_t total_samples = 0;
    std::vector<ModuleHotspot> top_modules;
    std::vector<RvaHotspot> top_rvas;
};

// Low-overhead RIP sampling profiler for Arma 3's RV4 Main Thread.
// Samples RIP at ~40 Hz (~0.01% overhead) to map exactly where main-thread ms are spent.
class MainThreadProfiler {
public:
    MainThreadProfiler() = default;
    ~MainThreadProfiler();

    MainThreadProfiler(const MainThreadProfiler&) = delete;
    MainThreadProfiler& operator=(const MainThreadProfiler&) = delete;

    void start(uint32_t interval_ms = 25);
    void stop();
    bool is_running() const noexcept { return running_.load(std::memory_order_acquire); }

    void set_target_tid(uint32_t tid) noexcept { target_tid_.store(tid, std::memory_order_release); }
    uint32_t target_tid() const noexcept { return target_tid_.load(std::memory_order_acquire); }

    void reset_samples();
    ProfilerSnapshot snapshot(size_t max_modules = 10, size_t max_rvas = 15) const;

private:
    void sample_loop(uint32_t interval_ms);
    void record_rip(uint64_t rip);

    std::atomic<bool> running_{false};
    std::atomic<uint32_t> target_tid_{0};
    std::thread thread_;

    mutable std::mutex data_mutex_;
    uint64_t total_samples_ = 0;
    std::unordered_map<std::string, uint64_t> module_hits_;
    std::unordered_map<std::string, uint64_t> rva_hits_; // key: "module+0xRVA"
    struct RvaKeyInfo {
        std::string module;
        uint64_t rva = 0;
    };
    std::unordered_map<std::string, RvaKeyInfo> rva_meta_;
};

} // namespace a3perf
