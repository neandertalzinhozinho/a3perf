#pragma once

#include "a3perf/types.hpp"

#include <cstdint>
#include <filesystem>
#include <string>

namespace a3perf {

// POD subset mirrored in Shared Memory IPC across DLL, HCs, Server, and Launcher.
struct SharedConfigPod {
    uint8_t preset = static_cast<uint8_t>(PresetId::Balanced);
    uint8_t enabled = 1;
    uint8_t overlay_visible_on_start = 0;
    uint8_t pin_client_to_ccx0 = 0;

    uint32_t worker_threads = 0; // 0 = auto
    uint32_t overlay_hotkey_vk = 0x78; // VK_F9
    float apply_budget_ms = 0.5f;

    // Culling
    uint8_t culling_enabled = 1;
    uint8_t pad0[3]{};
    float culling_min_safe_dist_m = 120.0f;
    float culling_max_dist_m = 1400.0f;
    uint32_t culling_hysteresis_frames = 8;
    float culling_ray_step_m = 12.0f;

    // Dynamic simulation
    uint8_t dynsim_enabled = 1;
    uint8_t pad1[3]{};
    float dynsim_infantry_dist_m = 950.0f;
    float dynsim_vehicle_dist_m = 1600.0f;
    float dynsim_combat_grace_sec = 30.0f;

    // Auto view distance
    uint8_t auto_vd_enabled = 1;
    uint8_t pad2[3]{};
    float target_fps = 60.0f;
    float min_view_distance = 800.0f;
    float max_view_distance = 2600.0f;
    float object_distance_ratio = 0.75f;

    // HC orchestrator
    uint8_t hc_enabled = 1;
    uint8_t pad3[3]{};
    uint32_t hc_count = 2;
    float hc_rebalance_interval_sec = 5.0f;
    float hc_max_load_imbalance = 0.20f;
    float hc_min_fps_threshold = 25.0f;
    uint16_t server_port = 2302;
    uint16_t pad4 = 0;

    // v0.5.0 / v0.6.0: Native RV4 Engine Hooks, Core0+0xFFC Topology, SQF Scheduler Limiter & A/B Benchmark
    uint8_t ccx1_isolate_secondary = 0;     // 0 = Core0(T0+T1) exclusive + 0xFFC(5 cores) for RV4 workers; 1 = 0xFC0(CCX1 only)
    uint8_t engine_culling_enabled = 1;     // Hook Scene_ObjectListPrepareRender (+0x13B9280) - keeps 100% simulation
    uint8_t engine_sim_lod_enabled = 1;     // Hook World_UpdateEntities (+0x13B3580) - bombardment & distant update LOD
    uint8_t engine_shadow_cull_enabled = 1; // Cull distant grid cells in shadow cascade passes (passType >= 2)
    float engine_near_full_sim_dist_m = 200.0f;
    float engine_shadow_max_dist_m = 180.0f;
    uint32_t benchmark_request_id = 0;      // Increment to trigger 30s A/B benchmark (15s OFF -> 15s ON)
    uint8_t sqf_sched_limiter_enabled = 1;  // v0.6.0: Clamp ScriptVM::Simulate (+0x373E20) spawn budget to curb p95 spikes
    uint8_t virtual_hc_enabled = 1;         // v0.7.0: Embedded Virtual HC in cSim::DoWork (+0x1388740)
    uint8_t async_rpt_enabled = 1;          // v0.7.0: Offload .rpt WriteFile/FlushFileBuffers to CCX1 worker thread
    uint8_t pad5 = 0;
    float sqf_sched_budget_ms = 2.0f;       // Adaptive per-frame spawn budget cap in ms (0.5..6.0ms)
    float virtual_hc_near_dist_m = 250.0f;  // Full-rate 1/1 radius around camera for deferred AI/entities

    // v0.8.0: Native EachFrame MissionEventHandler Selective Rate-Limiter (+0x13771C0 / +0x04CB760)
    uint8_t eachframe_limiter_enabled = 1;  // Master switch for EachFrame selective throttling
    uint8_t eachframe_auto_throttle = 1;    // Auto-throttle heavy non-whitelisted EachFrame handlers when FPS < target
    uint8_t eachframe_max_divisor = 3;      // Max auto divisor (2, 3, or 4)
    uint8_t pad6 = 0;
    float eachframe_heavy_threshold_ms = 0.5f; // Handlers averaging >= this ms/frame are eligible for auto-throttling
    struct EachFrameOverridePod {
        int32_t handler_id = -1;
        uint8_t divisor = 0; // 0=auto, 1=1/1, 2=1/2, 3=1/3, 4=1/4
        uint8_t pad[3]{};
    };
    EachFrameOverridePod eachframe_overrides[kMaxEachFrameHandlers]{};
};

struct A3PerfConfig {
    SharedConfigPod pod{};
    std::string arma3_path = "D:\\Steam\\steamapps\\common\\Arma 3";
    std::string extra_mods = "";
    std::string mission_pbo = "";

    static A3PerfConfig from_preset(PresetId preset);
    void apply_preset(PresetId preset);

    bool save_to_file(const std::filesystem::path& path) const;
    bool load_from_file(const std::filesystem::path& path);
};

} // namespace a3perf
