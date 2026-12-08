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
#include "a3perf/main_thread_profiler.hpp"
#include "a3perf/types.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <TlHelp32.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

namespace a3perf {

extern HMODULE g_dll_module;
extern std::atomic<bool> g_dll_shutting_down;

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
MainThreadProfiler g_profiler;
std::ofstream g_csv_file;
std::chrono::steady_clock::time_point g_csv_start_tp{};

ProcessRole g_role = ProcessRole::Unknown;
uint32_t g_last_cfg_seq = 0;
float g_last_cpu_total_pct = 0.0f;
FrameTelemetry g_last_ft{};
std::chrono::steady_clock::time_point g_last_telemetry_tp{};
std::chrono::steady_clock::time_point g_last_perf_log_tp{};

std::mutex g_init_mutex;
std::atomic<bool> g_initialized{false};
std::atomic<bool> g_intercept_active{false};
std::atomic<bool> g_standalone_running{false};
std::thread g_standalone_thread;

std::filesystem::path get_module_dir() {
    wchar_t buf[MAX_PATH]{};
    if (g_dll_module && GetModuleFileNameW(g_dll_module, buf, MAX_PATH) > 0) {
        return std::filesystem::path(buf).parent_path();
    }
    return std::filesystem::current_path();
}

std::filesystem::path get_config_path() {
    const auto dir = get_module_dir();
    if (dir.filename() == "intercept" && dir.has_parent_path()) {
        return dir.parent_path() / "a3perf_config.json";
    }
    return dir / "a3perf_config.json";
}

bool is_gui_client_exe() {
    wchar_t exe_buf[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exe_buf, MAX_PATH) == 0) return false;
    std::wstring name = std::filesystem::path(exe_buf).filename().wstring();
    for (auto& ch : name) ch = static_cast<wchar_t>(std::towlower(ch));
    return name == L"arma3_x64.exe";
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

void set_high_res_timer(bool enable);

void ensure_core_init() {
    std::lock_guard<std::mutex> lk(g_init_mutex);
    if (g_initialized.load(std::memory_order_acquire)) return;

    const auto log_dir = get_module_dir() / "logs";
    const DWORD pid = GetCurrentProcessId();
    Logger::instance().init(log_dir / ("a3perf_" + std::to_string(pid) + ".log"), LogLevel::Info);

    const auto cfg_path = get_config_path();
    if (!g_config.load_from_file(cfg_path)) {
        g_config = A3PerfConfig::from_preset(PresetId::Balanced);
        g_config.save_to_file(cfg_path);
    }

    g_ipc.open_or_create(kDefaultIpcName);
    if (g_ipc.is_launcher_alive(15000)) {
        SharedConfigPod incoming{};
        if (g_ipc.read_config(incoming, g_last_cfg_seq)) {
            g_config.pod = incoming;
        }
    } else {
        g_ipc.publish_config(g_config.pod);
    }

    OverlayUI::instance().configure(&g_ipc, cfg_path, &g_profiler);
    OverlayUI::instance().set_config(g_config);
    OverlayUI::instance().set_visible(g_config.pod.overlay_visible_on_start != 0);

    // Open per-PID CSV telemetry file for empirical before/after benchmarking
    const auto csv_path = log_dir / ("a3perf_metrics_" + std::to_string(pid) + ".csv");
    g_csv_file.open(csv_path, std::ios::out | std::ios::trunc);
    if (g_csv_file.is_open()) {
        g_csv_file << "elapsed_s,fps,avg_ms,p95_ms,cpu_total,T0,T1,T2,T3,T4,T5,T6,T7,T8,T9,T10,T11,main_tid,top_module,top_rva\n";
        g_csv_file.flush();
    }
    g_csv_start_tp = std::chrono::steady_clock::now();
    set_high_res_timer(true);
    g_profiler.start(25); // 40 Hz RIP sampling on authoritative RV4 Main Thread

    uint64_t worker_mask = 0;
    const uint32_t cpus = g_cpu_telemetry.logical_cpu_count();
    if (cpus >= 12) {
        worker_mask = 0x0FFCu; // threads 2..11
    }
    g_workers.start(g_config.pod.worker_threads, worker_mask);

    if (g_role == ProcessRole::Unknown) {
        g_role = is_gui_client_exe() ? ProcessRole::ClientSP : ProcessRole::DedicatedServer;
    }

    char msg[256];
    std::snprintf(msg, sizeof(msg),
                  "a3perf core ready (PID=%lu, cpus=%u, workers=%u, preset=%s, mode=%s)",
                  static_cast<unsigned long>(pid),
                  cpus,
                  g_workers.thread_count(),
                  preset_to_string(static_cast<PresetId>(g_config.pod.preset)),
                  g_intercept_active.load() ? "Intercept+Injected" : "Standalone-Injected");
    Logger::instance().info("Core", msg);

    CpuSnapshot warmup{};
    g_cpu_telemetry.sample(warmup);
    g_last_telemetry_tp = std::chrono::steady_clock::now();
    g_last_perf_log_tp = g_last_telemetry_tp;
    g_initialized.store(true, std::memory_order_release);
}

// High-resolution NT timer (0.5 ms) to slash NtDelayExecution / wait wake-up overshoot
using NtSetTimerResolutionFn = long(__stdcall*)(unsigned long DesiredResolution, unsigned char SetResolution, unsigned long* CurrentResolution);

void set_high_res_timer(bool enable) {
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) return;
    auto fn = reinterpret_cast<NtSetTimerResolutionFn>(GetProcAddress(ntdll, "NtSetTimerResolution"));
    if (!fn) return;
    unsigned long actual = 0;
    const long st = fn(5000, enable ? 1 : 0, &actual); // 5000 * 100ns = 0.5 ms
    if (st >= 0 && enable) {
        char msg[128];
        std::snprintf(msg, sizeof(msg), "NtSetTimerResolution enabled: actual=%.3f ms", static_cast<double>(actual) / 10000.0);
        Logger::instance().info("Timer", msg);
    }
}

