#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace a3perf {

constexpr uint32_t kMaxLogicalCpus = 64;
constexpr uint32_t kMaxHeadlessClients = 4;
constexpr uint32_t kMaxSqfOffenders = 5;
constexpr uint32_t kMaxEachFrameHandlers = 8;

struct SqfOffenderEntry {
    char label[72]{};
    float total_ms_per_sec = 0.0f;
    float peak_ms = 0.0f;
    uint32_t calls_per_sec = 0;
    uint8_t is_scheduled = 0; // 0 = UNSCHED (call/EachFrame), 1 = SCHED (spawn)
    uint8_t pad[3]{};
};

// v0.8.0: Individual MissionEventHandler("EachFrame") telemetry & rate-limiter entry
struct EachFrameEntry {
    int32_t handler_id = -1;
    float avg_ms_per_frame = 0.0f;
    float peak_ms = 0.0f;
    uint32_t calls_per_sec = 0;
    uint32_t skipped_per_sec = 0;
    uint8_t effective_divisor = 1; // 1=full, 2=1/2, 3=1/3, 4=1/4
    uint8_t user_override = 0;     // 0=auto, 1..4=forced divisor
    uint8_t whitelisted = 0;       // 1=protected (camera/input/ui)
    uint8_t pad = 0;
    char source[64]{};             // Exact RStringData+0x10 snippet from EventHandlerItem
};

// v0.9.0-probe: Lock-free per-phase RV4 engine frame budget breakdown (ms/frame on Main Thread)
struct FrameBudgetProbe {
    float scripts_ms = 0.0f;     // World::SimulateScripts (+0x13D4EF0)
    float sim_ai_ms = 0.0f;      // World::SimulateAI (+0x13C2110)
    float par_sim_ms = 0.0f;     // World::SimulateEntitiesParallel (+0x13D1BD0)
    float job_wait_ms = 0.0f;    // GJobManager::Wait (+0x003FF440) on Main Thread
    float sensor_main_ms = 0.0f; // World::MainSim_SensorList (+0x13C56E0)
    float scene_draw_ms = 0.0f;  // Scene::Draw (+0x13B7020)
    uint8_t probe_mask = 0;      // 6 bits (0x3F = all 6 engine phase probes active)
    uint8_t pad[3]{};
};

enum class ProcessRole : uint8_t {
    Unknown = 0,
    ClientSP = 1,       // Singleplayer / Editor solo
    ClientMP = 2,       // Multiplayer client (connected to local or remote server)
    HostLAN = 3,        // Listen server (player + server in one process)
    DedicatedServer = 4,// arma3server_x64.exe
    HeadlessClient = 5  // arma3server_x64.exe / arma3_x64.exe -client (no interface)
};

enum class PresetId : uint8_t {
    MaxFps = 0,
    Balanced = 1,
    Fidelity = 2,
    MultiCoreHC = 3,
    Custom = 4
};

enum class BenchmarkPhase : uint8_t {
    Idle = 0,
    BaselineOff = 1, // 15s with A3Perf optimizations bypassed
    ActiveOn = 2,    // 15s with A3Perf optimizations enabled
    Completed = 3
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    Vec3 operator+(const Vec3& o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const noexcept { return {x * s, y * s, z * s}; }

    float length_sq() const noexcept { return x * x + y * y + z * z; }
};

struct AABB {
    Vec3 min{};
    Vec3 max{};
};

struct CpuSnapshot {
    uint32_t logical_count = 0;
    float total_usage_pct = 0.0f;
    std::array<float, kMaxLogicalCpus> core_usage_pct{};
    double timestamp_sec = 0.0;
};

struct FrameTelemetry {
    float frame_time_ms = 0.0f;
    float avg_frame_time_ms = 0.0f;
    float p95_frame_time_ms = 0.0f;
    float fps = 0.0f;
    float apply_budget_used_ms = 0.0f;
    uint32_t commands_applied = 0;
    uint32_t commands_queued = 0;
    uint32_t units_tracked = 0;
    uint32_t units_culled = 0;
    uint32_t groups_simulated = 0;
    uint32_t groups_suspended = 0;
    float current_view_distance = 1600.0f;
    float current_object_distance = 1200.0f;
    ProcessRole role = ProcessRole::Unknown;

    // v0.5.0+: Native RV4 Engine Hooks & Core0/0xFFC Thread Topology telemetry
    uint8_t rv4_hooks_active = 0;   // bit0=PrepRender, bit1=UpdEnt, bit2=SqfVm, bit3=ScriptVm, bit4=VirtualHC, bit5=TriggerMEH, bit6=EHItemEval
    uint8_t active_sim_stride = 1;  // 1, 2, or 4
    uint8_t benchmark_phase = 0;    // BenchmarkPhase
    uint8_t ccx1_isolated = 0;      // 1 = 0xFC0 (T6..T11), 0 = 0xFFC (T2..T11, Core0 T0+T1 exclusive)
    uint8_t no_gain_rollback = 0;   // v0.5.1: 1 = visual cut rolled back (bottleneck is SQF/AI)
    uint8_t pad_v051[3]{};

    uint32_t cells_rendered = 0;
    uint32_t cells_culled = 0;
    uint32_t entities_updated = 0;
    uint32_t entities_throttled = 0;

    float adaptive_obj_dist_m = 1400.0f;
    float adaptive_shadow_dist_m = 180.0f;

    // v0.5.1 / v0.6.0: Live SQF VM Main Thread instrumentation (+0x3603A0 & +0x373E20)
    float sqf_ms_per_frame = 0.0f;
    float sqf_peak_block_ms = 0.0f;
    float sqf_sched_ms_per_frame = 0.0f;    // Scheduled (spawn/execVM, canSuspend=1)
    float sqf_unsched_ms_per_frame = 0.0f;  // Unscheduled (call/EachFrame/EH, canSuspend=0)
    uint32_t sqf_calls_per_frame = 0;
    uint32_t sqf_sched_clamps_per_frame = 0; // Times ScriptVM::Simulate budget was clamped

