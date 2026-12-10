#include "overlay_ui.hpp"
#include "rv4_engine_hooks.hpp"

#include "a3perf/logger.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdio>

namespace a3perf {

OverlayUI& OverlayUI::instance() {
    static OverlayUI inst;
    return inst;
}

void OverlayUI::configure(IpcChannel* ipc, const std::filesystem::path& config_path, MainThreadProfiler* profiler) {
    std::lock_guard<std::mutex> lk(mutex_);
    ipc_ = ipc;
    config_path_ = config_path;
    profiler_ = profiler;
}

void OverlayUI::set_config(const A3PerfConfig& cfg) {
    std::lock_guard<std::mutex> lk(mutex_);
    config_ = cfg;
}

A3PerfConfig OverlayUI::get_config() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return config_;
}

void OverlayUI::update_telemetry(const FrameTelemetry& ft, const CpuSnapshot& cpu) {
    std::lock_guard<std::mutex> lk(mutex_);
    telemetry_ = ft;
    cpu_ = cpu;
}

void OverlayUI::sync_config_locked() {
    Rv4EngineHooks::instance().set_config(config_.pod);
    if (ipc_ && ipc_->is_open()) {
        ipc_->publish_config(config_.pod);
    }
    if (!config_path_.empty()) {
        config_.save_to_file(config_path_);
    }
}

void OverlayUI::apply_preset_and_sync(PresetId preset) {
    std::lock_guard<std::mutex> lk(mutex_);
    config_.apply_preset(preset);
    sync_config_locked();
}

void OverlayUI::apply_tactical_style() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 6.0f;
    style.FrameRounding = 4.0f;
    style.GrabRounding = 4.0f;
    style.TabRounding = 4.0f;
    style.WindowBorderSize = 1.0f;
    style.FramePadding = ImVec2(8.0f, 4.0f);
    style.ItemSpacing = ImVec2(8.0f, 6.0f);

    ImVec4* c = style.Colors;
    c[ImGuiCol_WindowBg]        = ImVec4(0.08f, 0.09f, 0.11f, 0.94f);
    c[ImGuiCol_ChildBg]         = ImVec4(0.11f, 0.12f, 0.15f, 0.90f);
    c[ImGuiCol_Border]          = ImVec4(0.24f, 0.28f, 0.34f, 0.70f);
    c[ImGuiCol_TitleBg]         = ImVec4(0.10f, 0.12f, 0.15f, 1.00f);
    c[ImGuiCol_TitleBgActive]   = ImVec4(0.14f, 0.18f, 0.22f, 1.00f);
    c[ImGuiCol_FrameBg]         = ImVec4(0.15f, 0.17f, 0.21f, 1.00f);
    c[ImGuiCol_FrameBgHovered]  = ImVec4(0.22f, 0.26f, 0.32f, 1.00f);
    c[ImGuiCol_FrameBgActive]   = ImVec4(0.27f, 0.32f, 0.40f, 1.00f);
    c[ImGuiCol_Button]          = ImVec4(0.18f, 0.23f, 0.30f, 1.00f);
    c[ImGuiCol_ButtonHovered]   = ImVec4(0.85f, 0.56f, 0.14f, 0.90f);
    c[ImGuiCol_ButtonActive]    = ImVec4(0.95f, 0.64f, 0.18f, 1.00f);
    c[ImGuiCol_Header]          = ImVec4(0.20f, 0.25f, 0.32f, 1.00f);
    c[ImGuiCol_HeaderHovered]   = ImVec4(0.85f, 0.56f, 0.14f, 0.80f);
    c[ImGuiCol_CheckMark]       = ImVec4(0.95f, 0.67f, 0.20f, 1.00f);
    c[ImGuiCol_SliderGrab]      = ImVec4(0.90f, 0.60f, 0.16f, 1.00f);
    c[ImGuiCol_SliderGrabActive]= ImVec4(1.00f, 0.72f, 0.25f, 1.00f);
    c[ImGuiCol_PlotHistogram]   = ImVec4(0.90f, 0.60f, 0.16f, 1.00f);
    c[ImGuiCol_Tab]             = ImVec4(0.13f, 0.16f, 0.20f, 1.00f);
    c[ImGuiCol_TabHovered]      = ImVec4(0.85f, 0.56f, 0.14f, 0.85f);
    c[ImGuiCol_TabSelected]     = ImVec4(0.75f, 0.48f, 0.12f, 1.00f);
}