// OS-level CCX Thread Redistributor (v3):
// 1. Locks onto exact DX11 Present Thread ID as the authoritative RV4 Main Thread (zero false switches).
// 2. Boosts RV4 Main Thread to THREAD_PRIORITY_HIGHEST on IdealProcessor 0 (CCX0 T0-T1).
// 3. Identifies the top active engine worker threads (the ones unblocking NtWaitForSingleObject!) and
//    boosts them to THREAD_PRIORITY_ABOVE_NORMAL spread across T2-T11 (0xFFC), keeping T0-T1 clear.
class ThreadRedistributor {
public:
    void tick(bool enabled, uint32_t logical_cpus, uint32_t authoritative_main_tid) {
        if (!enabled || logical_cpus < 6 || authoritative_main_tid == 0) return;

        const DWORD my_pid = GetCurrentProcessId();
        const DWORD my_tid = GetCurrentThreadId();
        const DWORD main_tid = authoritative_main_tid;

        const DWORD_PTR secondary_mask = (logical_cpus >= 12)
            ? static_cast<DWORD_PTR>(0x0FFCu) // threads 2..11 (leaves T0-T1 clear for RV4 main thread)
            : static_cast<DWORD_PTR>(((1ULL << logical_cpus) - 1ULL) & ~0x3ULL);

        struct SecThread {
            DWORD tid = 0;
            uint64_t delta_100ns = 0;
        };
        std::vector<SecThread> secondary;

        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            THREADENTRY32 te{};
            te.dwSize = sizeof(te);
            if (Thread32First(snap, &te)) {
                do {
                    if (te.th32OwnerProcessID != my_pid) continue;
                    if (te.th32ThreadID == main_tid || te.th32ThreadID == my_tid) continue;

                    uint64_t delta = 0;
                    if (HANDLE hQ = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID)) {
                        FILETIME ct{}, et{}, kt{}, ut{};
                        if (GetThreadTimes(hQ, &ct, &et, &kt, &ut)) {
                            const uint64_t total =
                                (static_cast<uint64_t>(kt.dwHighDateTime) << 32 | kt.dwLowDateTime) +
                                (static_cast<uint64_t>(ut.dwHighDateTime) << 32 | ut.dwLowDateTime);
                            auto it = prev_times_.find(te.th32ThreadID);
                            if (it != prev_times_.end() && total >= it->second) {
                                delta = total - it->second;
                            }
                            prev_times_[te.th32ThreadID] = total;
                        }
                        CloseHandle(hQ);
                    }
                    secondary.push_back({te.th32ThreadID, delta});
                } while (Thread32Next(snap, &te));
            }
            CloseHandle(snap);
        }

        // Sort secondary threads by recent CPU activity so active engine job workers get boosted first
        std::sort(secondary.begin(), secondary.end(), [](const SecThread& a, const SecThread& b) {
            return a.delta_100ns > b.delta_100ns;
        });

        uint32_t boosted_workers = 0;
        for (size_t i = 0; i < secondary.size(); ++i) {
            if (HANDLE hSec = OpenThread(THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION, FALSE, secondary[i].tid)) {
                SetThreadAffinityMask(hSec, secondary_mask);
                // Top 8 active engine worker threads (>5ms CPU in 2s window) get ABOVE_NORMAL + spread ideal CPU across T2..T11
                if (i < 8 && secondary[i].delta_100ns > 50000ULL) {
                    SetThreadPriority(hSec, THREAD_PRIORITY_ABOVE_NORMAL);
                    const DWORD ideal = static_cast<DWORD>(2 + (i % (logical_cpus > 2 ? (logical_cpus - 2) : 1)));
                    SetThreadIdealProcessor(hSec, ideal);
                    ++boosted_workers;
                }
                CloseHandle(hSec);
            }
        }

        if (main_tid != last_main_tid_) {
            last_main_tid_ = main_tid;
            if (HANDLE hMain = OpenThread(THREAD_SET_INFORMATION | THREAD_SET_LIMITED_INFORMATION, FALSE, main_tid)) {
                SetThreadPriority(hMain, THREAD_PRIORITY_HIGHEST);
                SetThreadIdealProcessor(hMain, 0);
                CloseHandle(hMain);
            }
            char msg[224];
            std::snprintf(msg, sizeof(msg),
                          "ThreadRedistributor v3: Locked RV4 Main Thread (TID=%lu, HIGHEST on T0), steered %zu secondary threads -> 0x%llX (%u active workers boosted)",
                          static_cast<unsigned long>(main_tid),
                          secondary.size(),
                          static_cast<unsigned long long>(secondary_mask),
                          boosted_workers);
            Logger::instance().info("Redist", msg);
        }
    }

