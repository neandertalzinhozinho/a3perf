#include "sqf_offload.hpp"

#include "a3perf/logger.hpp"
#include "a3perf/spatial_offload.hpp"

#include <intercept.hpp>

#include <algorithm>
#include <vector>

namespace a3perf {

namespace {

SqfOffloadContext g_ctx{};
intercept::types::registered_sqf_function g_cmd_status;
intercept::types::registered_sqf_function g_cmd_set_preset;
intercept::types::registered_sqf_function g_cmd_filter_radius;
intercept::types::registered_sqf_function g_cmd_nearest_k;
bool g_registered = false;

using intercept::types::game_state;
using intercept::types::game_value;
using intercept::types::game_value_parameter;
using intercept::types::game_data_type;
using intercept::types::auto_array;

game_value cmd_a3perf_status(game_state&) {
    FrameTelemetry ft{};
    float cpu = 0.0f;
    if (g_ctx.get_telemetry) ft = g_ctx.get_telemetry();
    if (g_ctx.get_cpu_total_pct) cpu = g_ctx.get_cpu_total_pct();

    auto_array<game_value> out;
    out.push_back(ft.fps);
    out.push_back(ft.avg_frame_time_ms);
    out.push_back(ft.p95_frame_time_ms);
    out.push_back(cpu);
    out.push_back(static_cast<float>(ft.units_tracked));
    out.push_back(static_cast<float>(ft.units_culled));
    out.push_back(ft.current_view_distance);
    out.push_back(role_to_string(ft.role));
    return game_value(std::move(out));
}

game_value cmd_a3perf_set_preset(game_state&, game_value_parameter right) {
    const int idx = static_cast<int>(static_cast<float>(right));
    if (idx < 0 || idx > 4) return false;
    if (g_ctx.apply_preset) {
        g_ctx.apply_preset(static_cast<PresetId>(idx));
        return true;
    }
    return false;
}

game_value cmd_a3perf_filter_radius(game_state&, game_value_parameter left, game_value_parameter right) {
    // Left: [originPos3D, radiusMeters], Right: [obj1, obj2, ...]
    if (left.size() < 2 || right.size() == 0 || !g_ctx.workers) {
        return auto_array<game_value>{};
    }

    const auto& pos_gv = left[0];
    if (pos_gv.size() < 2) return auto_array<game_value>{};
    const Vec3 origin{
        static_cast<float>(pos_gv[0]),
        static_cast<float>(pos_gv[1]),
        pos_gv.size() >= 3 ? static_cast<float>(pos_gv[2]) : 0.0f
    };
    const float radius = static_cast<float>(left[1]);

    std::vector<IndexedPoint> pts;
    pts.reserve(right.size());
    for (uint32_t i = 0; i < right.size(); ++i) {
        const intercept::types::object obj(right[i]);
        if (obj.is_null()) continue;
        const auto p = intercept::sqf::get_pos_asl(obj);
        pts.push_back({i, {p.x, p.y, p.z}});
    }

    const auto kept = SpatialOffload::filter_within_radius_parallel(*g_ctx.workers, origin, pts, radius);
    auto_array<game_value> out;
    out.reserve(kept.size());
    for (uint32_t idx : kept) {
        out.push_back(right[idx]);
    }
    return game_value(std::move(out));
}

game_value cmd_a3perf_nearest_k(game_state&, game_value_parameter left, game_value_parameter right) {
    // Left: [originPos3D, kCount], Right: [obj1, obj2, ...]
    if (left.size() < 2 || right.size() == 0 || !g_ctx.workers) {
        return auto_array<game_value>{};
    }

    const auto& pos_gv = left[0];
    if (pos_gv.size() < 2) return auto_array<game_value>{};
    const Vec3 origin{
        static_cast<float>(pos_gv[0]),
        static_cast<float>(pos_gv[1]),
        pos_gv.size() >= 3 ? static_cast<float>(pos_gv[2]) : 0.0f
    };
    const int k_raw = static_cast<int>(static_cast<float>(left[1]));
    if (k_raw <= 0) return auto_array<game_value>{};

    std::vector<IndexedPoint> pts;
    pts.reserve(right.size());
    for (uint32_t i = 0; i < right.size(); ++i) {
        const intercept::types::object obj(right[i]);
        if (obj.is_null()) continue;
        const auto p = intercept::sqf::get_pos_asl(obj);
        pts.push_back({i, {p.x, p.y, p.z}});
    }

    const auto top = SpatialOffload::nearest_k_parallel(*g_ctx.workers, origin, pts, static_cast<size_t>(k_raw));
    auto_array<game_value> out;
    out.reserve(top.size());
    for (const auto& r : top) {
        out.push_back(right[r.index]);
    }
    return game_value(std::move(out));
}

} // namespace

SqfOffloadBridge& SqfOffloadBridge::instance() {
    static SqfOffloadBridge inst;
    return inst;
}

void SqfOffloadBridge::register_commands(SqfOffloadContext ctx) {
    g_ctx = std::move(ctx);
    if (g_registered) return;

    try {
        g_cmd_status = intercept::client::host::register_sqf_command(
            "a3perfStatus",
            "Returns live A3Perf telemetry array [fps, avgMs, p95Ms, cpuPct, tracked, culled, vd, role].",
            cmd_a3perf_status,
            game_data_type::ARRAY);

        g_cmd_set_preset = intercept::client::host::register_sqf_command(
            "a3perfSetPreset",
            "Applies an A3Perf preset (0=MaxFPS, 1=Balanced, 2=Fidelity, 3=MultiCoreHC).",
            cmd_a3perf_set_preset,
            game_data_type::BOOL,
            game_data_type::SCALAR);

        g_cmd_filter_radius = intercept::client::host::register_sqf_command(
            "a3perfFilterRadius",
            "Parallel C++ worker filter: [originPos, radius] a3perfFilterRadius objectsArray.",
            cmd_a3perf_filter_radius,
            game_data_type::ARRAY,
            game_data_type::ARRAY,
            game_data_type::ARRAY);

        g_cmd_nearest_k = intercept::client::host::register_sqf_command(
            "a3perfNearestK",
            "Parallel C++ worker top-K nearest: [originPos, k] a3perfNearestK objectsArray.",
            cmd_a3perf_nearest_k,
            game_data_type::ARRAY,
            game_data_type::ARRAY,
            game_data_type::ARRAY);

        g_registered = true;
        Logger::instance().info("SQF", "Registered 4 native SQF commands (a3perfStatus, a3perfSetPreset, a3perfFilterRadius, a3perfNearestK)");
    } catch (...) {
        Logger::instance().warn("SQF", "Failed to register one or more native SQF commands");
    }
}

void SqfOffloadBridge::unregister_commands() {
    g_cmd_status.clear();
    g_cmd_set_preset.clear();
    g_cmd_filter_radius.clear();
    g_cmd_nearest_k.clear();
    g_registered = false;
}

} // namespace a3perf
