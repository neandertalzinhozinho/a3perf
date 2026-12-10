#include <intercept.hpp>

#include "culling_runtime.hpp"
#include "dx11_hook.hpp"
#include "dynsim_runtime.hpp"
#include "hc_runtime.hpp"
#include "overlay_ui.hpp"
#include "rv4_engine_hooks.hpp"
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
#include <shellapi.h>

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
#include <unordered_set>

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

std::string wide_to_utf8(const std::wstring& ws) {
    if (ws.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), n, nullptr, nullptr);
    return out;
}

void publish_captured_client_env() {
    wchar_t exe_buf[MAX_PATH]{};
    std::string arma_dir;
    if (GetModuleFileNameW(nullptr, exe_buf, MAX_PATH) > 0) {
        arma_dir = wide_to_utf8(std::filesystem::path(exe_buf).parent_path().wstring());
    }

    std::wstring mods_w;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            std::wstring arg = argv[i];
            std::wstring low = arg;
            for (auto& ch : low) ch = static_cast<wchar_t>(std::towlower(ch));
            if (low.rfind(L"-mod=", 0) == 0) {
                std::wstring val = arg.substr(5);
                if (!val.empty()) {
                    if (!mods_w.empty() && mods_w.back() != L';') mods_w.push_back(L';');
                    mods_w += val;
                }
            }
        }
        LocalFree(argv);
    }

    const std::string mods_utf8 = wide_to_utf8(mods_w);
    uint32_t mod_count = 0;
    if (!mods_utf8.empty()) {
        size_t pos = 0;
        while (pos < mods_utf8.size()) {
            size_t next = mods_utf8.find(';', pos);
            if (next == std::string::npos) next = mods_utf8.size();
            if (next > pos) ++mod_count;
            pos = next + 1;
        }
    }

    g_ipc.publish_client_env(arma_dir, mods_utf8, mod_count);
    char msg[256];
    std::snprintf(msg, sizeof(msg),
                  "Auto-Clone Env capturado: dir='%s' | mods=%u (%zu bytes)",
                  arma_dir.c_str(), mod_count, mods_utf8.size());
    Logger::instance().info("AutoClone", msg);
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
    Rv4EngineHooks::instance().set_config(g_config.pod);

    // Open per-PID CSV telemetry file for empirical before/after benchmarking
    const auto csv_path = log_dir / ("a3perf_metrics_" + std::to_string(pid) + ".csv");
    g_csv_file.open(csv_path, std::ios::out | std::ios::trunc);
    if (g_csv_file.is_open()) {
        g_csv_file << "elapsed_s,fps,avg_ms,p95_ms,cpu_total,T0,T1,T2,T3,T4,T5,T6,T7,T8,T9,T10,T11,main_tid,cells_ren,cells_cull,ent_upd,ent_throt,stride,obj_dist_m,bench_phase,top_module,top_rva\n";
        g_csv_file.flush();
    }
    g_csv_start_tp = std::chrono::steady_clock::now();
    set_high_res_timer(true);
    // MainThreadProfiler stays OFF by default (zero SuspendThread stutter during gameplay; toggle in F9)

    uint64_t worker_mask = 0;
    const uint32_t cpus = g_cpu_telemetry.logical_cpu_count();
    if (cpus >= 12) {
        worker_mask = (g_config.pod.ccx1_isolate_secondary != 0) ? 0x0FC0u : 0x0FFCu;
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
using NtQueryInformationThreadFn = long(__stdcall*)(HANDLE ThreadHandle, unsigned long ThreadInformationClass, void* ThreadInformation, unsigned long ThreadInformationLength, unsigned long* ReturnLength);

void set_high_res_timer(bool enable) {
    static bool s_last_enabled = false;
    if (enable == s_last_enabled) return;
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) return;
    auto fn = reinterpret_cast<NtSetTimerResolutionFn>(GetProcAddress(ntdll, "NtSetTimerResolution"));
    if (!fn) return;
    unsigned long actual = 0;
    const long st = fn(5000, enable ? 1 : 0, &actual); // 5000 * 100ns = 0.5 ms
    if (st >= 0) {
        s_last_enabled = enable;
        char msg[128];
        std::snprintf(msg, sizeof(msg), "NtSetTimerResolution %s: actual=%.3f ms",
                      enable ? "ENABLED" : "RESTORED",
                      static_cast<double>(actual) / 10000.0);
        Logger::instance().info("Timer", msg);
    }
}

