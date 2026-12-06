#include <intercept.hpp>

#include "culling_runtime.hpp"
#include "dx11_hook.hpp"
#include "dynsim_runtime.hpp"
#include "hc_runtime.hpp"
#include "overlay_ui.hpp"
#include "sqf_offload.hpp"

#include "a3perf/config.hpp"
#include "a3perf/cpu_telemetry.hpp"
#include "a3perf/ipc.hpp"
#include "a3perf/job_system.hpp"
#include "a3perf/logger.hpp"
#include "a3perf/types.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>

namespace a3perf {

extern HMODULE g_dll_module;

namespace {

CpuTelemetry g_cpu_telemetry;
FrameTimeTracker g_frame_tracker;
IpcChannel g_ipc;
A3PerfConfig g_config = A3PerfConfig::from_preset(PresetId::Balanced);
WorkerPool g_workers;
BudgetedCommandQueue g_apply_queue;
HcRuntime g_hc_runtime;
CullingRuntime g_culling_runtime;
DynSimRuntime g_dynsim_runtime;

ProcessRole g_role = ProcessRole::Unknown;
uint32_t g_last_cfg_seq = 0;
float g_last_cpu_total_pct = 0.0f;
FrameTelemetry g_last_ft{};
std::chrono::steady_clock::time_point g_last_telemetry_tp{};
bool g_initialized = false;

std::filesystem::path get_module_dir() {
    wchar_t buf[MAX_PATH]{};
    if (g_dll_module && GetModuleFileNameW(g_dll_module, buf, MAX_PATH) > 0) {
        return std::filesystem::path(buf).parent_path();
    }
    return std::filesystem::current_path();
}

std::filesystem::path get_config_path() {
    // Expect @a3perf/intercept/a3perf_x64.dll -> save config in @a3perf/a3perf_config.json
    const auto dir = get_module_dir();
    if (dir.filename() == "intercept" && dir.has_parent_path()) {
        return dir.parent_path() / "a3perf_config.json";
    }
    return dir / "a3perf_config.json";
}

ProcessRole detect_role_from_engine() {
    try {
        const bool is_dedi = intercept::sqf::is_dedicated();
        const bool has_iface = intercept::sqf::has_interface();
        const bool is_srv = intercept::sqf::is_server();
        const bool is_mp = intercept::sqf::is_multiplayer();

        if (is_dedi) return ProcessRole::DedicatedServer;
        if (!has_iface && !is_srv) return ProcessRole::HeadlessClient;
        if (is_mp && is_srv && has_iface) return ProcessRole::HostLAN;
        if (is_mp && !is_srv && has_iface) return ProcessRole::ClientMP;
        return ProcessRole::ClientSP;
    } catch (...) {
        return ProcessRole::Unknown;
    }
}

bool role_has_gui(ProcessRole r) noexcept {
    return r == ProcessRole::ClientSP || r == ProcessRole::ClientMP || r == ProcessRole::HostLAN;
}

void ensure_core_init() {
    if (g_initialized) return;
    g_initialized = true;

    const auto log_dir = get_module_dir() / "logs";
    const DWORD pid = GetCurrentProcessId();
    Logger::instance().init(log_dir / ("a3perf_" + std::to_string(pid) + ".log"), LogLevel::Info);

    const auto cfg_path = get_config_path();
    if (!g_config.load_from_file(cfg_path)) {
        g_config = A3PerfConfig::from_preset(PresetId::Balanced);
        g_config.save_to_file(cfg_path);
    }

    g_ipc.open_or_create(kDefaultIpcName);
    if (g_ipc.is_launcher_alive(10000)) {
        // Pull active launcher preset/settings
        SharedConfigPod incoming{};
        if (g_ipc.read_config(incoming, g_last_cfg_seq)) {
            g_config.pod = incoming;
        }
    } else {
        g_ipc.publish_config(g_config.pod);
    }

    OverlayUI::instance().configure(&g_ipc, cfg_path);
    OverlayUI::instance().set_config(g_config);
    OverlayUI::instance().set_visible(g_config.pod.overlay_visible_on_start != 0);

    // Start worker pool (reserve thread 0/1 for game main thread on 12-thread CPU)
    uint64_t worker_mask = 0;
    const uint32_t cpus = g_cpu_telemetry.logical_cpu_count();
    if (cpus >= 12) {
        // Allow workers on threads 2..11 so threads 0-1 stay clear for Arma main thread
        worker_mask = 0x0FFCu;
    }
    g_workers.start(g_config.pod.worker_threads, worker_mask);

    char msg[256];
    std::snprintf(msg, sizeof(msg),
                  "a3perf core ready (PID=%lu, cpus=%u, workers=%u, preset=%s)",
                  static_cast<unsigned long>(pid),
                  cpus,
                  g_workers.thread_count(),
                  preset_to_string(static_cast<PresetId>(g_config.pod.preset)));
    Logger::instance().info("Core", msg);

    CpuSnapshot warmup{};
    g_cpu_telemetry.sample(warmup);
    g_last_telemetry_tp = std::chrono::steady_clock::now();
}

} // namespace
} // namespace a3perf

int intercept::api_version() {
    return INTERCEPT_SDK_API_VERSION;
}

void intercept::register_interfaces() {
    a3perf::ensure_core_init();
}

