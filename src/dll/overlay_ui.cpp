#include "overlay_ui.hpp"
#include "rv4_engine_hooks.hpp"

#include "a3perf/cpu_topology.hpp"
#include "a3perf/logger.hpp"
#include "a3perf/tactical_ui.hpp"
#include "a3perf/version.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdio>

namespace a3perf {

namespace {
int usage_severity(float pct) noexcept {
    if (pct >= 88.0f) return 2;
    if (pct >= 72.0f) return 1;
    return 0;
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
    ui::apply_military_amber_style(true);
}

void OverlayUI::render_imgui() {
    const auto rv4_live = Rv4EngineHooks::instance().snapshot_telemetry();
    const bool bench_running = (rv4_live.bench_phase == BenchmarkPhase::BaselineOff ||
                                rv4_live.bench_phase == BenchmarkPhase::ActiveOn);
    if (bench_running && !is_visible()) {
        ImGui::SetNextWindowPos(ImVec2(16.0f, 16.0f), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.92f);
        constexpr ImGuiWindowFlags hud_flags =
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
        if (ImGui::Begin("##A3PerfBenchHud", nullptr, hud_flags)) {
            const bool is_off = (rv4_live.bench_phase == BenchmarkPhase::BaselineOff);
            ImGui::TextColored(is_off ? ui::kWarnOrange : ui::kAmberBright,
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
    {
        std::lock_guard<std::mutex> lk(mutex_);
        cfg_local = config_;
        ft_local = telemetry_;
        cpu_local = cpu_;
    }

    ImGui::SetNextWindowSize(ImVec2(700.0f, 520.0f), ImGuiCond_FirstUseEver);
    bool open = true;
    char a3perf_title[128];
    std::snprintf(a3perf_title, sizeof(a3perf_title), "A3PERF %s  //  PERFORMANCE TOTAL  [F9]", a3perf::kVersionDisplay);
    if (!ImGui::Begin(a3perf_title, &open, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        if (!open) set_visible(false);
        return;
    }
    if (!open) {
        set_visible(false);
    }

    bool changed = false;

    // Executive Top KPI Bar
    ImGui::BeginChild("TopKpiBar", ImVec2(0.0f, 42.0f), true, ImGuiWindowFlags_NoScrollbar);
    {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f);
        const ImVec4 fps_col = (ft_local.fps >= 54.0f)
            ? ui::kAmberBright : ((ft_local.fps >= 38.0f) ? ui::kWarnOrange : ui::kDangerRed);
        ImGui::TextColored(fps_col, "FPS %.1f", ft_local.fps);
        ImGui::SameLine(0.0f, 14.0f);
        ImGui::TextColored(ui::kTextPrimary, "Avg %.1f ms  (p95 %.1f ms)", ft_local.avg_frame_time_ms, ft_local.p95_frame_time_ms);
        ImGui::SameLine(0.0f, 14.0f);
        ImGui::TextColored(ui::kTextMuted, "CPU %.0f%%", cpu_local.total_usage_pct);

        const float rx = ImGui::GetWindowWidth() - 220.0f;
        if (rx > 410.0f) {
            ImGui::SameLine(rx);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 2.0f);
            char hc_lbl[40];
            std::snprintf(hc_lbl, sizeof(hc_lbl), "HCs: %u | IAs: %u",
                          static_cast<unsigned>(rv4_live.hc_connected_count),
                          rv4_live.hc_groups_transferred);
            ui::tactical_pill(hc_lbl, rv4_live.hc_connected_count > 0);
        }
    }
    ImGui::EndChild();

    // Master Toggle (zero preset/benchmark/fine-tuning clutter)
    bool master = cfg_local.pod.enabled != 0;
    if (ImGui::Checkbox("Performance Total Ativa", &master)) {
        cfg_local.pod.enabled = master ? 1 : 0;
        changed = true;
    }

    ImGui::Spacing();

    if (ImGui::BeginTabBar("A3PerfTabs")) {
        // ============================================================
        // TAB 1: PAINEL (MULTI-CORE HC + ORCAMENTO DO FRAME)
        // ============================================================
        if (ImGui::BeginTabItem("Painel")) {
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ui::tactical_tab_fade_alpha(10));
            ImGui::BeginChild("MultiCoreCard", ImVec2(0.0f, 142.0f), true);
            {
                ui::tactical_section_header("MULTI-CORE HC UNIVERSAL");

                ui::tactical_pill(rv4_live.net_server_active ? "LAN ATIVO" : "MODO SP", rv4_live.net_server_active);
                ImGui::SameLine(0.0f, 6.0f);
                ui::tactical_pill(rv4_live.net_hc_bridge_unlocked ? "PONTE LIBERADA" : "PONTE OFF", rv4_live.net_hc_bridge_unlocked);
                ImGui::SameLine(0.0f, 6.0f);
                char g_pill[48];
                std::snprintf(g_pill, sizeof(g_pill), "IAs NOS HCs: %u (%u HCs)",
                              rv4_live.hc_groups_transferred,
                              static_cast<unsigned>(rv4_live.hc_connected_count));
                ui::tactical_pill(g_pill, rv4_live.hc_groups_transferred > 0);

                ImGui::Spacing();
                bool auto_hc = cfg_local.pod.auto_hc_enabled != 0;
                if (ImGui::Checkbox("Automacao Total HC", &auto_hc)) {
                    cfg_local.pod.auto_hc_enabled = auto_hc ? 1 : 0;
                    changed = true;
                }
                ImGui::SameLine(0.0f, 16.0f);
                bool iso_ccx = cfg_local.pod.auto_ccx_isolate_hc != 0;
                if (ImGui::Checkbox("Isolar Host dos Workers HC", &iso_ccx)) {
                    cfg_local.pod.auto_ccx_isolate_hc = iso_ccx ? 1 : 0;
                    changed = true;
                }

                if (!rv4_live.net_server_active) {
                    if (ui::tactical_button("Ativar Ponte SP -> HC (Loopback 127.0.0.1)", ImVec2(320.0f, 26.0f), true)) {
                        cfg_local.pod.net_bridge_create_server_req_id += 1u;
                        if (cfg_local.pod.net_bridge_create_server_req_id == 0u) cfg_local.pod.net_bridge_create_server_req_id = 1u;
                        changed = true;
                    }
                } else {
                    static const UniversalAffinityPlan kOvPlan =
                        compute_universal_affinity_plan(detect_host_cpu_topology());
                    const bool ccx_locked = (ft_local.ccx_host_isolated != 0);
                    ImGui::TextColored(ccx_locked ? ui::kAmberBright : ui::kTextMuted,
                                       "Isolamento CPU: %s  |  Transfer nativo C++ ativo",
                                       ccx_locked ? kOvPlan.summary.c_str() : "Aguardando HCs conectarem");
                }
            }
            ImGui::EndChild();

            ImGui::BeginChild("FrameBudgetCard", ImVec2(0.0f, 184.0f), true);
            {
                ui::tactical_section_header("ORCAMENTO DO FRAME (ms na Thread 0)");
                const auto& fb = rv4_live.frame_budget;
                const float total = std::max(1.0f, ft_local.avg_frame_time_ms);
                const float accounted = fb.scripts_ms + fb.job_wait_ms + fb.scene_draw_ms;
                const float other = std::max(0.0f, ft_local.avg_frame_time_ms - accounted);

                auto draw_phase = [&](const char* name, float ms, float warn_ms, float crit_ms) {
                    char rbuf[40];
                    std::snprintf(rbuf, sizeof(rbuf), "%.2f ms (%.0f%%)", ms, std::min(100.0f, (ms / total) * 100.0f));
                    const int sev = (ms >= crit_ms) ? 2 : ((ms >= warn_ms) ? 1 : 0);
                    ui::tactical_gradient_bar(name, rbuf, ms / total, 20.0f, sev);
                };
                draw_phase("Scripts SQF", fb.scripts_ms, 6.0f, 10.0f);
                draw_phase("JobWait / uSens", fb.job_wait_ms, 5.0f, 9.0f);
                draw_phase("Scene Draw", fb.scene_draw_ms, 4.0f, 7.0f);
                draw_phase("Motor / IA", other, 10.0f, 16.0f);

                ImGui::Spacing();
                ImGui::TextColored(ui::kTextMuted, "EntSimLOD Skip: %.0f%%  |  Workers: %u  |  uSens: %.2f ms  |  Async RPT: %u/f",
                                   rv4_live.ent_sim_lod_skip_pct,
                                   rv4_live.jobmgr_workers_active,
                                   rv4_live.usens_wall_ms,
                                   rv4_live.rpt_async_writes);
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::EndTabItem();
        }

        // ============================================================
        // TAB 2: CPU & MULTI-CORE
        // ============================================================
        if (ImGui::BeginTabItem("CPU & Multi-Core")) {
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ui::tactical_tab_fade_alpha(11));
            const uint32_t n = std::min(cpu_local.logical_count, kMaxLogicalCpus);
            if (n == 0u) {
                ImGui::TextDisabled("Sem dados de CPU.");
            } else {
                static const UniversalAffinityPlan kOvCpuPlan =
                    compute_universal_affinity_plan(detect_host_cpu_topology());
                const uint32_t half = (n + 1u) / 2u;
                ImGui::Columns(2, "OverlayCpuCols", false);
                ImGui::TextColored(ui::kTextPrimary, "%s (T0-%u)", kOvCpuPlan.primary_label.c_str(), half - 1u);
                for (uint32_t i = 0; i < half; ++i) {
                    char lbuf[16], rbuf[16];
                    std::snprintf(lbuf, sizeof(lbuf), "T%02u", i);
                    std::snprintf(rbuf, sizeof(rbuf), "%4.1f%%", cpu_local.core_usage_pct[i]);
                    ui::tactical_gradient_bar(lbuf, rbuf, cpu_local.core_usage_pct[i] / 100.0f, 18.0f, usage_severity(cpu_local.core_usage_pct[i]));
                }
                ImGui::NextColumn();
                ImGui::TextColored(ui::kTextPrimary, "%s (T%u-%u)", kOvCpuPlan.secondary_label.c_str(), half, n - 1u);
                for (uint32_t i = half; i < n; ++i) {
                    char lbuf[16], rbuf[16];
                    std::snprintf(lbuf, sizeof(lbuf), "T%02u", i);
                    std::snprintf(rbuf, sizeof(rbuf), "%4.1f%%", cpu_local.core_usage_pct[i]);
                    ui::tactical_gradient_bar(lbuf, rbuf, cpu_local.core_usage_pct[i] / 100.0f, 18.0f, usage_severity(cpu_local.core_usage_pct[i]));
                }
                ImGui::Columns(1);
            }

            ImGui::Spacing();
            ImGui::BeginChild("CpuControlCard", ImVec2(0.0f, 108.0f), true);
            {
                ui::tactical_section_header("AFINIDADE & WORKERS HC");
                bool iso_ccx = cfg_local.pod.auto_ccx_isolate_hc != 0;
                if (ImGui::Checkbox("Isolar Host dos Workers HC/Dedicated automaticamente", &iso_ccx)) {
                    cfg_local.pod.auto_ccx_isolate_hc = iso_ccx ? 1 : 0;
                    changed = true;
                }
                int hc_cnt = static_cast<int>(cfg_local.pod.hc_count);
                ImGui::SetNextItemWidth(180.0f);
                if (ImGui::SliderInt("Workers HC", &hc_cnt, 1, 2)) {
                    cfg_local.pod.hc_count = static_cast<uint32_t>(hc_cnt);
                    changed = true;
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::EndTabItem();
        }

        // ============================================================
        // TAB 3: DIAGNOSTICO (PROFILER OPT-IN)
        // ============================================================
        if (ImGui::BeginTabItem("Diagnostico")) {
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ui::tactical_tab_fade_alpha(12));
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
                if (ui::tactical_button(running ? "Parar Profiler" : "Iniciar Profiler", ImVec2(148.0f, 26.0f), !running, running)) {
                    if (running) prof->stop();
                    else prof->start(25);
                }
                ImGui::SameLine();
                if (ui::tactical_button("Limpar", ImVec2(90.0f, 26.0f))) {
                    prof->reset_samples();
                }
                ImGui::Spacing();
                ui::tactical_section_header("MODULOS NA MAIN THREAD");
                for (const auto& m : snap.top_modules) {
                    char rbuf[24];
                    std::snprintf(rbuf, sizeof(rbuf), "%5.1f%%", m.pct);
                    ui::tactical_gradient_bar(m.module_name.c_str(), rbuf, m.pct / 100.0f, 17.0f, 0);
                }
                ImGui::Spacing();
                ui::tactical_section_header("TOP HOTSPOTS (RVA)");
                for (const auto& r : snap.top_rvas) {
                    ImGui::Text("  %5.1f%%   %s+0x%llX",
                                r.pct, r.module_name.c_str(), static_cast<unsigned long long>(r.rva_bucket));
                }
            } else {
                ImGui::TextDisabled("Profiler indisponivel.");
            }
            ImGui::PopStyleVar();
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