void* query_thread_start_address(HANDLE hThread) noexcept {
    static NtQueryInformationThreadFn s_fn = []() -> NtQueryInformationThreadFn {
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        return ntdll ? reinterpret_cast<NtQueryInformationThreadFn>(GetProcAddress(ntdll, "NtQueryInformationThread")) : nullptr;
    }();
    if (!s_fn || !hThread) return nullptr;
    void* start_addr = nullptr;
    constexpr unsigned long kThreadQuerySetWin32StartAddress = 9u;
    if (s_fn(hThread, kThreadQuerySetWin32StartAddress, &start_addr, sizeof(start_addr), nullptr) >= 0) {
        return start_addr;
    }
    return nullptr;
}

// OS-level CCX Thread Redistributor (v6 — Verified Process+Thread CCX1 L3 Cache Isolation + A/B Benchmark Bypass):
// 1. Always ensures ProcessAffinityMask includes all desired CPUs (fixes 0x3F process lock blocking 0xFC0!).
// 2. Locks Main Thread (DX11 Present TID) onto CCX0 (T0-T5, ideal T0, ABOVE_NORMAL) and steers all secondary
//    threads exclusively to CCX1 (0xFC0 = T6..T11), verifying SetThreadAffinityMask return value for every TID.
// 3. During BenchmarkPhase::BaselineOff, restores full 0xFFF process+thread affinity and NORMAL priority.
class ThreadRedistributor {
public:
    void tick(bool enabled,
              bool ccx1_isolate,
              bool affinity_tuning,
              bool bench_bypass,
              uint32_t logical_cpus,
              uint32_t authoritative_main_tid,
              bool periodic_scan_due) {
        if (logical_cpus < 6 || authoritative_main_tid == 0) return;

        const bool active_mode = enabled && !bench_bypass;
        const bool steer_threads = active_mode && (affinity_tuning || ccx1_isolate);
        const DWORD desired_prio_class = active_mode ? HIGH_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS;
        if (GetPriorityClass(GetCurrentProcess()) != desired_prio_class) {
            SetPriorityClass(GetCurrentProcess(), desired_prio_class);
        }

        DWORD_PTR proc_mask = 0;
        DWORD_PTR sys_mask = 0;
        if (!GetProcessAffinityMask(GetCurrentProcess(), &proc_mask, &sys_mask) || sys_mask == 0) {
            sys_mask = static_cast<DWORD_PTR>((1ULL << std::min(logical_cpus, 63u)) - 1ULL);
            proc_mask = sys_mask;
        }

        DWORD_PTR desired_mask = sys_mask;
        DWORD_PTR main_mask = sys_mask;
        uint32_t ideal_base = 2;
        uint32_t ideal_span = (logical_cpus > 2) ? (logical_cpus - 2) : 1;

        if (steer_threads) {
            if (logical_cpus >= 12 && ccx1_isolate) {
                desired_mask = static_cast<DWORD_PTR>(0x0FC0u) & sys_mask; // CCX1 only: T6..T11
                main_mask    = static_cast<DWORD_PTR>(0x003Fu) & sys_mask; // CCX0 (T0..T5, ideal T0)
                ideal_base = 6;
                ideal_span = 6;
            } else if (logical_cpus >= 12) {
                desired_mask = static_cast<DWORD_PTR>(0x0FFCu) & sys_mask;
                main_mask    = static_cast<DWORD_PTR>(0x003Fu) & sys_mask;
                ideal_base = 2;
                ideal_span = 10;
            } else {
                desired_mask = (sys_mask & ~static_cast<DWORD_PTR>(0x3u));
                main_mask    = sys_mask;
            }
        }
        set_high_res_timer(active_mode);

        // CRITICAL FIX (v0.5.1): If the process affinity was previously restricted (e.g. 0x3F),
        // SetThreadAffinityMask(0xFC0) would fail with ERROR_INVALID_PARAMETER! Always widen process mask first.
        const DWORD_PTR required_proc_mask = desired_mask | main_mask;
        if ((proc_mask & required_proc_mask) != required_proc_mask) {
            if (SetProcessAffinityMask(GetCurrentProcess(), sys_mask)) {
                proc_mask = sys_mask;
                configured_tids_.clear();
                char pmsg[160];
                std::snprintf(pmsg, sizeof(pmsg),
                              "ThreadRedistributor v6: Widened ProcessAffinityMask -> 0x%llX (enabling CCX0+CCX1 steering)",
                              static_cast<unsigned long long>(sys_mask));
                Logger::instance().info("Redist", pmsg);
            }
        }

        const DWORD my_pid = GetCurrentProcessId();
        const DWORD my_tid = GetCurrentThreadId();
        const DWORD main_tid = authoritative_main_tid;

        const bool mode_changed = (desired_mask != last_applied_mask_) || (active_mode != last_active_mode_);
        if (mode_changed) {
            configured_tids_.clear();
            last_applied_mask_ = desired_mask;
            last_active_mode_ = active_mode;
            last_main_tid_ = 0; // re-apply main thread priority & affinity for new mode
            next_rv4_worker_idx_ = 0;
            next_ideal_idx_ = 0;
        } else if (!periodic_scan_due && main_tid == last_main_tid_) {
            return;
        }

        if (main_tid != last_main_tid_) {
            last_main_tid_ = main_tid;
            configured_tids_.insert(main_tid);
            bool main_aff_ok = false;
            if (HANDLE hMain = OpenThread(THREAD_SET_INFORMATION | THREAD_SET_LIMITED_INFORMATION | THREAD_QUERY_INFORMATION, FALSE, main_tid)) {
                SetThreadPriority(hMain, active_mode ? THREAD_PRIORITY_ABOVE_NORMAL : THREAD_PRIORITY_NORMAL);
                main_aff_ok = (SetThreadAffinityMask(hMain, main_mask) != 0);
                SetThreadIdealProcessor(hMain, active_mode ? 0 : MAXIMUM_PROCESSORS);
                CloseHandle(hMain);
            }
            char msg[224];
            std::snprintf(msg, sizeof(msg),
                          "ThreadRedistributor v6: Main Thread TID=%lu (%s, mask=0x%llX [%s], secMask=0x%llX, procMask=0x%llX)",
                          static_cast<unsigned long>(main_tid),
                          active_mode ? "ABOVE_NORMAL" : "STOCK_NORMAL",
                          static_cast<unsigned long long>(main_mask),
                          main_aff_ok ? "OK" : "FAIL",
                          static_cast<unsigned long long>(desired_mask),
                          static_cast<unsigned long long>(proc_mask));
            Logger::instance().info("Redist", msg);
        } else {
            configured_tids_.insert(main_tid);
        }

        const auto exe_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        const uintptr_t rv4_worker_va = exe_base ? (exe_base + 0x00416C20u) : 0u;
        uint32_t newly_steered = 0;
        uint32_t rv4_workers_pinned = 0;
        uint32_t failed_steer = 0;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            THREADENTRY32 te{};
            te.dwSize = sizeof(te);
            if (Thread32First(snap, &te)) {
                do {
                    if (te.th32OwnerProcessID != my_pid) continue;
                    if (te.th32ThreadID == main_tid || te.th32ThreadID == my_tid) continue;
                    if (configured_tids_.find(te.th32ThreadID) != configured_tids_.end()) continue;

                    if (HANDLE hSec = OpenThread(THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID)) {
                        if (SetThreadAffinityMask(hSec, desired_mask) != 0) {
                            DWORD ideal = MAXIMUM_PROCESSORS;
                            if (active_mode) {
                                if (logical_cpus >= 12 && !ccx1_isolate) {
                                    static constexpr DWORD kPhysFirst[10] = {2, 4, 6, 8, 10, 3, 5, 7, 9, 11};
                                    ideal = kPhysFirst[next_ideal_idx_++ % 10u];
                                } else {
                                    ideal = static_cast<DWORD>(ideal_base + (next_ideal_idx_++ % ideal_span));
                                }
                            }
                            SetThreadIdealProcessor(hSec, ideal);
                            configured_tids_.insert(te.th32ThreadID);
                            ++newly_steered;
                        } else {
                            ++failed_steer;
                        }
                        CloseHandle(hSec);
                    }
                } while (Thread32Next(snap, &te));
            }
            CloseHandle(snap);
        }

