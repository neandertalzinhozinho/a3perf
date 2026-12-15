#pragma once

#include "a3perf/config.hpp"
#include "a3perf/cpu_telemetry.hpp"
#include "a3perf/ipc.hpp"

#include <filesystem>
#include <functional>
#include <string>

namespace a3perf {

struct LauncherCallbacks {
    std::function<void(const A3PerfConfig&)> on_launch_multicore;
    std::function<void(const A3PerfConfig&)> on_launch_dedicated_multicore;
    std::function<void(const A3PerfConfig&)> on_launch_single;
    std::function<void()> on_stop_session;
    std::function<bool()> is_session_running;
    std::function<std::string()> session_status_text;
    std::function<std::string(const A3PerfConfig&)> on_inject_running;
    std::function<size_t(bool)> on_trim_hc_ram;
    std::function<bool(const A3PerfConfig&, const std::string&)> on_launch_dedicated_ccx1;
};

class LauncherUI {
public:
    void init(const std::filesystem::path& config_path, const std::wstring& ipc_name = kDefaultIpcName);
    void shutdown();

    void set_callbacks(LauncherCallbacks cbs) { callbacks_ = std::move(cbs); }

    void tick();
    void render();

    const A3PerfConfig& config() const noexcept { return config_; }
    IpcChannel& ipc() noexcept { return ipc_; }

private:
    void save_and_publish();

    std::filesystem::path config_path_;
    A3PerfConfig config_ = A3PerfConfig::from_preset(PresetId::Balanced);
    IpcChannel ipc_;
    CpuTelemetry cpu_telemetry_;
    CpuSnapshot local_cpu_{};
    FrameTelemetry client_ft_{};
    CpuSnapshot client_cpu_{};
    uint32_t last_cfg_seq_ = 0;
    uint32_t last_tel_seq_ = 0;
    uint32_t last_env_seq_ = 0;
    uint32_t cloned_mod_count_ = 0;

    char arma3_path_buf_[512]{};
    char extra_mods_buf_[kMaxCapturedModsLen]{};
    char mission_pbo_buf_[256]{};
    std::string status_banner_ = "Pronto. Selecione um preset e clique em Iniciar.";

    LauncherCallbacks callbacks_{};
    uint64_t last_cpu_sample_ms_ = 0;
    uint64_t last_auto_inject_ms_ = 0;
    uint64_t last_auto_hc_ms_ = 0;
    uint64_t hc_session_started_ms_ = 0;
    uint64_t last_hc_trim_ms_ = 0;
    uint32_t last_dedicated_req_id_ = 0;
    uint32_t pending_dedicated_ready_id_ = 0;
    uint64_t dedicated_launch_started_ms_ = 0;
    uint32_t detected_arma_pid_ = 0;
    bool auto_inject_enabled_ = true;
    bool auto_hc_launched_for_srv_ = false;
    bool user_stopped_hc_ = false;
    bool was_session_running_ = false;
};

} // namespace a3perf
