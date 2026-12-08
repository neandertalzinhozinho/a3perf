#pragma once

#include "a3perf/config.hpp"
#include "a3perf/ipc.hpp"
#include "a3perf/main_thread_profiler.hpp"
#include "a3perf/types.hpp"

#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>

namespace a3perf {

class OverlayUI {
public:
    static OverlayUI& instance();

    void configure(IpcChannel* ipc, const std::filesystem::path& config_path, MainThreadProfiler* profiler = nullptr);
    void set_config(const A3PerfConfig& cfg);
    A3PerfConfig get_config() const;

    void update_telemetry(const FrameTelemetry& ft, const CpuSnapshot& cpu);
    void render_imgui();

    void set_visible(bool v) noexcept { visible_.store(v, std::memory_order_release); }
    bool is_visible() const noexcept { return visible_.load(std::memory_order_acquire); }
    void toggle_visible() noexcept {
        bool cur = visible_.load(std::memory_order_acquire);
        visible_.store(!cur, std::memory_order_release);
    }

    uint32_t hotkey_vk() const noexcept {
        std::lock_guard<std::mutex> lk(mutex_);
        return config_.pod.overlay_hotkey_vk;
    }

    // Applies preset programmatically (used by UI and automated tests)
    void apply_preset_and_sync(PresetId preset);

    static void apply_tactical_style();

private:
    OverlayUI() = default;

    void sync_config_locked();

    mutable std::mutex mutex_;
    A3PerfConfig config_ = A3PerfConfig::from_preset(PresetId::Balanced);
    FrameTelemetry telemetry_{};
    CpuSnapshot cpu_{};
    IpcChannel* ipc_ = nullptr;
    MainThreadProfiler* profiler_ = nullptr;
    std::filesystem::path config_path_;
    std::atomic<bool> visible_{false};
};

} // namespace a3perf
