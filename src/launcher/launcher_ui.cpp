#include "launcher_ui.hpp"

#include "a3perf/cpu_topology.hpp"
#include "a3perf/injector.hpp"
#include "a3perf/logger.hpp"
#include "a3perf/tactical_ui.hpp"
#include "a3perf/version.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace a3perf {

namespace {
int usage_severity(float pct) noexcept {
    if (pct >= 88.0f) return 2;
    if (pct >= 72.0f) return 1;
    return 0;
}

void copy_to_buf(const std::string& src, char* dst, size_t cap) {
    if (cap == 0) return;
    std::strncpy(dst, src.c_str(), cap - 1);
    dst[cap - 1] = '\0';
}

uint32_t count_semicolon_mods(const std::string& s) {
    uint32_t count = 0;
    size_t pos = 0;
    while (pos < s.size()) {
        size_t next = s.find(';', pos);
        if (next == std::string::npos) next = s.size();
        if (next > pos) ++count;
        pos = next + 1;
    }
    return count;
}
} // namespace

void LauncherUI::init(const std::filesystem::path& config_path, const std::wstring& ipc_name) {
    config_path_ = config_path;
    if (!config_.load_from_file(config_path_)) {
        config_ = A3PerfConfig::from_preset(PresetId::MultiCoreHC);
        const std::string auto_dir = detect_arma3_install_dir();
        if (!auto_dir.empty()) {
            config_.arma3_path = auto_dir;
        }
        config_.save_to_file(config_path_);
    } else {
        std::error_code ec;
        if (config_.arma3_path.empty() ||
            !std::filesystem::exists(std::filesystem::path(config_.arma3_path) / "arma3_x64.exe", ec)) {
            const std::string auto_dir = detect_arma3_install_dir();
            if (!auto_dir.empty()) {
                config_.arma3_path = auto_dir;
                config_.save_to_file(config_path_);
            }
        }
    }

    copy_to_buf(config_.arma3_path, arma3_path_buf_, sizeof(arma3_path_buf_));
    copy_to_buf(config_.extra_mods, extra_mods_buf_, sizeof(extra_mods_buf_));
    copy_to_buf(config_.mission_pbo, mission_pbo_buf_, sizeof(mission_pbo_buf_));
    cloned_mod_count_ = count_semicolon_mods(config_.extra_mods);

    ipc_.open_or_create(ipc_name);
    ipc_.touch_launcher_heartbeat(GetCurrentProcessId());
    ipc_.publish_config(config_.pod);

    CpuSnapshot warmup{};
    cpu_telemetry_.sample(warmup);
    last_cpu_sample_ms_ = IpcChannel::now_epoch_ms();
    status_banner_ = "Modo Performance Total ativo. Abra o Arma 3 normalmente.";
}

void LauncherUI::shutdown() {
    if (callbacks_.on_stop_session) {
        callbacks_.on_stop_session();
    }
    ipc_.close();
}

void LauncherUI::save_and_publish() {
    config_.arma3_path = arma3_path_buf_;
    config_.mission_pbo = mission_pbo_buf_;
    config_.save_to_file(config_path_);
    if (ipc_.is_open()) {
        ipc_.publish_config(config_.pod);
    }
}

