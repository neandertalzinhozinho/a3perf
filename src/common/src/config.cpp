#include "a3perf/config.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>

namespace a3perf {

using json = nlohmann::json;

A3PerfConfig A3PerfConfig::from_preset(PresetId preset) {
    A3PerfConfig cfg;
    cfg.apply_preset(preset);
    return cfg;
}

void A3PerfConfig::apply_preset(PresetId preset) {
    pod.preset = static_cast<uint8_t>(preset);
    pod.enabled = 1;

    switch (preset) {
        case PresetId::MaxFps:
            pod.apply_budget_ms = 0.40f;
            pod.culling_enabled = 1;
            pod.culling_min_safe_dist_m = 90.0f;
            pod.culling_max_dist_m = 1000.0f;
            pod.culling_hysteresis_frames = 5;
            pod.culling_ray_step_m = 10.0f;
            pod.dynsim_enabled = 1;
            pod.dynsim_infantry_dist_m = 700.0f;
            pod.dynsim_vehicle_dist_m = 1200.0f;
            pod.dynsim_combat_grace_sec = 20.0f;
            pod.auto_vd_enabled = 1;
            pod.target_fps = 65.0f;
            pod.min_view_distance = 650.0f;
            pod.max_view_distance = 2000.0f;
            pod.object_distance_ratio = 0.65f;
            pod.hc_enabled = 1;
            pod.hc_count = 2;
            pod.pin_client_to_ccx0 = 0;
            pod.ccx1_isolate_secondary = 0;
            pod.engine_culling_enabled = 0;
            pod.engine_sim_lod_enabled = 1;
            pod.engine_shadow_cull_enabled = 0;
            pod.engine_near_full_sim_dist_m = 160.0f;
            pod.engine_shadow_max_dist_m = 130.0f;
            pod.sqf_sched_limiter_enabled = 1;
            pod.sqf_sched_budget_ms = 1.5f;
            pod.eachframe_limiter_enabled = 0;
            pod.eachframe_auto_throttle = 0;
            pod.eachframe_max_divisor = 4;
            pod.eachframe_heavy_threshold_ms = 0.5f;
            pod.usens_bridge_enabled = 1;
            pod.usens_budget_ms = 1.6f;
            pod.ai_plan_budget_ms = 0.9f;
            pod.thread_affinity_tuning = 0;
            pod.jobmgr_unlock_enabled = 1;
            pod.work_stealing_chunks_enabled = 1;
            break;

        case PresetId::Balanced:
            pod.apply_budget_ms = 0.50f;
            pod.culling_enabled = 1;
            pod.culling_min_safe_dist_m = 150.0f;
            pod.culling_max_dist_m = 1400.0f;
            pod.culling_hysteresis_frames = 8;
            pod.culling_ray_step_m = 12.0f;
            pod.dynsim_enabled = 1;
            pod.dynsim_infantry_dist_m = 950.0f;
            pod.dynsim_vehicle_dist_m = 1600.0f;
            pod.dynsim_combat_grace_sec = 30.0f;
            pod.auto_vd_enabled = 1;
            pod.target_fps = 60.0f;
            pod.min_view_distance = 800.0f;
            pod.max_view_distance = 2600.0f;
            pod.object_distance_ratio = 0.75f;
            pod.hc_enabled = 1;
            pod.hc_count = 2;
            pod.pin_client_to_ccx0 = 0;
            pod.ccx1_isolate_secondary = 0;
            pod.engine_culling_enabled = 0;
            pod.engine_sim_lod_enabled = 1;
            pod.engine_shadow_cull_enabled = 0;
            pod.engine_near_full_sim_dist_m = 200.0f;
            pod.engine_shadow_max_dist_m = 180.0f;
            pod.sqf_sched_limiter_enabled = 1;
            pod.sqf_sched_budget_ms = 2.0f;
            pod.eachframe_limiter_enabled = 0;
            pod.eachframe_auto_throttle = 0;
            pod.eachframe_max_divisor = 3;
            pod.eachframe_heavy_threshold_ms = 0.5f;
            pod.usens_bridge_enabled = 1;
            pod.usens_budget_ms = 2.2f;
            pod.ai_plan_budget_ms = 1.2f;
            pod.thread_affinity_tuning = 0;
            pod.jobmgr_unlock_enabled = 1;
            pod.work_stealing_chunks_enabled = 1;
            break;

        case PresetId::Fidelity:
            pod.apply_budget_ms = 0.60f;
            pod.culling_enabled = 1;
            pod.culling_min_safe_dist_m = 250.0f;
            pod.culling_max_dist_m = 2400.0f;
            pod.culling_hysteresis_frames = 14;
            pod.culling_ray_step_m = 15.0f;
            pod.dynsim_enabled = 1;
            pod.dynsim_infantry_dist_m = 1400.0f;
            pod.dynsim_vehicle_dist_m = 2200.0f;
            pod.dynsim_combat_grace_sec = 45.0f;
            pod.auto_vd_enabled = 0;
            pod.target_fps = 50.0f;
            pod.min_view_distance = 1400.0f;
            pod.max_view_distance = 3800.0f;
            pod.object_distance_ratio = 0.85f;
            pod.hc_enabled = 1;
            pod.hc_count = 2;
            pod.pin_client_to_ccx0 = 0;
            pod.ccx1_isolate_secondary = 0;
            pod.engine_culling_enabled = 1;
            pod.engine_sim_lod_enabled = 1;
            pod.engine_shadow_cull_enabled = 0;
            pod.engine_near_full_sim_dist_m = 300.0f;
            pod.engine_shadow_max_dist_m = 280.0f;
            pod.sqf_sched_limiter_enabled = 1;
            pod.sqf_sched_budget_ms = 3.0f;
            break;

        case PresetId::MultiCoreHC:
            pod.apply_budget_ms = 0.50f;
            pod.culling_enabled = 1;
            pod.culling_min_safe_dist_m = 150.0f;
            pod.culling_max_dist_m = 1600.0f;
            pod.culling_hysteresis_frames = 8;
            pod.culling_ray_step_m = 12.0f;
            pod.dynsim_enabled = 1;
            pod.dynsim_infantry_dist_m = 1100.0f;
            pod.dynsim_vehicle_dist_m = 1800.0f;
            pod.dynsim_combat_grace_sec = 35.0f;
            pod.auto_vd_enabled = 1;
            pod.target_fps = 60.0f;
            pod.min_view_distance = 900.0f;
            pod.max_view_distance = 2800.0f;
            pod.object_distance_ratio = 0.78f;
            pod.hc_enabled = 1;
            pod.hc_count = 2;
            pod.hc_rebalance_interval_sec = 4.0f;
            pod.hc_max_load_imbalance = 0.15f;
            pod.hc_min_fps_threshold = 28.0f;
            pod.pin_client_to_ccx0 = 0;
            pod.ccx1_isolate_secondary = 0;
            pod.engine_culling_enabled = 0;
            pod.engine_sim_lod_enabled = 1;
            pod.engine_shadow_cull_enabled = 0;
            pod.engine_near_full_sim_dist_m = 200.0f;
            pod.engine_shadow_max_dist_m = 180.0f;
            pod.sqf_sched_limiter_enabled = 1;
            pod.sqf_sched_budget_ms = 2.0f;
            pod.eachframe_limiter_enabled = 0;
            pod.eachframe_auto_throttle = 0;
            pod.eachframe_max_divisor = 3;
            pod.eachframe_heavy_threshold_ms = 0.5f;
            pod.usens_bridge_enabled = 1;
            pod.usens_budget_ms = 2.2f;
            pod.ai_plan_budget_ms = 1.2f;
            pod.thread_affinity_tuning = 0;
            pod.jobmgr_unlock_enabled = 1;
            pod.work_stealing_chunks_enabled = 1;
            break;

        case PresetId::Custom:
        default:
            break;
    }
}

bool A3PerfConfig::save_to_file(const std::filesystem::path& path) const {
    try {
        std::error_code ec;
        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path(), ec);
        }

