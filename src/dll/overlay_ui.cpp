#include "overlay_ui.hpp"
#include "rv4_engine_hooks.hpp"

#include "a3perf/logger.hpp"
#include "a3perf/version.hpp"

#include <cstdio>

#include <imgui.h>

#include <algorithm>
#include <cstdio>

namespace a3perf {

namespace {
constexpr ImVec4 kGreenBright = ImVec4(0.10f, 0.90f, 0.44f, 1.00f);
constexpr ImVec4 kGreenMid    = ImVec4(0.08f, 0.64f, 0.31f, 1.00f);
constexpr ImVec4 kGreenSoft   = ImVec4(0.35f, 0.88f, 0.56f, 1.00f);
constexpr ImVec4 kAmber       = ImVec4(0.95f, 0.74f, 0.18f, 1.00f);
constexpr ImVec4 kRed         = ImVec4(0.95f, 0.28f, 0.26f, 1.00f);
constexpr ImVec4 kMuted       = ImVec4(0.54f, 0.64f, 0.58f, 1.00f);

ImVec4 usage_color(float pct) noexcept {
    if (pct >= 90.0f) return kRed;
    if (pct >= 75.0f) return kAmber;
    return kGreenBright;
}
} // namespace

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
    style.WindowRounding = 8.0f;
    style.ChildRounding = 6.0f;
    style.FrameRounding = 5.0f;
    style.GrabRounding = 5.0f;
    style.TabRounding = 5.0f;
    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 1.0f;
    style.WindowPadding = ImVec2(12.0f, 10.0f);
    style.FramePadding = ImVec2(8.0f, 4.0f);
    style.ItemSpacing = ImVec2(8.0f, 6.0f);

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text]                = ImVec4(0.92f, 0.96f, 0.93f, 1.00f);
    c[ImGuiCol_TextDisabled]        = kMuted;
    c[ImGuiCol_WindowBg]            = ImVec4(0.04f, 0.05f, 0.05f, 0.96f);
    c[ImGuiCol_ChildBg]             = ImVec4(0.07f, 0.09f, 0.09f, 0.95f);
    c[ImGuiCol_PopupBg]             = ImVec4(0.05f, 0.07f, 0.07f, 0.98f);
    c[ImGuiCol_Border]              = ImVec4(0.10f, 0.34f, 0.20f, 0.70f);
    c[ImGuiCol_Separator]           = ImVec4(0.10f, 0.30f, 0.18f, 0.65f);
    c[ImGuiCol_TitleBg]             = ImVec4(0.03f, 0.04f, 0.04f, 1.00f);
    c[ImGuiCol_TitleBgActive]       = ImVec4(0.05f, 0.12f, 0.08f, 1.00f);
    c[ImGuiCol_FrameBg]             = ImVec4(0.09f, 0.12f, 0.11f, 1.00f);
    c[ImGuiCol_FrameBgHovered]      = ImVec4(0.12f, 0.20f, 0.15f, 1.00f);
    c[ImGuiCol_FrameBgActive]       = ImVec4(0.12f, 0.28f, 0.18f, 1.00f);
    c[ImGuiCol_Button]              = ImVec4(0.09f, 0.14f, 0.11f, 1.00f);
    c[ImGuiCol_ButtonHovered]       = ImVec4(0.10f, 0.56f, 0.28f, 0.95f);
    c[ImGuiCol_ButtonActive]        = kGreenBright;
    c[ImGuiCol_Header]              = ImVec4(0.09f, 0.22f, 0.14f, 1.00f);
    c[ImGuiCol_HeaderHovered]       = ImVec4(0.10f, 0.52f, 0.26f, 0.90f);
    c[ImGuiCol_HeaderActive]        = kGreenMid;
    c[ImGuiCol_CheckMark]           = kGreenBright;
    c[ImGuiCol_SliderGrab]          = kGreenMid;
    c[ImGuiCol_SliderGrabActive]    = kGreenBright;
    c[ImGuiCol_PlotHistogram]       = kGreenMid;
    c[ImGuiCol_Tab]                 = ImVec4(0.07f, 0.10f, 0.09f, 1.00f);
    c[ImGuiCol_TabHovered]          = ImVec4(0.10f, 0.50f, 0.26f, 0.95f);
    c[ImGuiCol_TabSelected]         = kGreenMid;
    c[ImGuiCol_TabSelectedOverline] = kGreenBright;
}