void OverlayUI::render_imgui() {
    if (!is_visible()) return;

    A3PerfConfig cfg_local;
    FrameTelemetry ft_local;
    CpuSnapshot cpu_local;
    IpcChannel* ipc_ptr = nullptr;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        cfg_local = config_;
        ft_local = telemetry_;
        cpu_local = cpu_;
        ipc_ptr = ipc_;
    }

    ImGui::SetNextWindowSize(ImVec2(660.0f, 590.0f), ImGuiCond_FirstUseEver);
    bool open = true;
    if (!ImGui::Begin("A3Perf v0.9.0 - RV4 Engine Bridge (uSens & AI Budget) [F9]", &open, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        if (!open) set_visible(false);
        return;
    }
    if (!open) {
        set_visible(false);
    }

    // Read fresh per-frame RV4 counters directly for zero-lag UI feedback
    const auto rv4_live = Rv4EngineHooks::instance().snapshot_telemetry();

    bool changed = false;

    // Status Header
    ImGui::Text("FPS: %.1f  |  Frame: %.2f ms (p95: %.2f ms)  |  CPU: %.1f%%  |  CCX1 Isolado: %s",
                ft_local.fps,
                ft_local.avg_frame_time_ms,
                ft_local.p95_frame_time_ms,
                cpu_local.total_usage_pct,
                (cfg_local.pod.ccx1_isolate_secondary != 0) ? "SIM (0xFC0)" : "Misto (0xFFC)");

    ImGui::TextColored(
        ((rv4_live.hooks_active_mask & 0x8Fu) == 0x8Fu) ? ImVec4(0.32f, 0.95f, 0.48f, 1.0f) : ImVec4(0.95f, 0.72f, 0.25f, 1.0f),
        "RV4 Hooks [0x%X]  |  Celulas: %u (Culled: %u)  |  Entidades: %u (Throt: %u, %ux)  |  ObjCut: %.0fm%s",
        static_cast<unsigned>(rv4_live.hooks_active_mask),
        rv4_live.cells_rendered,
        rv4_live.cells_culled,
        rv4_live.entities_updated,
        rv4_live.entities_throttled,
        static_cast<unsigned>(rv4_live.active_sim_stride),
        rv4_live.adaptive_obj_dist_m,
        rv4_live.no_gain_rollback ? " [Rollback SQF]" : "");
    ImGui::TextColored(
        (rv4_live.sqf_ms_per_frame > 6.0f) ? ImVec4(1.0f, 0.45f, 0.30f, 1.0f) : ImVec4(0.65f, 0.85f, 1.0f, 1.0f),
        "SQF VM: %.2f ms (Sched: %.2f | Unsched: %.2f)  |  Pico: %.2f ms  |  Calls: %u  |  Clamps: %u",
        rv4_live.sqf_ms_per_frame,
        rv4_live.sqf_sched_ms_per_frame,
        rv4_live.sqf_unsched_ms_per_frame,
        rv4_live.sqf_peak_block_ms,
        rv4_live.sqf_calls_per_frame,
        rv4_live.sqf_sched_clamps_per_frame);
    ImGui::TextColored(ImVec4(0.45f, 0.95f, 0.65f, 1.0f),
        "Virtual HC (cSim): Paralelo=%u  |  MainThread Deferred=%u (Throttled=%u)  |  Async RPT=%u/f",
        rv4_live.vhc_parallel_sim,
        rv4_live.vhc_deferred_kept,
        rv4_live.vhc_deferred_throttled,
        rv4_live.rpt_async_writes);
    if (rv4_live.frame_budget.probe_mask != 0) {
        const auto& fb = rv4_live.frame_budget;
        const float accounted = fb.scripts_ms + fb.job_wait_ms + fb.scene_draw_ms;
        const float other = (ft_local.avg_frame_time_ms > accounted) ? (ft_local.avg_frame_time_ms - accounted) : 0.0f;
        ImGui::TextColored(ImVec4(0.40f, 0.92f, 1.0f, 1.0f),
            "RV4 Frame Budget: Scripts=%.2fms | JobWait=%.2fms (uSens=%.2fms run=%u skip=%u planClmp=%u) | SceneDraw=%.2fms | Other=%.2fms",
            fb.scripts_ms, fb.job_wait_ms,
            rv4_live.usens_wall_ms, rv4_live.usens_units_run, rv4_live.usens_units_skipped, rv4_live.ai_plan_clamps,
            fb.scene_draw_ms, other);
    }
    if (rv4_live.sqf_offender_count > 0) {
        ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.30f, 1.0f), "Top SQF Offenders (ms/s na Thread 0):");
        for (uint32_t i = 0; i < rv4_live.sqf_offender_count && i < kMaxSqfOffenders; ++i) {
            const auto& o = rv4_live.sqf_offenders[i];
            ImGui::TextColored(
                (!o.is_scheduled && o.total_ms_per_sec > 80.0f) ? ImVec4(1.0f, 0.40f, 0.30f, 1.0f) : ImVec4(0.85f, 0.90f, 0.95f, 1.0f),
                "  #%u [%-5s] %6.1f ms/s (pk %4.1fms, %3u/s)  %s",
                i + 1, o.is_scheduled ? "SCHED" : "UNSCH",
                o.total_ms_per_sec, o.peak_ms, o.calls_per_sec, o.label);
        }
    }
    ImGui::Separator();

    // Presets + 1-Click A/B Benchmark Bar
    ImGui::Text("Presets:");
    ImGui::SameLine();
    const struct { const char* label; PresetId id; } preset_btns[] = {
        {"Max FPS", PresetId::MaxFps},
        {"Balanceado", PresetId::Balanced},
        {"Fidelidade", PresetId::Fidelity},
        {"Multi-Core HC", PresetId::MultiCoreHC},
    };
    for (int i = 0; i < 4; ++i) {
        if (i > 0) ImGui::SameLine();
        const bool active = (cfg_local.pod.preset == static_cast<uint8_t>(preset_btns[i].id));
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.56f, 0.14f, 1.0f));
        if (ImGui::Button(preset_btns[i].label)) {
            cfg_local.apply_preset(preset_btns[i].id);
            changed = true;
        }
        if (active) ImGui::PopStyleColor();
    }

    ImGui::SameLine();
    const bool bench_running = (rv4_live.bench_phase == BenchmarkPhase::BaselineOff ||
                                rv4_live.bench_phase == BenchmarkPhase::ActiveOn);
    ImGui::BeginDisabled(bench_running);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.50f, 0.30f, 1.0f));
    if (ImGui::Button("Benchmark A/B (30s)")) {
        cfg_local.pod.benchmark_request_id += 1u;
        if (cfg_local.pod.benchmark_request_id == 0u) cfg_local.pod.benchmark_request_id = 1u;
        changed = true;
    }
    ImGui::PopStyleColor();
    ImGui::EndDisabled();

    if (bench_running) {
        ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.25f, 1.0f),
            ">> Benchmark A/B em andamento: %s (%.1fs restantes) - pode fechar o F9 durante o teste!",
            (rv4_live.bench_phase == BenchmarkPhase::BaselineOff) ? "Fase 1/2 STOCK OFF" : "Fase 2/2 A3PERF ON",
            rv4_live.bench_phase_remaining_s);
    } else if (rv4_live.bench_phase == BenchmarkPhase::Completed && rv4_live.bench_off_avg_fps > 0.1f) {
        const float d_fps = rv4_live.bench_on_avg_fps - rv4_live.bench_off_avg_fps;
        const float d_pct = (d_fps / rv4_live.bench_off_avg_fps) * 100.0f;
        ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.50f, 1.0f),
            "Ultimo Benchmark A/B: OFF=%.1f FPS (p95 %.1fms) -> ON=%.1f FPS (p95 %.1fms)  |  Ganho: %+.1f FPS (%+.1f%%)",
            rv4_live.bench_off_avg_fps, rv4_live.bench_off_p95_ms,
            rv4_live.bench_on_avg_fps, rv4_live.bench_on_p95_ms,
            d_fps, d_pct);
    }
    ImGui::Separator();

    if (ImGui::BeginTabBar("A3PerfTabs")) {
        if (ImGui::BeginTabItem("EachFrame Limiter (v0.8)")) {
            bool ef_on = cfg_local.pod.eachframe_limiter_enabled != 0;
            if (ImGui::Checkbox("Ativar EachFrame Rate-Limiter (+0x13771C0 / +0x04CB760)", &ef_on)) {
                cfg_local.pod.eachframe_limiter_enabled = ef_on ? 1 : 0;
                changed = true;
            }
            bool ef_auto = cfg_local.pod.eachframe_auto_throttle != 0;
            if (ImGui::Checkbox("Auto-Throttle Handlers Pesados quando FPS < Alvo (protege camera/UI/tiro)", &ef_auto)) {
                cfg_local.pod.eachframe_auto_throttle = ef_auto ? 1 : 0;
                changed = true;
            }
            if (ImGui::SliderFloat("Limite Pesado (ms/frame)", &cfg_local.pod.eachframe_heavy_threshold_ms, 0.2f, 4.0f, "%.2f ms")) {
                changed = true;
            }
            int max_div = static_cast<int>(cfg_local.pod.eachframe_max_divisor);
            if (ImGui::SliderInt("Divisor Max Auto", &max_div, 2, 4, "1/%d")) {
                cfg_local.pod.eachframe_max_divisor = static_cast<uint8_t>(max_div);
                changed = true;
            }
            ImGui::SeparatorText("Handlers EachFrame Ativos (Controle 1-Clique por ID)");
            if (rv4_live.eachframe_top_count == 0) {
                ImGui::TextDisabled("Aguardando execucao de MissionEventHandlers EachFrame na missao...");
            } else {
                auto set_override = [&](int32_t hid, uint8_t div) {
                    int existing = -1;
                    int empty = -1;
                    for (uint32_t k = 0; k < kMaxEachFrameHandlers; ++k) {
                        if (cfg_local.pod.eachframe_overrides[k].handler_id == hid) { existing = static_cast<int>(k); break; }
                        if (cfg_local.pod.eachframe_overrides[k].handler_id < 0 && empty < 0) empty = static_cast<int>(k);
                    }
                    if (div == 0) {
                        if (existing >= 0) {
                            cfg_local.pod.eachframe_overrides[existing].handler_id = -1;
                            cfg_local.pod.eachframe_overrides[existing].divisor = 0;
                        }
                    } else {
                        int dst = (existing >= 0) ? existing : (empty >= 0 ? empty : 0);
                        cfg_local.pod.eachframe_overrides[dst].handler_id = hid;
                        cfg_local.pod.eachframe_overrides[dst].divisor = div;
                    }
                    changed = true;
                };
                for (uint32_t i = 0; i < rv4_live.eachframe_top_count && i < kMaxEachFrameHandlers; ++i) {
                    const auto& e = rv4_live.eachframe_top[i];
                    ImGui::PushID(static_cast<int>(i));
                    const ImVec4 col = (e.avg_ms_per_frame >= cfg_local.pod.eachframe_heavy_threshold_ms)
                        ? ImVec4(1.0f, 0.45f, 0.30f, 1.0f)
                        : ImVec4(0.85f, 0.90f, 0.95f, 1.0f);
                    ImGui::TextColored(col, "#%d | %.2fms (pk %.1f) | 1/%u | sk=%u/s%s | %s",
                                       e.handler_id, e.avg_ms_per_frame, e.peak_ms,
                                       static_cast<unsigned>(e.effective_divisor),
                                       e.skipped_per_sec,
                                       e.whitelisted ? " [WL]" : "",
                                       e.source);
                    const char* lbls[5] = {"Auto", "1/1", "1/2", "1/3", "1/4"};
                    for (uint8_t d = 0; d <= 4; ++d) {
                        if (d > 0) ImGui::SameLine();
                        const bool sel = (e.user_override == d);
                        if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.56f, 0.14f, 1.0f));
                        if (ImGui::SmallButton(lbls[d])) set_override(e.handler_id, d);
                        if (sel) ImGui::PopStyleColor();
                    }
                    ImGui::PopID();
                }
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("RV4 Bridge (v0.9)")) {
            bool master = cfg_local.pod.enabled != 0;
            if (ImGui::Checkbox("Ativar Motor A3Perf (Master)", &master)) {
                cfg_local.pod.enabled = master ? 1 : 0;
                changed = true;
            }
            ImGui::SameLine();
            if (ImGui::SliderFloat("FPS Alvo", &cfg_local.pod.target_fps, 30.0f, 120.0f, "%.0f FPS")) {
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }

            ImGui::SeparatorText("Bridge Nativa uSens & AI Subgroup Plan (+0x139CCC0 / +0x13B2240)");
            bool usens_on = cfg_local.pod.usens_bridge_enabled != 0;
            if (ImGui::Checkbox("Ativar Bridge Adaptativa uSens + AI Plan (substitui cap fixo 7.0ms)", &usens_on)) {
                cfg_local.pod.usens_bridge_enabled = usens_on ? 1 : 0;
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Budget uSens sob carga (ms/f)", &cfg_local.pod.usens_budget_ms, 0.5f, 7.0f, "%.2f ms")) {
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Budget AI Plan GWorld+0x2C88 (ms/f)", &cfg_local.pod.ai_plan_budget_ms, 0.5f, 6.0f, "%.2f ms")) {
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }

            ImGui::SeparatorText("CPU Scheduler & Afinidade");
            bool aff_on = cfg_local.pod.thread_affinity_tuning != 0;
            if (ImGui::Checkbox("Forcar Afinidade CCX0/0xFFC (OFF = Windows 12T nativo + High Priority)", &aff_on)) {
                cfg_local.pod.thread_affinity_tuning = aff_on ? 1 : 0;
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            bool ccx1_iso = cfg_local.pod.ccx1_isolate_secondary != 0;
            if (ImGui::Checkbox("Modo Estrito CCX1 (0xFC0 - apenas para Multi-Core HC)", &ccx1_iso)) {
                cfg_local.pod.ccx1_isolate_secondary = ccx1_iso ? 1 : 0;
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }

            ImGui::SeparatorText("Scheduler SQF Nativo RV4 (+0x373E20)");
            bool sqf_lim = cfg_local.pod.sqf_sched_limiter_enabled != 0;
            if (ImGui::Checkbox("Limitar Budget de Scripts spawn (reduz stutters/p95)", &sqf_lim)) {
                cfg_local.pod.sqf_sched_limiter_enabled = sqf_lim ? 1 : 0;
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Budget Maximo SQF Scheduled (ms)", &cfg_local.pod.sqf_sched_budget_ms, 0.5f, 6.0f, "%.1f ms")) {
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }

            ImGui::SeparatorText("Virtual HC Embutido (+0x1388740) & Async RPT I/O (100% Universal)");
            bool vhc_on = cfg_local.pod.virtual_hc_enabled != 0;
            if (ImGui::Checkbox("Virtual HC Embutido (Triagem Paralela nos Workers cSim)", &vhc_on)) {
                cfg_local.pod.virtual_hc_enabled = vhc_on ? 1 : 0;
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Raio Full-Rate Virtual HC (m)", &cfg_local.pod.virtual_hc_near_dist_m, 80.0f, 1000.0f, "%.0f m")) {
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            bool rpt_on = cfg_local.pod.async_rpt_enabled != 0;
            if (ImGui::Checkbox("Offload Assincrono do .rpt para CCX1 (Zero Stall de Disco na T0)", &rpt_on)) {
                cfg_local.pod.async_rpt_enabled = rpt_on ? 1 : 0;
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }

            ImGui::SeparatorText("Culling Visual Nativo RV4 (100% Simulado, 0 Draw Calls Distantes)");
            bool eng_cull = cfg_local.pod.engine_culling_enabled != 0;
            if (ImGui::Checkbox("Ativar Culling Visual de Celulas (Scene::PrepareRender)", &eng_cull)) {
                cfg_local.pod.engine_culling_enabled = eng_cull ? 1 : 0;
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            bool shd_cull = cfg_local.pod.engine_shadow_cull_enabled != 0;
            if (ImGui::Checkbox("Ativar Culling de Sombras Distantes (Shadow Cascades)", &shd_cull)) {
                cfg_local.pod.engine_shadow_cull_enabled = shd_cull ? 1 : 0;
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Raio Seguro Minimo (m)", &cfg_local.pod.culling_min_safe_dist_m, 80.0f, 500.0f, "%.0f m")) {
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Distancia Maxima de Objetos (m)", &cfg_local.pod.culling_max_dist_m, 450.0f, 3000.0f, "%.0f m")) {
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Distancia Maxima de Sombras (m)", &cfg_local.pod.engine_shadow_max_dist_m, 80.0f, 450.0f, "%.0f m")) {
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }

            ImGui::SeparatorText("LOD Adaptativo de Entidades & Escudo Anti-Bombardeio");
            bool sim_lod = cfg_local.pod.engine_sim_lod_enabled != 0;
            if (ImGui::Checkbox("Ativar Time-Slicing de Entidades Distantes / Explosoes", &sim_lod)) {
                cfg_local.pod.engine_sim_lod_enabled = sim_lod ? 1 : 0;
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Raio Full-Rate 1/1 Combate Proximo (m)", &cfg_local.pod.engine_near_full_sim_dist_m, 80.0f, 600.0f, "%.0f m")) {
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("CPU (12 Threads)")) {
            const uint32_t n = std::min(cpu_local.logical_count, kMaxLogicalCpus);
            ImGui::Text("Total CPU: %.1f%% (%u threads logicos)", cpu_local.total_usage_pct, n);
            ImGui::Separator();

            for (uint32_t i = 0; i < n; ++i) {
                if (i == 0) ImGui::TextColored(ImVec4(0.4f, 0.85f, 1.0f, 1.0f), "CCX0 (Cliente / Main Thread):");
                if (i == 6) {
                    ImGui::Spacing();
                    ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f), "CCX1 (Workers / Servidor / HCs):");
                }
                char overlay[32];
                std::snprintf(overlay, sizeof(overlay), "T%02u: %5.1f%%", i, cpu_local.core_usage_pct[i]);
                ImGui::ProgressBar(cpu_local.core_usage_pct[i] / 100.0f, ImVec2(-1.0f, 16.0f), overlay);
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Cluster HC")) {
            SharedServerSlot srv{};
            SharedHcSlot hcs[kMaxHeadlessClients]{};
            if (ipc_ptr && ipc_ptr->is_open()) {
                ipc_ptr->read_cluster(srv, hcs);
            }
            ImGui::Text("Servidor Local: %s (PID=%u, FPS=%.1f, Grupos=%u, Transferidos=%u, Rebalances=%u)",
                        srv.active ? "ATIVO" : "Inativo",
                        srv.pid, srv.fps, srv.total_ai_groups, srv.transferred_groups, srv.rebalances_count);
            ImGui::Separator();
            for (uint32_t i = 0; i < kMaxHeadlessClients; ++i) {
                ImGui::Text("HC #%u: %s | PID=%u | Owner=%d | FPS=%.1f | Grupos=%u | Unidades=%u",
                            i + 1,
                            hcs[i].active ? "CONECTADO" : "Offline",
                            hcs[i].pid, hcs[i].owner_id, hcs[i].fps, hcs[i].local_groups, hcs[i].local_units);
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Profiler (Main Thread)")) {
            MainThreadProfiler* prof = nullptr;
            {
                std::lock_guard<std::mutex> lk(mutex_);
                prof = profiler_;
            }
            if (prof) {
                const bool running = prof->is_running();
                const auto snap = prof->snapshot(8, 12);
                ImGui::Text("Main Thread TID: %u  |  Status: %s  |  Amostras: %llu",
                            snap.target_tid,
                            running ? "GRAVANDO (40 Hz)" : "DESLIGADO (0% overhead)",
                            static_cast<unsigned long long>(snap.total_samples));
                if (ImGui::SmallButton(running ? "Parar Profiler" : "Iniciar Profiler (Diagnostico)")) {
                    if (running) prof->stop();
                    else prof->start(25);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Resetar")) {
                    prof->reset_samples();
                }
                ImGui::SeparatorText("Distribuicao por Modulo");
                for (const auto& m : snap.top_modules) {
                    char lbl[96];
                    std::snprintf(lbl, sizeof(lbl), "%-28s %5.1f%% (%llu)",
                                  m.module_name.c_str(), m.pct, static_cast<unsigned long long>(m.samples));
                    ImGui::ProgressBar(m.pct / 100.0f, ImVec2(-1.0f, 16.0f), lbl);
                }
                ImGui::SeparatorText("Top Hotspots (RVA 64B)");
                for (const auto& r : snap.top_rvas) {
                    ImGui::Text("%5.1f%%  %s+0x%llX",
                                r.pct, r.module_name.c_str(), static_cast<unsigned long long>(r.rva_bucket));
                }
            } else {
                ImGui::TextDisabled("Profiler inativo.");
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Logs")) {
            const auto lines = Logger::instance().recent_lines(60);
            ImGui::BeginChild("LogScroll", ImVec2(0, 0), true);
            for (const auto& l : lines) {
                ImGui::TextUnformatted(l.c_str());
            }
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
                ImGui::SetScrollHereY(1.0f);
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::End();

    if (changed) {
        std::lock_guard<std::mutex> lk(mutex_);
        config_ = cfg_local;
        sync_config_locked();
    }
}

} // namespace a3perf