        json j;
        j["schema_version"] = 94;
        j["preset"] = pod.preset;
        j["enabled"] = (pod.enabled != 0);
        j["overlay_visible_on_start"] = (pod.overlay_visible_on_start != 0);
        j["pin_client_to_ccx0"] = (pod.pin_client_to_ccx0 != 0);
        j["worker_threads"] = pod.worker_threads;
        j["overlay_hotkey_vk"] = pod.overlay_hotkey_vk;
        j["apply_budget_ms"] = pod.apply_budget_ms;

        j["culling"] = {
            {"enabled", pod.culling_enabled != 0},
            {"min_safe_dist_m", pod.culling_min_safe_dist_m},
            {"max_dist_m", pod.culling_max_dist_m},
            {"hysteresis_frames", pod.culling_hysteresis_frames},
            {"ray_step_m", pod.culling_ray_step_m}
        };

        j["dynsim"] = {
            {"enabled", pod.dynsim_enabled != 0},
            {"infantry_dist_m", pod.dynsim_infantry_dist_m},
            {"vehicle_dist_m", pod.dynsim_vehicle_dist_m},
            {"combat_grace_sec", pod.dynsim_combat_grace_sec}
        };

        j["auto_vd"] = {
            {"enabled", pod.auto_vd_enabled != 0},
            {"target_fps", pod.target_fps},
            {"min_view_distance", pod.min_view_distance},
            {"max_view_distance", pod.max_view_distance},
            {"object_distance_ratio", pod.object_distance_ratio}
        };

