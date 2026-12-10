#pragma once

#include "a3perf/config.hpp"
#include "a3perf/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace a3perf {

// Verified RVAs for Arma3_x64.exe v2.22 (PE ImageBase 0x140000000)
namespace rv4_v222 {
constexpr uint32_t kRvaPrepareRenderCell = 0x013B9280u;
constexpr uint32_t kRvaUpdateEntities    = 0x013B3580u;
constexpr uint32_t kRvaSqfVmExecute      = 0x003603A0u;
constexpr uint32_t kRvaScriptVmSimulate  = 0x00373E20u;
constexpr uint32_t kRvaCSimDoWork        = 0x01388740u;
constexpr uint32_t kRvaTriggerMissionEH  = 0x013771C0u;
constexpr uint32_t kRvaEhItemEvaluate    = 0x004CB760u;
constexpr uint32_t kRvaGameValueNilVtbl  = 0x01D86868u;
// v0.9.0-probe: 6 core RV4 frame phases for exact ms/frame profiling
constexpr uint32_t kRvaSimulateScripts   = 0x013D4EF0u;
constexpr uint32_t kRvaSimulateAI        = 0x013C2110u;
constexpr uint32_t kRvaSimEntParallel    = 0x013D1BD0u;
constexpr uint32_t kRvaJobManagerWait    = 0x003FF440u;
constexpr uint32_t kRvaMainSimSensorList = 0x013C56E0u;
constexpr uint32_t kRvaSceneDraw         = 0x013B7020u;
// v0.9.0: Native RV4 uSens & AI Subgroup Plan Budget Bridge
constexpr uint32_t kRvaUsensUnitCallback = 0x0139CCC0u;
constexpr uint32_t kRvaWorldUpdateSens   = 0x013B2240u;
constexpr uint32_t kRvaQpcElapsedSec     = 0x003D8CB0u;
constexpr uint32_t kRvaAiBrainUpdSens    = 0x0159E470u;
// v0.9.2: Native RV4 GJobManager CPU Unlocker (5 -> 11 enfWorkShort workers)
constexpr uint32_t kRvaGJobManagerPtr    = 0x0247B400u;
constexpr uint32_t kRvaWorkerCtxInit     = 0x003FC900u;
constexpr uint32_t kRvaWorkerThreadSpawn = 0x003FEB20u;
constexpr uint32_t kRvaEnfWorkShortLoop  = 0x003FE7B0u;
constexpr uint32_t kRvaGetWorkerCount    = 0x00400150u;
// v0.9.4: Post-simulation entity callback loop (+0x13D5930)
constexpr uint32_t kRvaPostSimEntities   = 0x013D5930u;
constexpr uint32_t kRvaCheckPauseA       = 0x01A914C0u;
constexpr uint32_t kRvaCheckPauseB       = 0x01A913F0u;
constexpr uint32_t kRvaSubsys1970        = 0x00B4ED40u;
constexpr uint32_t kRvaSubsys1978        = 0x00B538F0u;

constexpr uint32_t kRvaGWorld            = 0x0251EE58u;
constexpr uint32_t kRvaGSoundScene       = 0x024B1490u;
constexpr uint32_t kRvaSoundGate         = 0x025289D0u;
constexpr uint32_t kRvaPauseFlag         = 0x0255E9FDu;

// 14 entity update arrays on GWorld: {data_ptr_offset, count_i32_offset, pause_gated, primary_unthrottled}
struct EntityArrayDesc {
    uint32_t ptr_offset;
    uint32_t count_offset;
    bool pause_gated;
    bool always_full_rate;
};

inline constexpr std::array<EntityArrayDesc, 14> kWorldEntityArrays = {{
    {0x1D20u, 0x1D28u, false, true},  // primary vehicles
    {0x1DE8u, 0x1DF0u, false, true},  // fast projectiles / missiles
    {0x1EB0u, 0x1EB8u, false, false},
    {0x1F78u, 0x1F80u, false, false},
    {0x2048u, 0x2050u, true,  false},
    {0x2110u, 0x2118u, true,  false},
    {0x21D8u, 0x21E0u, true,  false},
    {0x22A0u, 0x22A8u, true,  false},
    {0x2370u, 0x2378u, false, false},
    {0x2438u, 0x2440u, false, false},
    {0x2500u, 0x2508u, false, false},
    {0x25C8u, 0x25D0u, false, false}, // heavy cloudlets / ambient / bombardment effects
    {0x2690u, 0x2698u, false, false},
    {0x1C50u, 0x1C58u, false, false},
}};
} // namespace rv4_v222

struct Rv4SignatureReport {
    bool prepare_render_ok = false;
    bool update_entities_ok = false;
    bool sqf_vm_ok = false;
    bool script_vm_sim_ok = false;
    bool csim_dowork_ok = false;
    bool trigger_mission_eh_ok = false;
    bool eh_item_eval_ok = false;
    bool probe_sim_scripts_ok = false;
    bool probe_sim_ai_ok = false;
    bool probe_par_sim_ok = false;
    bool probe_job_wait_ok = false;
    bool probe_sensor_main_ok = false;
    bool probe_scene_draw_ok = false;
    bool usens_bridge_ok = false;
    bool jobmgr_unlock_ok = false;
    bool post_sim_entities_ok = false;
    uint32_t resolved_gworld_rva = 0;
};