private:
    std::unordered_map<DWORD, uint64_t> prev_times_;
    DWORD last_main_tid_ = 0;
};

void write_csv_row(const FrameTelemetry& ft, const CpuSnapshot& cpu, uint32_t main_tid) {
    if (!g_csv_file.is_open()) return;
    const double elapsed = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - g_csv_start_tp).count();
    const auto prof = g_profiler.snapshot(1, 1);
    const std::string top_mod = prof.top_modules.empty() ? "none" : prof.top_modules[0].module_name;
    char top_rva[96] = "none";
    if (!prof.top_rvas.empty()) {
        std::snprintf(top_rva, sizeof(top_rva), "%s+0x%llX",
                      prof.top_rvas[0].module_name.c_str(),
                      static_cast<unsigned long long>(prof.top_rvas[0].rva_bucket));
    }

    char line[512];
    std::snprintf(line, sizeof(line),
                  "%.1f,%.1f,%.2f,%.2f,%.1f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%u,%s,%s\n",
                  elapsed, ft.fps, ft.avg_frame_time_ms, ft.p95_frame_time_ms, cpu.total_usage_pct,
                  cpu.core_usage_pct[0], cpu.core_usage_pct[1], cpu.core_usage_pct[2], cpu.core_usage_pct[3],
                  cpu.core_usage_pct[4], cpu.core_usage_pct[5], cpu.core_usage_pct[6], cpu.core_usage_pct[7],
                  cpu.core_usage_pct[8], cpu.core_usage_pct[9], cpu.core_usage_pct[10], cpu.core_usage_pct[11],
                  main_tid, top_mod.c_str(), top_rva);
    g_csv_file << line;
    g_csv_file.flush();
}