void LauncherUI::tick() {
    const uint64_t now = IpcChannel::now_epoch_ms();
    if (ipc_.is_open()) {
        ipc_.touch_launcher_heartbeat(GetCurrentProcessId());

        SharedConfigPod incoming{};
        if (ipc_.read_config(incoming, last_cfg_seq_)) {
            config_.pod = incoming;
            config_.save_to_file(config_path_);
        }

        ipc_.read_telemetry(client_ft_, client_cpu_, last_tel_seq_);

        // Sincronizacao silenciosa em segundo plano (sem expor na UI)
        std::string cap_dir, cap_mods;
        uint32_t cap_cnt = 0;
        if (ipc_.read_client_env(cap_dir, cap_mods, cap_cnt, last_env_seq_)) {
            bool updated = false;
            if (!cap_dir.empty() && cap_dir != config_.arma3_path) {
                config_.arma3_path = cap_dir;
                copy_to_buf(config_.arma3_path, arma3_path_buf_, sizeof(arma3_path_buf_));
                updated = true;
            }
            if (cap_cnt > 0 && !cap_mods.empty() && cap_mods != config_.extra_mods) {
                config_.extra_mods = cap_mods;
                copy_to_buf(config_.extra_mods, extra_mods_buf_, sizeof(extra_mods_buf_));
                cloned_mod_count_ = cap_cnt;
                updated = true;
            }
            if (updated) {
                config_.save_to_file(config_path_);
            }
        }
    }

    if (now - last_cpu_sample_ms_ >= 500) {
        last_cpu_sample_ms_ = now;
        cpu_telemetry_.sample(local_cpu_);
    }

    const bool client_online = ipc_.is_client_alive(3000);
    const bool session_running = callbacks_.is_session_running ? callbacks_.is_session_running() : false;

    if (now - last_auto_inject_ms_ >= 1500) {
        last_auto_inject_ms_ = now;
        const auto pids = Injector::find_processes_by_name(L"arma3_x64.exe");
        detected_arma_pid_ = pids.empty() ? 0u : pids.front();

        if (auto_inject_enabled_ && detected_arma_pid_ != 0 &&
            !client_online && callbacks_.on_inject_running) {
            if (!Injector::is_module_loaded(detected_arma_pid_, L"a3perf_x64.dll")) {
                save_and_publish();
                status_banner_ = callbacks_.on_inject_running(config_);
            }
        }

        // Auto-cleanup: encerra HCs/Dedicated silenciosamente quando o Arma 3 fecha
        if (detected_arma_pid_ == 0 && !client_online && session_running && callbacks_.on_stop_session) {
            callbacks_.on_stop_session();
            auto_hc_launched_for_srv_ = false;
            user_stopped_hc_ = false;
            last_dedicated_req_id_ = 0;
            pending_dedicated_ready_id_ = 0;
            dedicated_launch_started_ms_ = 0;
            status_banner_ = "Arma 3 encerrado — workers CCX1 finalizados automaticamente.";
        }
    }

    // HC Working Set trim: 1 initial trim ~45s after HC start, then only under memory pressure
    if (session_running) {
        if (!was_session_running_) {
            was_session_running_ = true;
            hc_session_started_ms_ = now;
            last_hc_trim_ms_ = 0;
        } else if (callbacks_.on_trim_hc_ram) {
            const bool first_trim_due = (last_hc_trim_ms_ == 0) && (now - hc_session_started_ms_ >= 45000);
            const bool pressure_check_due = (last_hc_trim_ms_ != 0) && (now - last_hc_trim_ms_ >= 45000);
            if (first_trim_due || pressure_check_due) {
                last_hc_trim_ms_ = now;
                const size_t trimmed = callbacks_.on_trim_hc_ram(first_trim_due);
                if (trimmed > 0) {
                    char tmsg[128];
                    std::snprintf(tmsg, sizeof(tmsg),
                        "Working set trim (%s) aplicado em %zu HC(s) ativo(s).",
                        first_trim_due ? "inicial" : "pressao RAM", trimmed);
                    Logger::instance().info("Launcher", tmsg);
                }
            }
        }
    } else {
        was_session_running_ = false;
        hc_session_started_ms_ = 0;
        last_hc_trim_ms_ = 0;
    }

    // Fase 2 (v0.9.27): Roteamento Dual Transparente — Dedicated CCX1 sob demanda via IPC
    if (client_online &&
        config_.pod.enabled != 0 &&
        config_.pod.dedicated_auto_route != 0 &&
        client_ft_.dedicated_req_id != 0 &&
        client_ft_.dedicated_req_id != last_dedicated_req_id_ &&
        client_ft_.dedicated_req_state == 1 &&
        client_ft_.dedicated_mission_template[0] != '\0' &&
        callbacks_.on_launch_dedicated_ccx1) {
        last_dedicated_req_id_ = client_ft_.dedicated_req_id;
        const size_t tpl_len = strnlen(client_ft_.dedicated_mission_template,
                                       sizeof(client_ft_.dedicated_mission_template));
        const std::string mission_tpl(client_ft_.dedicated_mission_template, tpl_len);
        save_and_publish();
        if (callbacks_.on_launch_dedicated_ccx1(config_, mission_tpl)) {
            pending_dedicated_ready_id_ = last_dedicated_req_id_;
            dedicated_launch_started_ms_ = now;
            auto_hc_launched_for_srv_ = true;
            status_banner_ = "Dedicated CCX1 iniciando (" + mission_tpl + ")...";
        } else {
            status_banner_ = "Falha ao iniciar Dedicated CCX1 — mantendo Host+HC.";
        }
    }
    if (pending_dedicated_ready_id_ != 0 && (now - dedicated_launch_started_ms_ >= 2500)) {
        config_.pod.dedicated_server_ready_id = pending_dedicated_ready_id_;
        pending_dedicated_ready_id_ = 0;
        if (ipc_.is_open()) {
            ipc_.publish_config(config_.pod);
        }
        char dmsg[128];
        std::snprintf(dmsg, sizeof(dmsg),
            "Dedicated CCX1 pronto (127.0.0.1:%u) — cliente conectando.",
            static_cast<unsigned>(config_.pod.server_port));
        status_banner_ = dmsg;
        Logger::instance().info("Launcher", dmsg);
    }

    // Automacao Total Multi-Core HC (Host LAN e Ponte SP->HC)
    if (!client_online || client_ft_.net_server_active == 0) {
        auto_hc_launched_for_srv_ = false;
        user_stopped_hc_ = false;
    } else if (config_.pod.enabled != 0 &&
               config_.pod.auto_hc_enabled != 0 &&
               config_.pod.hc_count > 0 &&
               client_ft_.net_server_active != 0 &&
               client_ft_.net_hc_bridge_unlocked != 0 &&
               client_ft_.dual_route_mode != 2 &&
               client_ft_.dedicated_req_state != 1 &&
               pending_dedicated_ready_id_ == 0 &&
               !session_running &&
               !auto_hc_launched_for_srv_ &&
               !user_stopped_hc_ &&
               (now - last_auto_hc_ms_ >= 5000)) {
        last_auto_hc_ms_ = now;
        auto_hc_launched_for_srv_ = true;
        if (callbacks_.on_launch_multicore) {
            save_and_publish();
            callbacks_.on_launch_multicore(config_);
            char amsg[160];
            std::snprintf(amsg, sizeof(amsg),
                "Auto-HC: %u worker(s) HC iniciados no CCX1 (127.0.0.1:%u).",
                config_.pod.hc_count, static_cast<unsigned>(config_.pod.server_port));
            status_banner_ = amsg;
        }
    }
}