// Verifies exact prolog bytes and RIP-relative GWorld offset before allowing any hook installation.
Rv4SignatureReport verify_rv4_v222_image(const uint8_t* image_base, size_t image_size) noexcept;

// Smooth, slew-rate-limited adaptive visual culling & entity update LOD controller targeting 60 FPS.
class AdaptiveRv4Controller {
public:
    static constexpr size_t kHysteresisSlots = 4096;
    static constexpr float kHysteresisBandM = 18.0f;

    AdaptiveRv4Controller() noexcept;

    void reset(const SharedConfigPod& cfg) noexcept;

    // Called once per rendered frame (or telemetry tick) with elapsed dt_sec and smoothed avg_frame_ms.
    void update_frame_budget(float dt_sec, float avg_frame_ms, const SharedConfigPod& cfg) noexcept;

    // Evaluates whether a 50m x 50m ObjectList GridCell should be submitted to the renderer.
    // Returning false skips draw-call submission while leaving simulation/AI 100% untouched.
    bool should_render_cell(uintptr_t cell_ptr,
                            uint8_t pass_type,
                            float edge_dist_m,
                            const SharedConfigPod& cfg) noexcept;

    // Computes time-slicing stride (1, 2, or 4) for an entity array in World::UpdateEntities,
    // including instant frame-0 bombardment burst protection when effect counts spike.
    uint8_t compute_array_stride(size_t array_idx,
                                 int32_t array_count,
                                 const SharedConfigPod& cfg) const noexcept;

    float adaptive_obj_dist_m() const noexcept { return adaptive_obj_dist_m_; }
    float adaptive_shadow_dist_m() const noexcept { return adaptive_shadow_dist_m_; }
    uint8_t active_sim_stride() const noexcept { return active_sim_stride_; }
    bool is_no_gain_rollback() const noexcept { return no_gain_rollback_; }

private:
    struct CellCacheSlot {
        uintptr_t tag = 0;
        bool culled = false;
    };

    float adaptive_obj_dist_m_ = 1400.0f;
    float adaptive_shadow_dist_m_ = 180.0f;
    uint8_t active_sim_stride_ = 1;

    // v0.5.1: No-Gain Rollback (restores visual quality when bottleneck is SQF/AI, not render)
    bool cut_eval_active_ = false;
    bool no_gain_rollback_ = false;
    float cut_eval_timer_sec_ = 0.0f;
    float cut_baseline_ms_ = 0.0f;
    float rollback_cooldown_sec_ = 0.0f;

    std::array<CellCacheSlot, kHysteresisSlots> cell_cache_{};
};

// Automatic 30-second A/B Benchmark state machine:
//   Phase 1 (15s): Baseline OFF (all A3Perf hooks & redistributor bypassed; 1s settle + 14s measure)
//   Phase 2 (15s): Active ON   (all A3Perf optimizations active; 1s settle + 14s measure)
class AbBenchmarkController {
public:
    static constexpr float kPhaseDurationSec = 15.0f;
    static constexpr float kWarmupDiscardSec = 1.0f;

    void check_trigger(uint32_t request_id) noexcept;
    void start_now() noexcept;
    void on_frame_ms(float frame_ms) noexcept;

    bool is_running() const noexcept {
        return phase_ == BenchmarkPhase::BaselineOff || phase_ == BenchmarkPhase::ActiveOn;
    }
    bool should_bypass_optimizations() const noexcept {
        return phase_ == BenchmarkPhase::BaselineOff;
    }

    BenchmarkPhase phase() const noexcept { return phase_; }
    float phase_remaining_sec() const noexcept;

    float off_avg_fps() const noexcept { return off_avg_fps_; }
    float off_p95_ms() const noexcept { return off_p95_ms_; }
    float on_avg_fps() const noexcept { return on_avg_fps_; }
    float on_p95_ms() const noexcept { return on_p95_ms_; }

    // Returns true once right after transitioning to Completed so caller can log the report.
    bool consume_completed_event() noexcept;

private:
    static void compute_stats(std::vector<float>& samples_ms, float& out_fps, float& out_p95_ms) noexcept;

    uint32_t last_request_id_ = 0;
    BenchmarkPhase phase_ = BenchmarkPhase::Idle;
    float phase_elapsed_sec_ = 0.0f;
    bool completed_event_pending_ = false;

    std::vector<float> current_samples_ms_;
    float off_avg_fps_ = 0.0f;
    float off_p95_ms_ = 0.0f;
    float on_avg_fps_ = 0.0f;
    float on_p95_ms_ = 0.0f;
};

} // namespace a3perf