        j["hc"] = {
            {"enabled", pod.hc_enabled != 0},
            {"count", pod.hc_count},
            {"rebalance_interval_sec", pod.hc_rebalance_interval_sec},
            {"max_load_imbalance", pod.hc_max_load_imbalance},
            {"min_fps_threshold", pod.hc_min_fps_threshold},
            {"server_port", pod.server_port}
        };

        j["rv4_engine"] = {
            {"ccx1_isolate_secondary", pod.ccx1_isolate_secondary != 0},
            {"engine_culling_enabled", pod.engine_culling_enabled != 0},
            {"engine_sim_lod_enabled", pod.engine_sim_lod_enabled != 0},
            {"engine_shadow_cull_enabled", pod.engine_shadow_cull_enabled != 0},
            {"near_full_sim_dist_m", pod.engine_near_full_sim_dist_m},
            {"shadow_max_dist_m", pod.engine_shadow_max_dist_m},
            {"sqf_sched_limiter_enabled", pod.sqf_sched_limiter_enabled != 0},
            {"sqf_sched_budget_ms", pod.sqf_sched_budget_ms},
            {"virtual_hc_enabled", pod.virtual_hc_enabled != 0},
            {"virtual_hc_near_dist_m", pod.virtual_hc_near_dist_m},
            {"async_rpt_enabled", pod.async_rpt_enabled != 0},
            {"eachframe_limiter_enabled", pod.eachframe_limiter_enabled != 0},
            {"eachframe_auto_throttle", pod.eachframe_auto_throttle != 0},
            {"eachframe_max_divisor", pod.eachframe_max_divisor},
            {"eachframe_heavy_threshold_ms", pod.eachframe_heavy_threshold_ms},
            {"usens_bridge_enabled", pod.usens_bridge_enabled != 0},
            {"usens_budget_ms", pod.usens_budget_ms},
            {"ai_plan_budget_ms", pod.ai_plan_budget_ms},
            {"thread_affinity_tuning", pod.thread_affinity_tuning != 0},
            {"jobmgr_unlock_enabled", pod.jobmgr_unlock_enabled != 0},
            {"work_stealing_chunks_enabled", pod.work_stealing_chunks_enabled != 0}
        };

        j["paths"] = {
            {"arma3_path", arma3_path},
            {"extra_mods", extra_mods},
            {"mission_pbo", mission_pbo}
        };

        std::ofstream out(path, std::ios::out | std::ios::trunc);
        if (!out.is_open()) return false;
        out << j.dump(2) << '\n';
        return out.good();
    } catch (...) {
        return false;
    }
}