void OverlayUI::render_imgui() {
    const auto rv4_live = Rv4EngineHooks::instance().snapshot_telemetry();
    const bool bench_running = (rv4_live.bench_phase == BenchmarkPhase::BaselineOff ||
                                rv4_live.bench_phase == BenchmarkPhase::ActiveOn);
    if (bench_running && !is_visible()) {
        ImGui::SetNextWindowPos(ImVec2(16.0f, 16.0f), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.88f);
        constexpr ImGuiWindowFlags hud_flags =
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
        if (ImGui::Begin("##A3PerfBenchHud", nullptr, hud_flags)) {
            const bool is_off = (rv4_live.bench_phase == BenchmarkPhase::BaselineOff);
            ImGui::TextColored(is_off ? kAmber : kGreenBright,
                "A3PERF BENCHMARK A/B  |  %s  (%.1fs)",
                is_off ? "1/2 STOCK OFF" : "2/2 A3PERF ON",
                rv4_live.bench_phase_remaining_s);
        }
        ImGui::End();
    }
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

    ImGui::SetNextWindowSize(ImVec2(700.0f, 560.0f), ImGuiCond_FirstUseEver);
    bool open = true;
    char a3perf_title[128];
    std::snprintf(a3perf_title, sizeof(a3perf_title), "A3PERF %s  //  RV4 ENGINE BRIDGE  [F9]", a3perf::kVersionDisplay);
    if (!ImGui::Begin(a3perf_title, &open, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        if (!open) set_visible(false);
        return;
    }
    if (!open) {
        set_visible(false);
    }

    bool changed = false;

    // Compact Executive Top Bar
    ImGui::BeginChild("TopKpiBar", ImVec2(0.0f, 44.0f), true, ImGuiWindowFlags_NoScrollbar);
    {
        const ImVec4 fps_col = (ft_local.fps >= cfg_local.pod.target_fps * 0.92f)
            ? kGreenBright : ((ft_local.fps >= 40.0f) ? kAmber : kRed);
        ImGui::TextColored(fps_col, "FPS %.1f", ft_local.fps);
        ImGui::SameLine(0.0f, 16.0f);
        ImGui::Text("Frame %.1f ms  (p95 %.1f ms)", ft_local.avg_frame_time_ms, ft_local.p95_frame_time_ms);
        ImGui::SameLine(0.0f, 16.0f);
        ImGui::TextColored(kGreenSoft, "CPU %.0f%%", cpu_local.total_usage_pct);
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - 105.0f);
        const bool any_hook = (rv4_live.hooks_active_mask != 0u);
        ImGui::TextColored(any_hook ? kGreenBright : kAmber,
                           "RV4 build %u [0x%02X]", rv4_live.build_id,
                           static_cast<unsigned>(rv4_live.hooks_active_mask));
    }
    ImGui::EndChild();

    // Presets + Benchmark Strip
    const struct { const char* label; PresetId id; } preset_btns[] = {
        {"Max FPS", PresetId::MaxFps},
        {"Balanceado", PresetId::Balanced},
        {"Fidelidade", PresetId::Fidelity},
        {"Multi-Core HC", PresetId::MultiCoreHC},
    };
    for (int i = 0; i < 4; ++i) {
        if (i > 0) ImGui::SameLine();
        const bool active = (cfg_local.pod.preset == static_cast<uint8_t>(preset_btns[i].id));
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, kGreenMid);
        if (ImGui::Button(preset_btns[i].label, ImVec2(105.0f, 26.0f))) {
            cfg_local.apply_preset(preset_btns[i].id);
            changed = true;
        }
        if (active) ImGui::PopStyleColor();
    }

    ImGui::SameLine();
    ImGui::BeginDisabled(bench_running);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.08f, 0.42f, 0.22f, 1.0f));
    if (ImGui::Button("Benchmark A/B (30s)", ImVec2(158.0f, 26.0f))) {
        cfg_local.pod.benchmark_request_id += 1u;
        if (cfg_local.pod.benchmark_request_id == 0u) cfg_local.pod.benchmark_request_id = 1u;
        changed = true;
    }
    ImGui::PopStyleColor();
    ImGui::EndDisabled();

    if (bench_running) {
        ImGui::TextColored(kAmber, ">> Benchmark A/B: %s (%.1fs restantes)",
            (rv4_live.bench_phase == BenchmarkPhase::BaselineOff) ? "1/2 STOCK OFF" : "2/2 A3PERF ON",
            rv4_live.bench_phase_remaining_s);
    } else if (rv4_live.bench_phase == BenchmarkPhase::Completed && rv4_live.bench_off_avg_fps > 0.1f) {
        const float d_fps = rv4_live.bench_on_avg_fps - rv4_live.bench_off_avg_fps;
        const float d_pct = (d_fps / rv4_live.bench_off_avg_fps) * 100.0f;
        ImGui::TextColored(d_fps >= 0.0f ? kGreenBright : kRed,
            "Ultimo A/B: OFF %.1f -> ON %.1f FPS  (%+.1f FPS / %+.1f%%  |  p95 %.1f -> %.1f ms)",
            rv4_live.bench_off_avg_fps, rv4_live.bench_on_avg_fps, d_fps, d_pct,
            rv4_live.bench_off_p95_ms, rv4_live.bench_on_p95_ms);
    }

    ImGui::Spacing();

    if (ImGui::BeginTabBar("A3PerfTabs")) {
        // ============================================================
        // TAB 1: RESUMO
        // ============================================================
        if (ImGui::BeginTabItem("Resumo")) {
            bool master = cfg_local.pod.enabled != 0;
            if (ImGui::Checkbox("Ativar A3Perf", &master)) {
                cfg_local.pod.enabled = master ? 1 : 0;
                changed = true;
            }
            ImGui::SameLine(0.0f, 20.0f);
            ImGui::SetNextItemWidth(220.0f);
            if (ImGui::SliderFloat("FPS Alvo", &cfg_local.pod.target_fps, 30.0f, 120.0f, "%.0f FPS")) {
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }

            ImGui::Spacing();
            ImGui::BeginChild("FrameBudgetCard", ImVec2(0.0f, 150.0f), true);
            {
                ImGui::TextColored(kGreenBright, "ORCAMENTO DO FRAME (ms na Thread 0)");
                ImGui::Separator();
                const auto& fb = rv4_live.frame_budget;
                const float total = std::max(1.0f, ft_local.avg_frame_time_ms);
                const float accounted = fb.scripts_ms + fb.job_wait_ms + fb.scene_draw_ms;
                const float other = std::max(0.0f, ft_local.avg_frame_time_ms - accounted);

                auto draw_bar = [&](const char* name, float ms, float warn_ms) {
                    char lbl[64];
                    std::snprintf(lbl, sizeof(lbl), "%-18s %5.2f ms (%2.0f%%)", name, ms, std::min(100.0f, (ms / total) * 100.0f));
                    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, (ms >= warn_ms) ? kAmber : kGreenMid);
                    ImGui::ProgressBar(std::clamp(ms / total, 0.0f, 1.0f), ImVec2(-1.0f, 18.0f), lbl);
                    ImGui::PopStyleColor();
                };
                draw_bar("Scripts SQF", fb.scripts_ms, 6.0f);
                draw_bar("JobWait / uSens", fb.job_wait_ms, 5.0f);
                draw_bar("Scene Draw", fb.scene_draw_ms, 4.0f);
                draw_bar("Outros (residuo)", other, 10.0f);
            }
            ImGui::EndChild();

            ImGui::BeginChild("BridgeStatsCard", ImVec2(0.0f, 106.0f), true);
            {
                ImGui::TextColored(kGreenBright, "MOTOR RV4 - ESTADO REAL");
                ImGui::Separator();
                const uint32_t desired_w = (cpu_local.logical_count > 2u)
                    ? std::min<uint32_t>(cpu_local.logical_count - 1u, 15u) : 5u;
                const bool workers_ok = (rv4_live.jobmgr_workers_active >= desired_w);
                ImGui::TextColored(workers_ok ? kGreenBright : kAmber,
                    "enfWorkShort no boot (leitura): %u de %u esperados p/ %uT | contextos: %u",
                    rv4_live.jobmgr_workers_active, desired_w, cpu_local.logical_count,
                    rv4_live.jobmgr_contexts_active);
                if (!workers_ok) {
                    ImGui::TextDisabled("Inicie pelo launcher A3Perf para aplicar -cpuCount/-exThreads no boot.");
                }
                ImGui::Text("Chunks finos cSim: %s | uSens: %.2f ms | SQF+FSM: %.2f ms (Sched %.2f / Unsched %.2f) | Async RPT: %u/f",
                            rv4_live.work_stealing_hook_active ? "hook ativo" : "indisponivel nesta build",
                            rv4_live.usens_wall_ms, rv4_live.sqf_ms_per_frame,
                            rv4_live.sqf_sched_ms_per_frame, rv4_live.sqf_unsched_ms_per_frame,
                            rv4_live.rpt_async_writes);
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        // ============================================================
        // TAB 2: CPU & MULTI-CORE (12 THREADS + CLUSTER HC)
        // ============================================================
        if (ImGui::BeginTabItem("CPU & Multi-Core")) {
            const uint32_t n = std::min(cpu_local.logical_count, kMaxLogicalCpus);
            if (n == 0u) {
                ImGui::TextDisabled("Sem dados de CPU.");
            } else {
                const uint32_t half = (n + 1u) / 2u;
                ImGui::Columns(2, "OverlayCpuCols", false);
                ImGui::TextColored(kGreenBright, "Threads logicos 0-%u", half - 1u);
                for (uint32_t i = 0; i < half; ++i) {
                    char buf[32];
                    std::snprintf(buf, sizeof(buf), "T%02u  %5.1f%%", i, cpu_local.core_usage_pct[i]);
                    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, usage_color(cpu_local.core_usage_pct[i]));
                    ImGui::ProgressBar(cpu_local.core_usage_pct[i] / 100.0f, ImVec2(-1.0f, 18.0f), buf);
                    ImGui::PopStyleColor();
                }
                ImGui::NextColumn();
                ImGui::TextColored(kGreenSoft, "Threads logicos %u-%u", half, n - 1u);
                for (uint32_t i = half; i < n; ++i) {
                    char buf[32];
                    std::snprintf(buf, sizeof(buf), "T%02u  %5.1f%%", i, cpu_local.core_usage_pct[i]);
                    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, usage_color(cpu_local.core_usage_pct[i]));
                    ImGui::ProgressBar(cpu_local.core_usage_pct[i] / 100.0f, ImVec2(-1.0f, 18.0f), buf);
                    ImGui::PopStyleColor();
                }
                ImGui::Columns(1);
            }

            ImGui::Spacing();
            ImGui::BeginChild("CpuControlCard", ImVec2(0.0f, 145.0f), true);
            {
                ImGui::TextColored(kGreenBright, "ESCALONAMENTO E WORKERS");
                ImGui::Separator();
                const uint32_t desired_w = (cpu_local.logical_count > 2u)
                    ? std::min<uint32_t>(cpu_local.logical_count - 1u, 15u) : 5u;
                ImGui::TextColored((rv4_live.jobmgr_workers_active >= desired_w) ? kGreenBright : kAmber,
                    "enfWorkShort no boot: %u/%u | Hook GetWorkerCount: %s | Preferencia chunks finos: %s",
                    rv4_live.jobmgr_workers_active, desired_w,
                    rv4_live.work_stealing_hook_active ? "ativo" : "indisponivel",
                    cfg_local.pod.work_stealing_chunks_enabled ? "ON" : "OFF");
                bool ws_on = cfg_local.pod.work_stealing_chunks_enabled != 0;
                if (ImGui::Checkbox("Chunks finos no cSim (via GetWorkerCount, se suportado)", &ws_on)) {
                    cfg_local.pod.work_stealing_chunks_enabled = ws_on ? 1 : 0;
                    changed = true;
                }
                bool aff_on = cfg_local.pod.thread_affinity_tuning != 0;
                if (ImGui::Checkbox("Fixar afinidade (T0 + workers nos cores livres; OFF = Windows)", &aff_on)) {
                    cfg_local.pod.thread_affinity_tuning = aff_on ? 1 : 0;
                    cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                bool ccx1_iso = cfg_local.pod.ccx1_isolate_secondary != 0;
                if (ImGui::Checkbox("Isolar threads secundarias no 2o bloco de cores (0xFC0, opt-in)", &ccx1_iso)) {
                    cfg_local.pod.ccx1_isolate_secondary = ccx1_iso ? 1 : 0;
                    cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }

                SharedServerSlot srv{};
                SharedHcSlot hcs[kMaxHeadlessClients]{};
                if (ipc_ptr && ipc_ptr->is_open()) {
                    ipc_ptr->read_cluster(srv, hcs);
                }
                ImGui::TextColored(kMuted, "Host/Server: %s (Grupos=%u)  |  HC1: %s (%u grp)  |  HC2: %s (%u grp)",
                                   srv.active ? "ATIVO" : "Local", srv.total_ai_groups,
                                   hcs[0].active ? "ON" : "OFF", hcs[0].local_groups,
                                   hcs[1].active ? "ON" : "OFF", hcs[1].local_groups);
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        // ============================================================
        // TAB 3: MOTOR RV4 (BRIDGE CONTROLES)
        // ============================================================
        if (ImGui::BeginTabItem("Motor RV4")) {
            ImGui::BeginChild("UsensCard", ImVec2(0.0f, 158.0f), true);
            {
                ImGui::TextColored(kGreenBright, "BRIDGE uSens & AI SUBGROUP PLAN");
                ImGui::Separator();
                bool usens_on = cfg_local.pod.usens_bridge_enabled != 0;
                if (ImGui::Checkbox("Ativar Bridge Adaptativa uSens + AI Plan", &usens_on)) {
                    cfg_local.pod.usens_bridge_enabled = usens_on ? 1 : 0;
                    cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                bool usens_exp = cfg_local.pod.usens_transplant_enabled != 0;
                if (ImGui::Checkbox("EXP-1 transplante sensores (automatico, pool proprio)", &usens_exp)) {
                    cfg_local.pod.usens_transplant_enabled = usens_exp ? 1 : 0;
                    cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                ImGui::TextDisabled("Experimental 154245: ligado por padrao; auto-desliga se um worker faultar. OFF = sequencial nativo.");
                if (ImGui::SliderFloat("Budget uSens (ms/f)", &cfg_local.pod.usens_budget_ms, 0.5f, 7.0f, "%.2f ms")) {
                    cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                if (ImGui::SliderFloat("Budget AI Plan (ms/f)", &cfg_local.pod.ai_plan_budget_ms, 0.5f, 6.0f, "%.2f ms")) {
                    cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
            }
            ImGui::EndChild();

            ImGui::BeginChild("SqfRptCard", ImVec2(0.0f, 92.0f), true);
            {
                ImGui::TextColored(kGreenBright, "SQF SCHEDULER & ASYNC .RPT");
                ImGui::Separator();
                bool sqf_lim = cfg_local.pod.sqf_sched_limiter_enabled != 0;
                if (ImGui::Checkbox("Limitar budget de scripts spawned", &sqf_lim)) {
                    cfg_local.pod.sqf_sched_limiter_enabled = sqf_lim ? 1 : 0;
                    cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                ImGui::SameLine(0.0f, 20.0f);
                bool rpt_on = cfg_local.pod.async_rpt_enabled != 0;
                if (ImGui::Checkbox("Async .rpt (worker dedicado)", &rpt_on)) {
                    cfg_local.pod.async_rpt_enabled = rpt_on ? 1 : 0;
                    cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                if (ImGui::SliderFloat("Budget Maximo spawn (ms/f)", &cfg_local.pod.sqf_sched_budget_ms, 0.5f, 6.0f, "%.1f ms")) {
                    cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
            }
            ImGui::EndChild();

            ImGui::BeginChild("VisualCard", ImVec2(0.0f, 118.0f), true);
            {
                ImGui::TextColored(kGreenBright, "VISUAL & ANTI-BOMBARDEIO (OPCIONAL)");
                ImGui::Separator();
                bool sim_lod = cfg_local.pod.engine_sim_lod_enabled != 0;
                if (ImGui::Checkbox("LOD adaptativo de entidades", &sim_lod)) {
                    cfg_local.pod.engine_sim_lod_enabled = sim_lod ? 1 : 0;
                    cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                ImGui::SameLine(0.0f, 16.0f);
                bool eng_cull = cfg_local.pod.engine_culling_enabled != 0;
                if (ImGui::Checkbox("Culling Visual", &eng_cull)) {
                    cfg_local.pod.engine_culling_enabled = eng_cull ? 1 : 0;
                    cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                ImGui::SameLine(0.0f, 16.0f);
                bool shd_cull = cfg_local.pod.engine_shadow_cull_enabled != 0;
                if (ImGui::Checkbox("Sombras", &shd_cull)) {
                    cfg_local.pod.engine_shadow_cull_enabled = shd_cull ? 1 : 0;
                    cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                if (rv4_live.build_id == 154245u) {
                    ImGui::TextDisabled("Build 154245: LOD completo delega ao nativo ate remapear som/pausa (RE-0c).");
                }
                if (ImGui::SliderFloat("Raio Full-Rate Combate (m)", &cfg_local.pod.engine_near_full_sim_dist_m, 80.0f, 600.0f, "%.0f m")) {
                    cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        // ============================================================
        // TAB 4: DIAGNOSTICO (PROFILER OPT-IN)
        // ============================================================
        if (ImGui::BeginTabItem("Diagnostico")) {
            MainThreadProfiler* prof = nullptr;
            {
                std::lock_guard<std::mutex> lk(mutex_);
                prof = profiler_;
            }
            if (prof) {
                const bool running = prof->is_running();
                const auto snap = prof->snapshot(6, 10);
                ImGui::Text("Main Thread TID: %u  |  Status: %s  |  Amostras: %llu",
                            snap.target_tid,
                            running ? "GRAVANDO (40 Hz)" : "DESLIGADO",
                            static_cast<unsigned long long>(snap.total_samples));
                ImGui::TextDisabled("Aviso: suspender a main thread pode causar stutter momentaneo.");
                if (ImGui::Button(running ? "Parar Profiler" : "Iniciar Profiler", ImVec2(140.0f, 24.0f))) {
                    if (running) prof->stop();
                    else prof->start(25);
                }
                ImGui::SameLine();
                if (ImGui::Button("Limpar", ImVec2(80.0f, 24.0f))) {
                    prof->reset_samples();
                }
                ImGui::Spacing();
                ImGui::TextColored(kGreenBright, "MODULOS NA MAIN THREAD");
                for (const auto& m : snap.top_modules) {
                    char lbl[96];
                    std::snprintf(lbl, sizeof(lbl), "%-26s %5.1f%%", m.module_name.c_str(), m.pct);
                    ImGui::ProgressBar(m.pct / 100.0f, ImVec2(-1.0f, 16.0f), lbl);
                }
                ImGui::Spacing();
                ImGui::TextColored(kGreenBright, "TOP HOTSPOTS (RVA)");
                for (const auto& r : snap.top_rvas) {
                    ImGui::Text("  %5.1f%%   %s+0x%llX",
                                r.pct, r.module_name.c_str(), static_cast<unsigned long long>(r.rva_bucket));
                }
            } else {
                ImGui::TextDisabled("Profiler indisponivel.");
            }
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