void log_profiler_summary() {
    const auto prof = g_profiler.snapshot(6, 8);
    if (prof.total_samples < 40) return;

    std::string mod_str = "MainThread Modules [TID=" + std::to_string(prof.target_tid) +
                          ", samples=" + std::to_string(prof.total_samples) + "]: ";
    for (size_t i = 0; i < prof.top_modules.size(); ++i) {
        char buf[80];
        std::snprintf(buf, sizeof(buf), "%s=%.1f%% ", prof.top_modules[i].module_name.c_str(), prof.top_modules[i].pct);
        mod_str += buf;
    }
    Logger::instance().info("Profiler", mod_str);

    std::string rva_str = "Top Hot RVAs: ";
    for (size_t i = 0; i < prof.top_rvas.size(); ++i) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%s+0x%llX(%.1f%%) ",
                      prof.top_rvas[i].module_name.c_str(),
                      static_cast<unsigned long long>(prof.top_rvas[i].rva_bucket),
                      prof.top_rvas[i].pct);
        rva_str += buf;
    }
    Logger::instance().info("Profiler", rva_str);
}

void standalone_monitor_loop() {
    ensure_core_init();

    if (is_gui_client_exe() && !Dx11Hook::instance().is_installed()) {
        // Retry DX11 hook briefly if injected very early during Arma 3 boot
        for (int attempt = 0; attempt < 20 && g_standalone_running.load(std::memory_order_acquire); ++attempt) {
            if (Dx11Hook::instance().install()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    }

    ThreadRedistributor redist;
    int tick_count = 0;

    while (g_standalone_running.load(std::memory_order_acquire) &&
           !g_dll_shutting_down.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        ++tick_count;

        // Always sync config changes from Launcher or Overlay
        SharedConfigPod incoming{};
        if (g_ipc.read_config(incoming, g_last_cfg_seq)) {
            g_config.pod = incoming;
            OverlayUI::instance().set_config(g_config);
        }

        // Always lock profiler and redistributor to exact DX11 Present Thread ID
        const uint32_t main_tid = Dx11Hook::instance().present_thread_id();
        if (main_tid != 0) {
            g_profiler.set_target_tid(main_tid);
        }

        // Run OS-level CCX Thread Redistributor v2 every 2 seconds
        if ((tick_count % 4) == 0) {
            redist.tick(g_config.pod.enabled != 0, g_cpu_telemetry.logical_cpu_count(), main_tid);
        }

        // Log profiler hotspot summary every 30 seconds
        if ((tick_count % 60) == 0) {
            log_profiler_summary();
        }

        // If Intercept on_frame() is active, let on_frame() own telemetry publishing
        if (g_intercept_active.load(std::memory_order_acquire)) {
            continue;
        }

        CpuSnapshot cpu{};
        g_cpu_telemetry.sample(cpu);
        const auto dx_stats = Dx11Hook::instance().frame_stats();

        FrameTelemetry ft{};
        ft.frame_time_ms = dx_stats.last_ms;
        ft.avg_frame_time_ms = dx_stats.avg_ms;
        ft.p95_frame_time_ms = dx_stats.p95_ms;
        ft.fps = dx_stats.fps;
        ft.role = g_role;
        g_last_ft = ft;
        g_last_cpu_total_pct = cpu.total_usage_pct;

        if (is_gui_client_exe()) {
            g_ipc.touch_client_heartbeat(GetCurrentProcessId());
            g_ipc.publish_telemetry(ft, cpu);
            OverlayUI::instance().update_telemetry(ft, cpu);
        }

        // Write 1-second CSV row for before/after benchmarking
        if ((tick_count % 2) == 0) {
            write_csv_row(ft, cpu, main_tid);
        }

        // Periodic 10-second telemetry snapshot to log file for verification
        if ((tick_count % 20) == 0) {
            char msg[256];
            std::snprintf(msg, sizeof(msg),
                          "[Standalone] FPS=%.1f FrameAvg=%.2fms p95=%.2fms | CPU=%.1f%% (T0=%.0f%% T1=%.0f%% T6=%.0f%% T8=%.0f%% T10=%.0f%%)",
                          ft.fps, ft.avg_frame_time_ms, ft.p95_frame_time_ms,
                          cpu.total_usage_pct,
                          cpu.core_usage_pct[0], cpu.core_usage_pct[1],
                          cpu.core_usage_pct[6], cpu.core_usage_pct[8], cpu.core_usage_pct[10]);
            Logger::instance().info("Telemetry", msg);
        }
    }
}

} // namespace

void start_standalone_runtime() {
    if (g_standalone_running.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    g_standalone_thread = std::thread(standalone_monitor_loop);
}

void stop_standalone_runtime() {
    g_profiler.stop();
    set_high_res_timer(false);
    g_standalone_running.store(false, std::memory_order_release);
    if (g_standalone_thread.joinable()) {
        g_standalone_thread.detach(); // Avoid loader-lock deadlock during DLL_PROCESS_DETACH
    }
    if (g_csv_file.is_open()) {
        g_csv_file.flush();
        g_csv_file.close();
    }
}

} // namespace a3perf

int intercept::api_version() {
    return INTERCEPT_SDK_API_VERSION;
}

void intercept::register_interfaces() {
    a3perf::g_intercept_active.store(true, std::memory_order_release);
    a3perf::ensure_core_init();
}

void intercept::pre_start() {
    a3perf::g_intercept_active.store(true, std::memory_order_release);
    a3perf::ensure_core_init();
    a3perf::Logger::instance().info("Lifecycle", "pre_start (Intercept active)");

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
    a3perf::g_intercept_active.store(true, std::memory_order_release);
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

    a3perf::SharedConfigPod incoming{};
    if (a3perf::g_ipc.read_config(incoming, a3perf::g_last_cfg_seq)) {
        a3perf::g_config.pod = incoming;
        a3perf::OverlayUI::instance().set_config(a3perf::g_config);
    }

    const auto drain_res = a3perf::g_apply_queue.drain(a3perf::g_config.pod.apply_budget_ms);

    a3perf::g_hc_runtime.tick(
        a3perf::g_role,
        a3perf::g_config.pod,
        a3perf::g_frame_tracker.fps(),
        a3perf::g_frame_tracker.avg_ms(),
        a3perf::g_ipc,
        a3perf::g_workers,
        a3perf::g_apply_queue);

    a3perf::g_culling_runtime.tick(
        a3perf::g_role,
        a3perf::g_config.pod,
        a3perf::g_workers,
        a3perf::g_apply_queue);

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

        if (std::chrono::duration_cast<std::chrono::seconds>(now - a3perf::g_last_perf_log_tp).count() >= 10) {
            a3perf::g_last_perf_log_tp = now;
            char msg[256];
            std::snprintf(msg, sizeof(msg),
                          "[Intercept:%s] FPS=%.1f FrameAvg=%.2fms p95=%.2fms | CPU=%.1f%% | Culled=%u/%u | VD=%.0fm",
                          a3perf::role_to_string(a3perf::g_role),
                          ft.fps, ft.avg_frame_time_ms, ft.p95_frame_time_ms,
                          cpu.total_usage_pct, ft.units_culled, ft.units_tracked, ft.current_view_distance);
            a3perf::Logger::instance().info("Telemetry", msg);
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
    a3perf::stop_standalone_runtime();
    a3perf::SqfOffloadBridge::instance().unregister_commands();
    a3perf::Dx11Hook::instance().uninstall();
    a3perf::g_workers.stop();
    a3perf::g_ipc.close();
    a3perf::Logger::instance().shutdown();
}