bool A3PerfConfig::load_from_file(const std::filesystem::path& path) {
    try {
        std::ifstream in(path);
        if (!in.is_open()) return false;

        json j;
        in >> j;

        pod.preset = j.value("preset", pod.preset);
        pod.enabled = j.value("enabled", pod.enabled != 0) ? 1 : 0;
        pod.overlay_visible_on_start = j.value("overlay_visible_on_start", pod.overlay_visible_on_start != 0) ? 1 : 0;
        pod.pin_client_to_ccx0 = j.value("pin_client_to_ccx0", pod.pin_client_to_ccx0 != 0) ? 1 : 0;
        pod.worker_threads = j.value("worker_threads", pod.worker_threads);
        pod.overlay_hotkey_vk = j.value("overlay_hotkey_vk", pod.overlay_hotkey_vk);
        pod.apply_budget_ms = std::clamp(j.value("apply_budget_ms", pod.apply_budget_ms), 0.1f, 5.0f);

        if (j.contains("culling")) {
            const auto& c = j["culling"];
            pod.culling_enabled = c.value("enabled", pod.culling_enabled != 0) ? 1 : 0;
            pod.culling_min_safe_dist_m = c.value("min_safe_dist_m", pod.culling_min_safe_dist_m);
            pod.culling_max_dist_m = c.value("max_dist_m", pod.culling_max_dist_m);
            pod.culling_hysteresis_frames = c.value("hysteresis_frames", pod.culling_hysteresis_frames);
            pod.culling_ray_step_m = c.value("ray_step_m", pod.culling_ray_step_m);
        }

        if (j.contains("dynsim")) {
            const auto& d = j["dynsim"];
            pod.dynsim_enabled = d.value("enabled", pod.dynsim_enabled != 0) ? 1 : 0;
            pod.dynsim_infantry_dist_m = d.value("infantry_dist_m", pod.dynsim_infantry_dist_m);
            pod.dynsim_vehicle_dist_m = d.value("vehicle_dist_m", pod.dynsim_vehicle_dist_m);
            pod.dynsim_combat_grace_sec = d.value("combat_grace_sec", pod.dynsim_combat_grace_sec);
        }

        if (j.contains("auto_vd")) {
            const auto& v = j["auto_vd"];
            pod.auto_vd_enabled = v.value("enabled", pod.auto_vd_enabled != 0) ? 1 : 0;
            pod.target_fps = v.value("target_fps", pod.target_fps);
            pod.min_view_distance = v.value("min_view_distance", pod.min_view_distance);
            pod.max_view_distance = v.value("max_view_distance", pod.max_view_distance);
            pod.object_distance_ratio = v.value("object_distance_ratio", pod.object_distance_ratio);
        }

        if (j.contains("hc")) {
            const auto& h = j["hc"];
            pod.hc_enabled = h.value("enabled", pod.hc_enabled != 0) ? 1 : 0;
            pod.hc_count = std::clamp(h.value("count", pod.hc_count), 0u, kMaxHeadlessClients);
            pod.hc_rebalance_interval_sec = h.value("rebalance_interval_sec", pod.hc_rebalance_interval_sec);
            pod.hc_max_load_imbalance = h.value("max_load_imbalance", pod.hc_max_load_imbalance);
            pod.hc_min_fps_threshold = h.value("min_fps_threshold", pod.hc_min_fps_threshold);
            pod.server_port = h.value("server_port", pod.server_port);
        }

        if (j.contains("rv4_engine")) {
            const auto& r = j["rv4_engine"];
            pod.ccx1_isolate_secondary = r.value("ccx1_isolate_secondary", pod.ccx1_isolate_secondary != 0) ? 1 : 0;
            pod.engine_culling_enabled = r.value("engine_culling_enabled", pod.engine_culling_enabled != 0) ? 1 : 0;
            pod.engine_sim_lod_enabled = r.value("engine_sim_lod_enabled", pod.engine_sim_lod_enabled != 0) ? 1 : 0;
            pod.engine_shadow_cull_enabled = r.value("engine_shadow_cull_enabled", pod.engine_shadow_cull_enabled != 0) ? 1 : 0;
            pod.engine_near_full_sim_dist_m = std::clamp(r.value("near_full_sim_dist_m", pod.engine_near_full_sim_dist_m), 50.0f, 1000.0f);
            pod.engine_shadow_max_dist_m = std::clamp(r.value("shadow_max_dist_m", pod.engine_shadow_max_dist_m), 60.0f, 800.0f);
            pod.sqf_sched_limiter_enabled = r.value("sqf_sched_limiter_enabled", pod.sqf_sched_limiter_enabled != 0) ? 1 : 0;
            pod.sqf_sched_budget_ms = std::clamp(r.value("sqf_sched_budget_ms", pod.sqf_sched_budget_ms), 0.5f, 6.0f);
            pod.virtual_hc_enabled = r.value("virtual_hc_enabled", pod.virtual_hc_enabled != 0) ? 1 : 0;
            pod.virtual_hc_near_dist_m = std::clamp(r.value("virtual_hc_near_dist_m", pod.virtual_hc_near_dist_m), 80.0f, 1000.0f);
            pod.async_rpt_enabled = r.value("async_rpt_enabled", pod.async_rpt_enabled != 0) ? 1 : 0;
            pod.eachframe_limiter_enabled = r.value("eachframe_limiter_enabled", pod.eachframe_limiter_enabled != 0) ? 1 : 0;
            pod.eachframe_auto_throttle = r.value("eachframe_auto_throttle", pod.eachframe_auto_throttle != 0) ? 1 : 0;
            pod.eachframe_max_divisor = static_cast<uint8_t>(std::clamp(
                r.value("eachframe_max_divisor", static_cast<int>(pod.eachframe_max_divisor)), 2, 4));
            pod.eachframe_heavy_threshold_ms = std::clamp(
                r.value("eachframe_heavy_threshold_ms", pod.eachframe_heavy_threshold_ms), 0.2f, 5.0f);
            pod.usens_bridge_enabled = r.value("usens_bridge_enabled", pod.usens_bridge_enabled != 0) ? 1 : 0;
            pod.usens_budget_ms = std::clamp(r.value("usens_budget_ms", pod.usens_budget_ms), 0.5f, 7.0f);
            pod.ai_plan_budget_ms = std::clamp(r.value("ai_plan_budget_ms", pod.ai_plan_budget_ms), 0.5f, 6.0f);
            pod.thread_affinity_tuning = r.value("thread_affinity_tuning", pod.thread_affinity_tuning != 0) ? 1 : 0;
            pod.jobmgr_unlock_enabled = r.value("jobmgr_unlock_enabled", pod.jobmgr_unlock_enabled != 0) ? 1 : 0;
            pod.work_stealing_chunks_enabled = r.value("work_stealing_chunks_enabled", pod.work_stealing_chunks_enabled != 0) ? 1 : 0;
        }

        if (j.contains("paths")) {
            const auto& p = j["paths"];
            arma3_path = p.value("arma3_path", arma3_path);
            extra_mods = p.value("extra_mods", extra_mods);
            mission_pbo = p.value("mission_pbo", mission_pbo);
        }

        // v0.9.4 schema migration: enforce real wall-clock uSens hard-cap & free 12T scheduling
        const int schema_ver = j.value("schema_version", 0);
        if (schema_ver < 94) {
            pod.usens_bridge_enabled = 1;
            pod.usens_budget_ms = std::clamp(pod.usens_budget_ms, 1.5f, 2.2f);
            pod.ai_plan_budget_ms = std::clamp(pod.ai_plan_budget_ms, 0.9f, 1.2f);
            pod.engine_sim_lod_enabled = 1;
            pod.sqf_sched_limiter_enabled = 1;
            pod.jobmgr_unlock_enabled = 1;
            pod.work_stealing_chunks_enabled = 1;
            pod.eachframe_limiter_enabled = 0;
            pod.thread_affinity_tuning = 0;
            pod.pin_client_to_ccx0 = 0;
            pod.ccx1_isolate_secondary = 0;
        }

        return true;
    } catch (...) {
        return false;
    }
}

} // namespace a3perf