        if (newly_steered > 0 || failed_steer > 0) {
            char msg[256];
            std::snprintf(msg, sizeof(msg),
                          "ThreadRedistributor v8: Steered %u sec thread(s) (RV4-Workers-1to1=%u) -> mask 0x%llX (%s, failed=%u, managed=%zu)",
                          newly_steered,
                          rv4_workers_pinned,
                          static_cast<unsigned long long>(desired_mask),
                          (desired_mask == 0x0FC0u) ? "CCX1-Exclusive" : (active_mode ? "T0-Pinned+5PhysWorkers(0xFFC)" : "Stock-All"),
                          failed_steer,
                          configured_tids_.size());
            Logger::instance().info("Redist", msg);
        }
    }

private:
    std::unordered_set<DWORD> configured_tids_;
    DWORD last_main_tid_ = 0;
    DWORD_PTR last_applied_mask_ = 0;
    bool last_active_mode_ = false;
    uint32_t next_ideal_idx_ = 0;
    uint32_t next_rv4_worker_idx_ = 0;
};

void populate_rv4_telemetry(FrameTelemetry& ft, const SharedConfigPod& cfg) {
    const auto rv4 = Rv4EngineHooks::instance().snapshot_telemetry();
    ft.rv4_hooks_active = rv4.hooks_active_mask;
    ft.active_sim_stride = rv4.active_sim_stride;
    ft.benchmark_phase = static_cast<uint8_t>(rv4.bench_phase);
    ft.ccx1_isolated = (cfg.enabled != 0 && !rv4.bypass_optimizations && cfg.ccx1_isolate_secondary != 0) ? 1 : 0;
    ft.no_gain_rollback = rv4.no_gain_rollback ? 1 : 0;

    ft.cells_rendered = rv4.cells_rendered;
    ft.cells_culled = rv4.cells_culled;
    ft.entities_updated = rv4.entities_updated;
    ft.entities_throttled = rv4.entities_throttled;

    ft.adaptive_obj_dist_m = rv4.adaptive_obj_dist_m;
    ft.adaptive_shadow_dist_m = rv4.adaptive_shadow_dist_m;

    ft.sqf_ms_per_frame = rv4.sqf_ms_per_frame;
    ft.sqf_peak_block_ms = rv4.sqf_peak_block_ms;
    ft.sqf_sched_ms_per_frame = rv4.sqf_sched_ms_per_frame;
    ft.sqf_unsched_ms_per_frame = rv4.sqf_unsched_ms_per_frame;
    ft.sqf_calls_per_frame = rv4.sqf_calls_per_frame;
    ft.sqf_sched_clamps_per_frame = rv4.sqf_sched_clamps_per_frame;

    ft.vhc_parallel_sim = rv4.vhc_parallel_sim;
    ft.vhc_deferred_kept = rv4.vhc_deferred_kept;
    ft.vhc_deferred_throttled = rv4.vhc_deferred_throttled;
    ft.rpt_async_writes = rv4.rpt_async_writes;

    ft.sqf_offender_count = rv4.sqf_offender_count;
    for (uint32_t i = 0; i < ft.sqf_offender_count && i < kMaxSqfOffenders; ++i) {
        ft.sqf_offenders[i] = rv4.sqf_offenders[i];
    }

    ft.eachframe_total_ms_per_frame = rv4.eachframe_total_ms_per_frame;
    ft.eachframe_total_handlers = rv4.eachframe_total_handlers;
    ft.eachframe_skipped_per_frame = rv4.eachframe_skipped_per_frame;
    ft.eachframe_top_count = rv4.eachframe_top_count;
    for (uint32_t i = 0; i < ft.eachframe_top_count && i < kMaxEachFrameHandlers; ++i) {
        ft.eachframe_top[i] = rv4.eachframe_top[i];
    }
    ft.frame_budget = rv4.frame_budget;
    ft.usens_wall_ms = rv4.usens_wall_ms;
    ft.usens_units_run = rv4.usens_units_run;
    ft.usens_units_skipped = rv4.usens_units_skipped;
    ft.ai_plan_clamps = rv4.ai_plan_clamps;
    ft.jobmgr_workers_initial = rv4.jobmgr_workers_initial;
    ft.jobmgr_workers_active = rv4.jobmgr_workers_active;
    ft.jobmgr_workers_added = rv4.jobmgr_workers_added;
    ft.jobmgr_contexts_active = rv4.jobmgr_contexts_active;

    ft.bench_phase_remaining_s = rv4.bench_phase_remaining_s;
    ft.bench_off_avg_fps = rv4.bench_off_avg_fps;
    ft.bench_off_p95_ms = rv4.bench_off_p95_ms;
    ft.bench_on_avg_fps = rv4.bench_on_avg_fps;
    ft.bench_on_p95_ms = rv4.bench_on_p95_ms;
}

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

    char line[640];
    std::snprintf(line, sizeof(line),
                  "%.1f,%.1f,%.2f,%.2f,%.1f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%u,%u,%u,%u,%u,%u,%.0f,%u,%s,%s\n",
                  elapsed, ft.fps, ft.avg_frame_time_ms, ft.p95_frame_time_ms, cpu.total_usage_pct,
                  cpu.core_usage_pct[0], cpu.core_usage_pct[1], cpu.core_usage_pct[2], cpu.core_usage_pct[3],
                  cpu.core_usage_pct[4], cpu.core_usage_pct[5], cpu.core_usage_pct[6], cpu.core_usage_pct[7],
                  cpu.core_usage_pct[8], cpu.core_usage_pct[9], cpu.core_usage_pct[10], cpu.core_usage_pct[11],
                  main_tid,
                  ft.cells_rendered, ft.cells_culled, ft.entities_updated, ft.entities_throttled,
                  static_cast<unsigned>(ft.active_sim_stride), ft.adaptive_obj_dist_m,
                  static_cast<unsigned>(ft.benchmark_phase),
                  top_mod.c_str(), top_rva);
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

    if (is_gui_client_exe()) {
        publish_captured_client_env();
        if (!Dx11Hook::instance().is_installed()) {
            // Retry DX11 hook briefly if injected very early during Arma 3 boot
            for (int attempt = 0; attempt < 20 && g_standalone_running.load(std::memory_order_acquire); ++attempt) {
                if (Dx11Hook::instance().install()) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
        }
        // Install signature-verified native RV4 Visual Culling & Adaptive Sim LOD hooks
        Rv4EngineHooks::instance().install();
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
            Rv4EngineHooks::instance().set_config(g_config.pod);
        }

        // Always lock profiler and redistributor to exact DX11 Present Thread ID
        const uint32_t main_tid = Dx11Hook::instance().present_thread_id();
        if (main_tid != 0) {
            g_profiler.set_target_tid(main_tid);
        }

        // ThreadRedistributor v5 reacts immediately to mode/mask/benchmark transitions,
        // and performs periodic thread discovery only once every 20s (40 ticks).
        // Only isolate CCX1 (0x3F/0xFFC) if external HC/Server processes are actually active in IPC,
        // unless the user explicitly forced manual affinity tuning.
        bool hc_cluster_active = false;
        if (g_ipc.is_open()) {
            SharedServerSlot srv_slot{};
            SharedHcSlot hc_slots[kMaxHeadlessClients]{};
            g_ipc.read_cluster(srv_slot, hc_slots);
            hc_cluster_active = (srv_slot.active != 0) || (hc_slots[0].active != 0) || (hc_slots[1].active != 0);
        }
        const bool periodic_scan = (tick_count == 2) || ((tick_count % 40) == 0);
        redist.tick(
            g_config.pod.enabled != 0,
            (g_config.pod.ccx1_isolate_secondary != 0) && hc_cluster_active,
            g_config.pod.thread_affinity_tuning != 0,
            Rv4EngineHooks::instance().is_benchmark_bypassing(),
            g_cpu_telemetry.logical_cpu_count(),
            main_tid,
            periodic_scan);

        // Log profiler hotspot summary every 30 seconds (only when user enables Profiler in F9)
        if (g_profiler.is_running() && (tick_count % 60) == 0) {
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
        populate_rv4_telemetry(ft, g_config.pod);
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
            char msg[512];
            std::snprintf(msg, sizeof(msg),
                          "[Standalone] FPS=%.1f Avg=%.2fms p95=%.2fms | SQF=%.2fms(sch=%.2f unsch=%.2f pk=%.2f clmp=%u) | VHC(Par=%u Def=%u Throt=%u RPT=%u) | Cells=%u(Cull=%u) Ent=%u(%ux Obj=%.0fm%s) | CPU=%.1f%% (T0=%.0f%% T2=%.0f%% T6=%.0f%% T8=%.0f%%)",
                          ft.fps, ft.avg_frame_time_ms, ft.p95_frame_time_ms,
                          ft.sqf_ms_per_frame, ft.sqf_sched_ms_per_frame, ft.sqf_unsched_ms_per_frame,
                          ft.sqf_peak_block_ms, ft.sqf_sched_clamps_per_frame,
                          ft.vhc_parallel_sim, ft.vhc_deferred_kept, ft.vhc_deferred_throttled, ft.rpt_async_writes,
                          ft.cells_rendered, ft.cells_culled,
                          ft.entities_updated,
                          static_cast<unsigned>(ft.active_sim_stride), ft.adaptive_obj_dist_m,
                          ft.no_gain_rollback ? " ROLLBACK" : "",
                          cpu.total_usage_pct,
                          cpu.core_usage_pct[0], cpu.core_usage_pct[2],
                          cpu.core_usage_pct[6], cpu.core_usage_pct[8]);
            Logger::instance().info("Telemetry", msg);
            if (ft.frame_budget.probe_mask != 0) {
                const auto& fb = ft.frame_budget;
                const float accounted = fb.scripts_ms + fb.job_wait_ms + fb.scene_draw_ms;
                const float other = std::max(0.0f, ft.avg_frame_time_ms - accounted);
                char fbuf[384];
                std::snprintf(fbuf, sizeof(fbuf),
                              "Total=%.2fms | Workers=%u(+%u) | Scripts=%.2fms | JobWait=%.2fms (uSens=%.2fms ParSim=%.2fms) | SceneDraw=%.2fms | Other=%.2fms",
                              ft.avg_frame_time_ms,
                              ft.jobmgr_workers_active, ft.jobmgr_workers_added,
                              fb.scripts_ms, fb.job_wait_ms, ft.usens_wall_ms, fb.par_sim_ms,
                              fb.scene_draw_ms, other);
                Logger::instance().info("FrameBudget", fbuf);
            }
            if (ft.sqf_offender_count > 0) {
                std::string off_msg = "Top SQF Offenders (>=0.4ms):";
                const uint32_t show_n = std::min(ft.sqf_offender_count, 3u);
                for (uint32_t i = 0; i < show_n; ++i) {
                    char obuf[160];
                    std::snprintf(obuf, sizeof(obuf), " #%u[%s %.1fms/s pk=%.1fms %u/s '%s']",
                                  i + 1,
                                  ft.sqf_offenders[i].is_scheduled ? "SCH" : "UNSCH",
                                  ft.sqf_offenders[i].total_ms_per_sec,
                                  ft.sqf_offenders[i].peak_ms,
                                  ft.sqf_offenders[i].calls_per_sec,
                                  ft.sqf_offenders[i].label);
                    off_msg += obuf;
                }
                Logger::instance().info("SQFTop", off_msg);
            }
            if (ft.eachframe_top_count > 0) {
                char hdr[128];
                std::snprintf(hdr, sizeof(hdr), "EachFrame(tot=%.2fms h=%u skip=%u/f):",
                              ft.eachframe_total_ms_per_frame,
                              ft.eachframe_total_handlers,
                              ft.eachframe_skipped_per_frame);
                std::string ef_msg = hdr;
                const uint32_t show_n = std::min(ft.eachframe_top_count, 5u);
                for (uint32_t i = 0; i < show_n; ++i) {
                    const auto& e = ft.eachframe_top[i];
                    char ebuf[160];
                    std::snprintf(ebuf, sizeof(ebuf), " #%d[%.2fms 1/%u sk=%u/s%s '%s']",
                                  e.handler_id, e.avg_ms_per_frame,
                                  static_cast<unsigned>(e.effective_divisor),
                                  e.skipped_per_sec,
                                  e.whitelisted ? " WL" : "",
                                  e.source);
                    ef_msg += ebuf;
                }
                Logger::instance().info("EachFrame", ef_msg);
            }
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
    Rv4EngineHooks::instance().uninstall();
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
        a3perf::Rv4EngineHooks::instance().set_config(a3perf::g_config.pod);
    }

    const auto drain_res = a3perf::g_apply_queue.drain(a3perf::g_config.pod.apply_budget_ms);
    const bool bench_bypass = a3perf::Rv4EngineHooks::instance().is_benchmark_bypassing();
    const bool native_rv4_active = (a3perf::Rv4EngineHooks::instance().active_mask() != 0);

    a3perf::g_hc_runtime.tick(
        a3perf::g_role,
        a3perf::g_config.pod,
        a3perf::g_frame_tracker.fps(),
        a3perf::g_frame_tracker.avg_ms(),
        a3perf::g_ipc,
        a3perf::g_workers,
        a3perf::g_apply_queue);

    // v0.6.1: Never run legacy SQF hideObject CullingRuntime when native RV4 hooks (0xF) are active
    // or during A/B Benchmark bypass (prevents double-culling conflict & list corruption).
    if (!native_rv4_active && !bench_bypass) {
        a3perf::g_culling_runtime.tick(
            a3perf::g_role,
            a3perf::g_config.pod,
            a3perf::g_workers,
            a3perf::g_apply_queue);
    }

    if (!bench_bypass) {
        a3perf::g_dynsim_runtime.tick(
            a3perf::g_role,
            a3perf::g_config.pod,
            a3perf::g_frame_tracker.avg_ms(),
            a3perf::g_frame_tracker.p95_ms(),
            a3perf::g_workers,
            a3perf::g_apply_queue);
    }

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
        a3perf::populate_rv4_telemetry(ft, a3perf::g_config.pod);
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
