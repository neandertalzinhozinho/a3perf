#include "a3perf/main_thread_profiler.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>

namespace a3perf {

MainThreadProfiler::~MainThreadProfiler() {
    stop();
}

void MainThreadProfiler::start(uint32_t interval_ms) {
    if (running_.exchange(true, std::memory_order_acq_rel)) return;
    if (interval_ms < 5) interval_ms = 5;
    thread_ = std::thread(&MainThreadProfiler::sample_loop, this, interval_ms);
}

void MainThreadProfiler::stop() {
    if (!running_.exchange(false, std::memory_order_acq_rel)) return;
    if (thread_.joinable()) {
        thread_.join();
    }
}

void MainThreadProfiler::reset_samples() {
    std::lock_guard<std::mutex> lk(data_mutex_);
    total_samples_ = 0;
    module_hits_.clear();
    rva_hits_.clear();
    rva_meta_.clear();
}

void MainThreadProfiler::sample_loop(uint32_t interval_ms) {
    const DWORD my_tid = GetCurrentThreadId();

    while (running_.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(interval_ms));
        if (!running_.load(std::memory_order_acquire)) break;

        const uint32_t tid = target_tid_.load(std::memory_order_acquire);
        if (tid == 0 || tid == my_tid) continue;

        HANDLE hThread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, tid);
        if (!hThread) continue;

        uint64_t rip = 0;
        if (SuspendThread(hThread) != static_cast<DWORD>(-1)) {
            CONTEXT ctx{};
            ctx.ContextFlags = CONTEXT_CONTROL;
            if (GetThreadContext(hThread, &ctx)) {
                rip = ctx.Rip;
            }
            ResumeThread(hThread);
        }
        CloseHandle(hThread);

        if (rip != 0) {
            record_rip(rip);
        }
    }
}

void MainThreadProfiler::record_rip(uint64_t rip) {
    std::string mod_name = "<unknown>";
    uint64_t rva_bucket = rip & ~0x3FULL;

    HMODULE hMod = nullptr;
    if (GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(rip),
            &hMod) && hMod != nullptr) {
        wchar_t path_buf[MAX_PATH]{};
        if (GetModuleFileNameW(hMod, path_buf, MAX_PATH) > 0) {
            mod_name = std::filesystem::path(path_buf).filename().string();
        }
        const uint64_t base = reinterpret_cast<uint64_t>(hMod);
        if (rip >= base) {
            rva_bucket = (rip - base) & ~0x3FULL; // 64-byte instruction bucket
        }
    }

    char key_buf[160];
    std::snprintf(key_buf, sizeof(key_buf), "%s+0x%llX",
                  mod_name.c_str(), static_cast<unsigned long long>(rva_bucket));
    const std::string key(key_buf);

    std::lock_guard<std::mutex> lk(data_mutex_);
    ++total_samples_;
    ++module_hits_[mod_name];
    ++rva_hits_[key];
    if (rva_meta_.find(key) == rva_meta_.end()) {
        rva_meta_[key] = {mod_name, rva_bucket};
    }
}

ProfilerSnapshot MainThreadProfiler::snapshot(size_t max_modules, size_t max_rvas) const {
    ProfilerSnapshot out{};
    out.target_tid = target_tid_.load(std::memory_order_acquire);

    std::lock_guard<std::mutex> lk(data_mutex_);
    out.total_samples = total_samples_;
    if (total_samples_ == 0) return out;

    const float inv = 100.0f / static_cast<float>(total_samples_);

    out.top_modules.reserve(module_hits_.size());
    for (const auto& [name, cnt] : module_hits_) {
        out.top_modules.push_back({name, cnt, static_cast<float>(cnt) * inv});
    }
    std::sort(out.top_modules.begin(), out.top_modules.end(), [](const ModuleHotspot& a, const ModuleHotspot& b) {
        return a.samples > b.samples;
    });
    if (out.top_modules.size() > max_modules) {
        out.top_modules.resize(max_modules);
    }

    out.top_rvas.reserve(rva_hits_.size());
    for (const auto& [key, cnt] : rva_hits_) {
        const auto& meta = rva_meta_.at(key);
        out.top_rvas.push_back({meta.module, meta.rva, cnt, static_cast<float>(cnt) * inv});
    }
    std::sort(out.top_rvas.begin(), out.top_rvas.end(), [](const RvaHotspot& a, const RvaHotspot& b) {
        return a.samples > b.samples;
    });
    if (out.top_rvas.size() > max_rvas) {
        out.top_rvas.resize(max_rvas);
    }

    return out;
}

} // namespace a3perf
