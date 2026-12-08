#include "overlay_ui.hpp"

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

    ImGui::SetNextWindowSize(ImVec2(560.0f, 470.0f), ImGuiCond_FirstUseEver);
    bool open = true;
    if (!ImGui::Begin("A3Perf Multi-Core Control [F9]", &open, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        if (!open) set_visible(false);
        return;
    }
    if (!open) {
        set_visible(false);
    }

    bool changed = false;

    // Status Header
    ImGui::Text("Modo: %s  |  FPS: %.1f  |  Frame: %.2f ms (p95: %.2f ms)  |  CPU: %.1f%%",
                role_to_string(ft_local.role),
                ft_local.fps,
                ft_local.avg_frame_time_ms,
                ft_local.p95_frame_time_ms,
                cpu_local.total_usage_pct);
    ImGui::Text("Budget Aplicacao: %.3f / %.2f ms  |  Culled: %u/%u  |  VD: %.0fm / Obj: %.0fm",
                ft_local.apply_budget_used_ms,
                cfg_local.pod.apply_budget_ms,
                ft_local.units_culled,
                ft_local.units_tracked,
                ft_local.current_view_distance,
                ft_local.current_object_distance);
    ImGui::Separator();

    // Presets Bar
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
    ImGui::Separator();

    if (ImGui::BeginTabBar("A3PerfTabs")) {
        if (ImGui::BeginTabItem("Otimizadores")) {
            bool master = cfg_local.pod.enabled != 0;
            if (ImGui::Checkbox("Ativar Motor A3Perf (Master)", &master)) {
                cfg_local.pod.enabled = master ? 1 : 0;
                changed = true;
            }
            if (ImGui::SliderFloat("Budget Main Thread (ms/frame)", &cfg_local.pod.apply_budget_ms, 0.15f, 2.0f, "%.2f ms")) {
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }

            ImGui::SeparatorText("Culling & Oclusao (Workers)");
            bool cull = cfg_local.pod.culling_enabled != 0;
            if (ImGui::Checkbox("Ativar Culling Local (hideObject)", &cull)) {
                cfg_local.pod.culling_enabled = cull ? 1 : 0;
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Raio Seguro Minimo (m)", &cfg_local.pod.culling_min_safe_dist_m, 40.0f, 400.0f, "%.0f m")) {
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Distancia Maxima Visivel (m)", &cfg_local.pod.culling_max_dist_m, 500.0f, 3000.0f, "%.0f m")) {
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }

            ImGui::SeparatorText("Simulacao Dinamica & Auto View Distance");
            bool dynsim = cfg_local.pod.dynsim_enabled != 0;
            if (ImGui::Checkbox("Ativar Simulacao Dinamica em Lote", &dynsim)) {
                cfg_local.pod.dynsim_enabled = dynsim ? 1 : 0;
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Raio Infantaria (m)", &cfg_local.pod.dynsim_infantry_dist_m, 400.0f, 2000.0f, "%.0f m")) {
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            bool autovd = cfg_local.pod.auto_vd_enabled != 0;
            if (ImGui::Checkbox("Ativar Auto View Distance", &autovd)) {
                cfg_local.pod.auto_vd_enabled = autovd ? 1 : 0;
                cfg_local.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("FPS Alvo (Auto VD)", &cfg_local.pod.target_fps, 30.0f, 120.0f, "%.0f FPS")) {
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