void LauncherUI::render() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);

    constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings;

    ImGui::Begin("A3Perf Launcher", nullptr, flags);

    const bool client_online = ipc_.is_client_alive(3000);
    const bool session_running = callbacks_.is_session_running ? callbacks_.is_session_running() : false;
    bool changed = false;

    // =========================================================================
    // TACTICAL HEADER BAR
    // =========================================================================
    ImGui::BeginChild("LauncherHeader", ImVec2(0.0f, 44.0f), true, ImGuiWindowFlags_NoScrollbar);
    {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f);
        ImGui::TextColored(ui::kAmberBright, "A3PERF");
        ImGui::SameLine();
        ImGui::TextColored(ui::kTextPrimary, "%s", a3perf::kVersionDisplay);
        ImGui::SameLine();
        ImGui::TextColored(ui::kTextMuted, "  //  PERFORMANCE TOTAL & MULTI-CORE HC");

        const float right_x = ImGui::GetWindowWidth() - 320.0f;
        if (right_x > 360.0f) {
            ImGui::SameLine(right_x);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 2.0f);
            ui::tactical_pill(client_online ? "ARMA 3 ATIVO" : "AGUARDANDO JOGO", client_online);
            ImGui::SameLine(0.0f, 8.0f);
            char hc_pill[32];
            std::snprintf(hc_pill, sizeof(hc_pill), "HCs: %u",
                          client_online ? static_cast<unsigned>(client_ft_.hc_connected_count) : 0u);
            ui::tactical_pill(hc_pill, client_online && client_ft_.hc_connected_count > 0);
        }
    }
    ImGui::EndChild();

    // =========================================================================
    // PRIMARY ACTION STRIP
    // =========================================================================
    char launch_lbl[64];
    std::snprintf(launch_lbl, sizeof(launch_lbl), "Iniciar Arma 3 (%uT)", local_cpu_.logical_count);
    if (ui::tactical_button(launch_lbl, ImVec2(178.0f, 34.0f), true)) {
        save_and_publish();
        if (callbacks_.on_launch_single) {
            callbacks_.on_launch_single(config_);
            status_banner_ = "Arma 3 iniciado em modo multi-thread.";
        }
    }

    ImGui::SameLine(0.0f, 8.0f);
    char inject_lbl[64];
    if (detected_arma_pid_ != 0) {
        std::snprintf(inject_lbl, sizeof(inject_lbl), "Injetar (PID %u)", detected_arma_pid_);
    } else {
        std::snprintf(inject_lbl, sizeof(inject_lbl), "Injetar DLL");
    }
    if (ui::tactical_button(inject_lbl, ImVec2(148.0f, 34.0f))) {
        save_and_publish();
        if (callbacks_.on_inject_running) {
            status_banner_ = callbacks_.on_inject_running(config_);
        }
    }

    ImGui::SameLine(0.0f, 8.0f);
    if (!session_running) {
        const bool is_sp_no_srv = client_online && (client_ft_.net_server_active == 0);
        if (is_sp_no_srv) {
            if (ui::tactical_button("Ativar Ponte SP -> HC", ImVec2(190.0f, 34.0f), true)) {
                config_.pod.net_bridge_create_server_req_id += 1u;
                if (config_.pod.net_bridge_create_server_req_id == 0u) config_.pod.net_bridge_create_server_req_id = 1u;
                user_stopped_hc_ = false;
                auto_hc_launched_for_srv_ = false;
                changed = true;
                status_banner_ = "Ponte Loopback SP->HC acionada. HCs conectarao automaticamente.";
            }
        } else {
            if (ui::tactical_button("Conectar HCs Agora", ImVec2(190.0f, 34.0f), true)) {
                user_stopped_hc_ = false;
                auto_hc_launched_for_srv_ = true;
                save_and_publish();
                if (callbacks_.on_launch_multicore) {
                    callbacks_.on_launch_multicore(config_);
                    status_banner_ = "HCs iniciados no CCX1 (127.0.0.1).";
                }
            }
        }
    } else {
        if (ui::tactical_button("Parar HCs", ImVec2(190.0f, 34.0f), false, true)) {
            user_stopped_hc_ = true;
            if (callbacks_.on_stop_session) {
                callbacks_.on_stop_session();
                status_banner_ = "HCs encerrados. Host devolvido a todos os nucleos.";
            }
        }
    }

    ImGui::SameLine(0.0f, 12.0f);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 5.0f);
    ImGui::Checkbox("Auto-Injetar", &auto_inject_enabled_);

    const std::string sess_txt = callbacks_.session_status_text ? callbacks_.session_status_text() : "";
    ImGui::TextColored(ui::kTextMuted, "%s", !sess_txt.empty() ? sess_txt.c_str() : status_banner_.c_str());

    if (ImGui::BeginTabBar("LauncherTabs")) {
        // ============================================================
        // TAB 1: PAINEL (PERFORMANCE TOTAL + MULTI-CORE HC)
        // ============================================================
        if (ImGui::BeginTabItem("Painel")) {
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ui::tactical_tab_fade_alpha(0));
            ImGui::Columns(2, "DashCols", false);

            // LEFT TOP: Performance & Frame Budget with Gradient Bars
            ImGui::BeginChild("LivePerfCard", ImVec2(0.0f, 275.0f), true);
            {
                ui::tactical_section_header("DESEMPENHO AO VIVO");
                if (client_online) {
                    const ImVec4 fps_col = (client_ft_.fps >= 54.0f)
                        ? ui::kAmberBright : ((client_ft_.fps >= 38.0f) ? ui::kWarnOrange : ui::kDangerRed);
                    ImGui::TextColored(fps_col, "FPS %.1f", client_ft_.fps);
                    ImGui::SameLine(0.0f, 16.0f);
                    ImGui::TextColored(ui::kTextPrimary, "Avg %.1f ms   |   p95 %.1f ms",
                                       client_ft_.avg_frame_time_ms, client_ft_.p95_frame_time_ms);

                    ImGui::Spacing();
                    const auto& fb = client_ft_.frame_budget;
                    const float total = std::max(1.0f, client_ft_.avg_frame_time_ms);
                    const float accounted = fb.scripts_ms + fb.job_wait_ms + fb.scene_draw_ms;
                    const float other = std::max(0.0f, client_ft_.avg_frame_time_ms - accounted);

                    auto draw_phase = [&](const char* name, float ms, float warn_ms, float crit_ms) {
                        char rbuf[32];
                        std::snprintf(rbuf, sizeof(rbuf), "%.2f ms", ms);
                        const int sev = (ms >= crit_ms) ? 2 : ((ms >= warn_ms) ? 1 : 0);
                        ui::tactical_gradient_bar(name, rbuf, ms / total, 20.0f, sev);
                    };
                    draw_phase("Scripts SQF", fb.scripts_ms, 6.0f, 10.0f);
                    draw_phase("JobWait / uSens", fb.job_wait_ms, 5.0f, 9.0f);
                    draw_phase("Scene Draw", fb.scene_draw_ms, 4.0f, 7.0f);
                    draw_phase("Motor / IA", other, 10.0f, 16.0f);

                    ImGui::Spacing();
                    ImGui::TextColored(ui::kTextMuted, "EntSimLOD Skip: %.0f%%   |   Workers: %u   |   uSens: %.2f ms",
                                       client_ft_.ent_sim_lod_skip_pct,
                                       client_ft_.jobmgr_workers_active,
                                       client_ft_.usens_wall_ms);
                } else {
                    ImGui::Spacing();
                    ImGui::TextColored(ui::kTextMuted, "Abra o Arma 3 pela Steam ou pelo botao acima.");
                    ImGui::TextColored(ui::kTextMuted, "A injecao e a ponte Multi-Core ativam automaticamente.");
                }
            }
            ImGui::EndChild();

            // LEFT BOTTOM: Master Performance Toggle
            ImGui::BeginChild("MasterCard", ImVec2(0.0f, 105.0f), true);
            {
                ui::tactical_section_header("MOTOR DE PERFORMANCE");
                bool master = config_.pod.enabled != 0;
                if (ImGui::Checkbox("Performance Total Ativa (EntSimLOD + uSens + Multi-Core HC)", &master)) {
                    config_.pod.enabled = master ? 1 : 0;
                    changed = true;
                }
                ImGui::TextColored(ui::kTextMuted, "Otimizacoes automaticas em tempo real — zero ajuste fino manual.");
            }
            ImGui::EndChild();

            ImGui::NextColumn();

            // RIGHT TOP: Multi-Core HC Universal
            ImGui::BeginChild("MultiCoreHcCard", ImVec2(0.0f, 186.0f), true);
            {
                ui::tactical_section_header("MULTI-CORE HC UNIVERSAL");

                const bool srv_on = client_online && (client_ft_.net_server_active != 0);
                const bool br_on  = client_online && (client_ft_.net_hc_bridge_unlocked != 0);
                const bool ccx_on = client_online && (client_ft_.ccx_host_isolated != 0);
                const unsigned hc_n = client_online ? static_cast<unsigned>(client_ft_.hc_connected_count) : 0u;
                const unsigned grp_n = client_online ? client_ft_.hc_groups_transferred : 0u;

                const char* mode_pill = "AGUARDANDO";
                bool mode_active = false;
                if (client_online) {
                    if (client_ft_.dual_route_mode == 2) {
                        mode_pill = "DEDICATED CCX1";
                        mode_active = true;
                    } else if (client_ft_.dual_route_mode == 1 || srv_on) {
                        mode_pill = "HOST + HC";
                        mode_active = true;
                    }
                }
                ui::tactical_pill(mode_pill, mode_active);
                ImGui::SameLine(0.0f, 6.0f);
                ui::tactical_pill(br_on ? "PONTE OK" : "PONTE OFF", br_on);
                ImGui::SameLine(0.0f, 6.0f);
                char grp_pill[40];
                std::snprintf(grp_pill, sizeof(grp_pill), "IAs NOS HCs: %u", grp_n);
                ui::tactical_pill(grp_pill, grp_n > 0);

                ImGui::Spacing();
                ImGui::TextColored(ui::kTextMuted, "HCs Conectados: ");
                ImGui::SameLine();
                ImGui::TextColored(hc_n > 0 ? ui::kAmberBright : ui::kTextPrimary, "%u / %u", hc_n, config_.pod.hc_count);
                ImGui::SameLine(200.0f);
                ImGui::TextColored(ui::kTextMuted, "Afinidade: ");
                ImGui::SameLine();
                static const UniversalAffinityPlan kHostPlan =
                    compute_universal_affinity_plan(detect_host_cpu_topology());
                const uint32_t total_t = (local_cpu_.logical_count > 0) ? local_cpu_.logical_count : client_cpu_.logical_count;
                char aff_buf[96];
                if (ccx_on && kHostPlan.isolation_supported) {
                    std::snprintf(aff_buf, sizeof(aff_buf), "%s | %s",
                                  kHostPlan.primary_label.c_str(),
                                  kHostPlan.secondary_label.c_str());
                } else {
                    std::snprintf(aff_buf, sizeof(aff_buf), "%uT Livre", total_t);
                }
                ImGui::TextColored(ccx_on ? ui::kAmberBright : ui::kTextMuted, "%s", aff_buf);

                ImGui::Spacing();
                bool auto_hc = config_.pod.auto_hc_enabled != 0;
                if (ImGui::Checkbox("Automacao Total (auto-unlock + auto-HC + transfer IA)", &auto_hc)) {
                    config_.pod.auto_hc_enabled = auto_hc ? 1 : 0;
                    user_stopped_hc_ = false;
                    changed = true;
                }
                bool iso_ccx = config_.pod.auto_ccx_isolate_hc != 0;
                if (ImGui::Checkbox("Isolar Host dos Workers HC/Dedicated automaticamente", &iso_ccx)) {
                    config_.pod.auto_ccx_isolate_hc = iso_ccx ? 1 : 0;
                    changed = true;
                }
                ImGui::SetNextItemWidth(160.0f);
                int hc_cnt = static_cast<int>(config_.pod.hc_count);
                if (ImGui::SliderInt("Workers HC", &hc_cnt, 1, 2)) {
                    config_.pod.hc_count = static_cast<uint32_t>(hc_cnt);
                    changed = true;
                }
            }
            ImGui::EndChild();

            // RIGHT BOTTOM: CPU Gradient Bars (adaptive to any CPU)
            ImGui::BeginChild("CpuCard", ImVec2(0.0f, 194.0f), true);
            {
                static const UniversalAffinityPlan kCpuBarPlan =
                    compute_universal_affinity_plan(detect_host_cpu_topology());
                const CpuSnapshot& cpu = (local_cpu_.logical_count > 0) ? local_cpu_ : client_cpu_;
                const uint32_t n = std::min(cpu.logical_count, kMaxLogicalCpus);
                char cpu_hdr[96];
                std::snprintf(cpu_hdr, sizeof(cpu_hdr), "PROCESSADOR  //  %.0f%% GLOBAL (%uT)", cpu.total_usage_pct, n);
                ui::tactical_section_header(cpu_hdr);

                if (n == 0u) {
                    ImGui::TextDisabled("Sem dados de CPU.");
                } else {
                    const uint32_t half = (n + 1u) / 2u;
                    ImGui::Columns(2, "InnerCpuCols", false);
                    ImGui::TextColored(ui::kTextMuted, "%s (T0-%u)", kCpuBarPlan.primary_label.c_str(), half - 1u);
                    for (uint32_t i = 0; i < half; ++i) {
                        char lbuf[16], rbuf[16];
                        std::snprintf(lbuf, sizeof(lbuf), "T%02u", i);
                        std::snprintf(rbuf, sizeof(rbuf), "%.0f%%", cpu.core_usage_pct[i]);
                        ui::tactical_gradient_bar(lbuf, rbuf, cpu.core_usage_pct[i] / 100.0f, 16.0f, usage_severity(cpu.core_usage_pct[i]));
                    }
                    ImGui::NextColumn();
                    ImGui::TextColored(ui::kTextMuted, "%s (T%u-%u)", kCpuBarPlan.secondary_label.c_str(), half, n - 1u);
                    for (uint32_t i = half; i < n; ++i) {
                        char lbuf[16], rbuf[16];
                        std::snprintf(lbuf, sizeof(lbuf), "T%02u", i);
                        std::snprintf(rbuf, sizeof(rbuf), "%.0f%%", cpu.core_usage_pct[i]);
                        ui::tactical_gradient_bar(lbuf, rbuf, cpu.core_usage_pct[i] / 100.0f, 16.0f, usage_severity(cpu.core_usage_pct[i]));
                    }
                    ImGui::Columns(1);
                }
            }
            ImGui::EndChild();

            ImGui::Columns(1);
            ImGui::PopStyleVar();
            ImGui::EndTabItem();
        }

        // ============================================================
        // TAB 2: SISTEMA & LOGS
        // ============================================================
        if (ImGui::BeginTabItem("Sistema & Logs")) {
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ui::tactical_tab_fade_alpha(1));
            ImGui::BeginChild("PathsCard", ImVec2(0.0f, 138.0f), true);
            {
                ui::tactical_section_header("INSTALACAO E REDE LOCAL");
                if (ImGui::InputText("Pasta do Arma 3", arma3_path_buf_, sizeof(arma3_path_buf_))) changed = true;
                int port = config_.pod.server_port;
                ImGui::SetNextItemWidth(160.0f);
                if (ImGui::InputInt("Porta LAN Loopback", &port)) {
                    config_.pod.server_port = static_cast<uint16_t>(std::clamp(port, 1024, 65000));
                    changed = true;
                }
                ImGui::SameLine(0.0f, 20.0f);
                if (ui::tactical_button("Salvar", ImVec2(120.0f, 26.0f), true)) {
                    save_and_publish();
                    status_banner_ = "Configuracoes salvas.";
                }
            }
            ImGui::EndChild();

            const auto lines = Logger::instance().recent_lines(60);
            ImGui::BeginChild("LauncherLogs", ImVec2(0, 0), true);
            {
                ui::tactical_section_header("LOGS DO SISTEMA");
                for (const auto& l : lines) {
                    ImGui::TextUnformatted(l.c_str());
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::End();

    if (changed) {
        save_and_publish();
    }
}

} // namespace a3perf