    // v0.7.0: Embedded Virtual HC (cSim::DoWork +0x1388740) & Async RPT Offload
    uint32_t vhc_parallel_sim = 0;
    uint32_t vhc_deferred_kept = 0;
    uint32_t vhc_deferred_throttled = 0;
    uint32_t rpt_async_writes = 0;

    // v0.7.1: Top 5 heavy SQF scripts/expressions (>=0.4ms) identified live from VMContext
    uint32_t sqf_offender_count = 0;
    SqfOffenderEntry sqf_offenders[kMaxSqfOffenders]{};

    // v0.8.0: Native EachFrame MissionEventHandler profiler & selective rate-limiter
    float eachframe_total_ms_per_frame = 0.0f;
    uint32_t eachframe_total_handlers = 0;
    uint32_t eachframe_skipped_per_frame = 0;
    uint32_t eachframe_top_count = 0;
    EachFrameEntry eachframe_top[kMaxEachFrameHandlers]{};

    // v0.9.0-probe: Lock-free RV4 internal frame budget breakdown
    FrameBudgetProbe frame_budget{};

    // v0.9.0: Native RV4 uSens & AI Plan Budget Bridge telemetry (+0x139CCC0 / +0x13B2240)
    float usens_wall_ms = 0.0f;         // Total World::UpdateSensors wall ms/frame
    uint32_t usens_units_run = 0;       // High-priority AI sensor updates executed
    uint32_t usens_units_skipped = 0;   // Low-priority AI sensor updates deferred cleanly
    uint32_t ai_plan_clamps = 0;        // Times GWorld+0x2C88 AI subgroup planning budget was clamped

    // v0.9.2: Native RV4 GJobManager CPU Unlocker (5 -> 11 enfWorkShort workers = ALL 12 threads!)
    uint32_t jobmgr_workers_initial = 0; // Stock enfWorkShort worker count (5 on 6C/12T)
    uint32_t jobmgr_workers_active = 0;  // Unlocked enfWorkShort worker count (11 on 6C/12T)
    uint32_t jobmgr_workers_added = 0;   // Extra native enfWorkShort workers spawned (+6)
    uint32_t jobmgr_contexts_active = 0; // Active GJobManager WorkerContexts (10 -> 16)

    // v0.5.0: Automatic 30s A/B Benchmark (15s OFF -> 15s ON)
    float bench_phase_remaining_s = 0.0f;
    float bench_off_avg_fps = 0.0f;
    float bench_off_p95_ms = 0.0f;
    float bench_on_avg_fps = 0.0f;
    float bench_on_p95_ms = 0.0f;

    // v0.9.19: Universal Multi-Core HC Bridge + Native C++ Transfer + EntSimLOD live telemetry
    uint8_t net_server_active = 0;       // 1 = *(GNetworkManager+0x50) != null (Host LAN / Loopback active)
    uint8_t net_hc_bridge_unlocked = 0;  // 1 = 127.0.0.1 injected in +0x9D0 & kickDuplicate=0
    uint8_t hc_connected_count = 0;      // Live count of Headless Clients (flags & 0x08) in NetworkServer+0x2E0
    uint8_t ccx_host_isolated = 0;       // 1 = Host isolated to CCX0 (0x03F) while HCs run on CCX1 (0xFC0)
    uint32_t hc_groups_transferred = 0;  // Cumulative AI groups transferred to HCs via native C++ SQF bridge
    float ent_sim_lod_skip_pct = 0.0f;   // Entity::SimulateStep (+0x10F89D0) skip % (0..100)

    // v0.9.24: PresentWait breakdown + Process/System RAM telemetry
    float present_wait_ms = 0.0f;        // EMA time spent inside IDXGISwapChain::Present
    uint32_t host_ws_mb = 0;             // Current process Working Set (MB)
    uint32_t sys_ram_avail_mb = 0;       // System available physical RAM (MB)

    // v0.9.27: Visual PID Governor + Dual-Route Dedicated CCX1 + Frustum Sim LOD
    float pid_obj_vd_m = 0.0f;
    float pid_shd_vd_m = 0.0f;
    uint32_t frustum_culled_pct = 0;
    uint8_t dual_route_mode = 0;         // 0=None, 1=Host+HC, 2=DedicatedCCX1+PureClient
    uint8_t dedicated_req_state = 0;     // 0=Idle, 1=Requested, 2=Ready, 3=FallbackSP
    uint8_t pad_v27[2]{};
    uint32_t dedicated_req_id = 0;
    char dedicated_mission_template[128]{};
};

inline const char* role_to_string(ProcessRole r) noexcept {
    switch (r) {
        case ProcessRole::ClientSP: return "ClientSP";
        case ProcessRole::ClientMP: return "ClientMP";
        case ProcessRole::HostLAN: return "HostLAN";
        case ProcessRole::DedicatedServer: return "DedicatedServer";
        case ProcessRole::HeadlessClient: return "HeadlessClient";
        default: return "Unknown";
    }
}

inline const char* preset_to_string(PresetId p) noexcept {
    switch (p) {
        case PresetId::MaxFps: return "MaxFPS";
        case PresetId::Balanced: return "Balanced";
        case PresetId::Fidelity: return "Fidelity";
        case PresetId::MultiCoreHC: return "MultiCoreHC";
        case PresetId::Custom: return "Custom";
        default: return "Balanced";
    }
}

} // namespace a3perf
