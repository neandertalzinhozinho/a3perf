#pragma once

#include "a3perf/config.hpp"
#include "a3perf/rv4_controller.hpp"
#include "a3perf/types.hpp"

#include <cstdint>

namespace a3perf {

struct Rv4HooksTelemetry {
    uint8_t hooks_active_mask = 0; // bit0=Prep, bit1=UpdEnt, bit2=SqfVm, bit3=ScriptVm, bit7=uSens; bits 4-6 reservados (nunca instalados)
    uint32_t build_id = 0; // Rv4BuildId detectada (154220/154245; 0 = desconhecida/não instalada)
    bool work_stealing_hook_active = false; // hook GetWorkerCount instalado (requer build com assinaturas de jobmgr)
    uint8_t active_sim_stride = 1;
    BenchmarkPhase bench_phase = BenchmarkPhase::Idle;
    bool bypass_optimizations = false;
    bool no_gain_rollback = false;

    uint32_t cells_rendered = 0;
    uint32_t cells_culled = 0;
    uint32_t entities_updated = 0;
    uint32_t entities_throttled = 0;

    float adaptive_obj_dist_m = 1400.0f;
    float adaptive_shadow_dist_m = 180.0f;

    float sqf_ms_per_frame = 0.0f;
    float sqf_peak_block_ms = 0.0f;
    float sqf_sched_ms_per_frame = 0.0f;
    float sqf_unsched_ms_per_frame = 0.0f;
    uint32_t sqf_calls_per_frame = 0;
    uint32_t sqf_sched_clamps_per_frame = 0;

    uint32_t vhc_parallel_sim = 0;
    uint32_t vhc_deferred_kept = 0;
    uint32_t vhc_deferred_throttled = 0;
    uint32_t rpt_async_writes = 0;

    uint32_t sqf_offender_count = 0;
    SqfOffenderEntry sqf_offenders[kMaxSqfOffenders]{};

    float eachframe_total_ms_per_frame = 0.0f;
    uint32_t eachframe_total_handlers = 0;
    uint32_t eachframe_skipped_per_frame = 0;
    uint32_t eachframe_top_count = 0;
    EachFrameEntry eachframe_top[kMaxEachFrameHandlers]{};

    FrameBudgetProbe frame_budget{};

    float usens_wall_ms = 0.0f;
    uint32_t usens_units_run = 0;
    uint32_t usens_units_skipped = 0;
    uint32_t ai_plan_clamps = 0;

    uint32_t jobmgr_workers_initial = 0;
    uint32_t jobmgr_workers_active = 0;
    uint32_t jobmgr_workers_added = 0;
    uint32_t jobmgr_contexts_active = 0;

    float bench_phase_remaining_s = 0.0f;
    float bench_off_avg_fps = 0.0f;
    float bench_off_p95_ms = 0.0f;
    float bench_on_avg_fps = 0.0f;
    float bench_on_p95_ms = 0.0f;

    // v0.9.19: Universal Multi-Core HC Bridge + Native C++ Transfer + EntSimLOD
    bool net_server_active = false;
    bool net_hc_bridge_unlocked = false;
    uint8_t hc_connected_count = 0;
    uint32_t hc_groups_transferred = 0;
    float ent_sim_lod_skip_pct = 0.0f;

    // v0.9.27: Visual PID Governor + Dual-Route Dedicated CCX1 + Frustum Sim LOD
    float pid_obj_vd_m = 0.0f;
    float pid_shd_vd_m = 0.0f;
    uint32_t frustum_culled_pct = 0;
    uint8_t dual_route_mode = 0;         // 0=None, 1=Host+HC, 2=DedicatedCCX1+PureClient
    uint8_t dedicated_req_state = 0;     // 0=Idle, 1=Requested, 2=Ready, 3=FallbackSP
    uint32_t dedicated_req_id = 0;
    char dedicated_mission_template[128]{};
};

class Rv4EngineHooks {
public:
    static Rv4EngineHooks& instance();

    // Verifies Arma3_x64.exe v2.22 signatures and installs MinHook detours safely.
    // Returns bitmask of installed hooks (0 if running in test harness or mismatched game version).
    uint8_t install();
    void uninstall();

    uint8_t active_mask() const noexcept;

    // Updates live config snapshot (lock-free seqlock/atomic copy for render & sim hooks).
    void set_config(const SharedConfigPod& cfg) noexcept;

    // v0.9.25 P0: Notifies RV4 hooks when Host is isolated to CCX0 (0x3F) so GJobManager caps to 4 workers.
    void set_ccx0_isolated(bool active) noexcept;
    bool is_ccx0_isolated() const noexcept;

    // Called once per DX11 Present on the authoritative RV4 Main Thread.
    void on_present_frame(float last_frame_ms, float avg_frame_ms, uint32_t main_tid) noexcept;

    // Returns latest per-frame counters & A/B benchmark metrics.
    Rv4HooksTelemetry snapshot_telemetry() const noexcept;

    // True during the 15s Baseline OFF phase of the automatic A/B benchmark.
    bool is_benchmark_bypassing() const noexcept;

private:
    Rv4EngineHooks() = default;
    ~Rv4EngineHooks();
};

} // namespace a3perf
