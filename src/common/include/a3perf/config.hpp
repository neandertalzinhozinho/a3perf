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