void intercept::pre_start() {
    a3perf::ensure_core_init();
    a3perf::Logger::instance().info("Lifecycle", "pre_start");

    a3perf::SqfOffloadBridge::instance().register_commands({
        &a3perf::g_workers,
        []() { return a3perf::g_last_ft; },
        []() { return a3perf::g_last_cpu_total_pct; },
        [](a3perf::PresetId preset) {
            a3perf::OverlayUI::instance().apply_preset_and_sync(preset);
            a3perf::g_config = a3perf::OverlayUI::instance().get_config();
        }
    });
}

void intercept::pre_init() {
    a3perf::ensure_core_init();
    a3perf::g_role = a3perf::detect_role_from_engine();
    char msg[128];
    std::snprintf(msg, sizeof(msg), "pre_init (role=%s)", a3perf::role_to_string(a3perf::g_role));
    a3perf::Logger::instance().info("Lifecycle", msg);

    if (a3perf::role_has_gui(a3perf::g_role) && !a3perf::Dx11Hook::instance().is_installed()) {
        a3perf::Dx11Hook::instance().install();
    }
}

void intercept::post_init() {
    a3perf::g_role = a3perf::detect_role_from_engine();
    char msg[128];
    std::snprintf(msg, sizeof(msg), "post_init (role=%s)", a3perf::role_to_string(a3perf::g_role));
    a3perf::Logger::instance().info("Lifecycle", msg);

    if (a3perf::role_has_gui(a3perf::g_role) && !a3perf::Dx11Hook::instance().is_installed()) {
        a3perf::Dx11Hook::instance().install();
    }
}

void intercept::on_frame() {
    a3perf::g_frame_tracker.tick();

    // Sync config changes from Launcher or Overlay
    a3perf::SharedConfigPod incoming{};
    if (a3perf::g_ipc.read_config(incoming, a3perf::g_last_cfg_seq)) {
        a3perf::g_config.pod = incoming;
        a3perf::OverlayUI::instance().set_config(a3perf::g_config);
    }

    // Drain queued main-thread engine commands strictly within frame budget
    const auto drain_res = a3perf::g_apply_queue.drain(a3perf::g_config.pod.apply_budget_ms);

    // Run Headless Client / Local Server AI group orchestration
    a3perf::g_hc_runtime.tick(
        a3perf::g_role,
        a3perf::g_config.pod,
        a3perf::g_frame_tracker.fps(),
        a3perf::g_frame_tracker.avg_ms(),
        a3perf::g_ipc,
        a3perf::g_workers,
        a3perf::g_apply_queue);

    // Run client-side worker occlusion culling
    a3perf::g_culling_runtime.tick(
        a3perf::g_role,
        a3perf::g_config.pod,
        a3perf::g_workers,
        a3perf::g_apply_queue);

    // Run Dynamic Simulation batching & smooth Auto View Distance
    a3perf::g_dynsim_runtime.tick(
        a3perf::g_role,
        a3perf::g_config.pod,
        a3perf::g_frame_tracker.avg_ms(),
        a3perf::g_frame_tracker.p95_ms(),
        a3perf::g_workers,
        a3perf::g_apply_queue);

    const auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - a3perf::g_last_telemetry_tp).count() >= 500) {
        a3perf::g_last_telemetry_tp = now;

        a3perf::CpuSnapshot cpu{};
        a3perf::g_cpu_telemetry.sample(cpu);

        a3perf::FrameTelemetry ft{};
        ft.frame_time_ms = a3perf::g_frame_tracker.last_ms();
        ft.avg_frame_time_ms = a3perf::g_frame_tracker.avg_ms();
        ft.p95_frame_time_ms = a3perf::g_frame_tracker.p95_ms();
        ft.fps = a3perf::g_frame_tracker.fps();
        ft.apply_budget_used_ms = drain_res.elapsed_ms;
        ft.commands_applied = drain_res.executed;
        ft.commands_queued = drain_res.remaining;
        ft.units_tracked = a3perf::g_culling_runtime.last_tracked();
        ft.units_culled = a3perf::g_culling_runtime.last_culled();
        ft.groups_simulated = a3perf::g_dynsim_runtime.groups_simulated();
        ft.groups_suspended = a3perf::g_dynsim_runtime.groups_suspended();
        ft.current_view_distance = a3perf::g_dynsim_runtime.current_view_distance();
        ft.current_object_distance = a3perf::g_dynsim_runtime.current_object_distance();
        ft.role = a3perf::g_role;
        a3perf::g_last_ft = ft;
        a3perf::g_last_cpu_total_pct = cpu.total_usage_pct;

        if (a3perf::role_has_gui(a3perf::g_role)) {
            a3perf::g_ipc.touch_client_heartbeat(GetCurrentProcessId());
            a3perf::g_ipc.publish_telemetry(ft, cpu);
            a3perf::OverlayUI::instance().update_telemetry(ft, cpu);
        }
    }
}

void intercept::mission_ended() {
    a3perf::g_apply_queue.clear();
    a3perf::g_hc_runtime.reset();
    a3perf::g_culling_runtime.reset();
    a3perf::g_dynsim_runtime.reset();
    a3perf::Logger::instance().info("Lifecycle", "mission_ended");
}

void intercept::handle_unload() {
    a3perf::Logger::instance().info("Lifecycle", "handle_unload");
    a3perf::SqfOffloadBridge::instance().unregister_commands();
    a3perf::Dx11Hook::instance().uninstall();
    a3perf::g_workers.stop();
    a3perf::g_ipc.close();
    a3perf::Logger::instance().shutdown();
}
