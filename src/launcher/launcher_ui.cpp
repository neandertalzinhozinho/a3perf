#include "launcher_ui.hpp"

#include "a3perf/injector.hpp"
#include "a3perf/logger.hpp"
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
constexpr ImVec4 kGreenBright = ImVec4(0.10f, 0.90f, 0.44f, 1.00f);
constexpr ImVec4 kGreenMid    = ImVec4(0.08f, 0.64f, 0.31f, 1.00f);
constexpr ImVec4 kGreenSoft   = ImVec4(0.35f, 0.88f, 0.56f, 1.00f);
constexpr ImVec4 kAmber       = ImVec4(0.95f, 0.74f, 0.18f, 1.00f);
constexpr ImVec4 kRed         = ImVec4(0.95f, 0.28f, 0.26f, 1.00f);
constexpr ImVec4 kMuted       = ImVec4(0.52f, 0.62f, 0.56f, 1.00f);

ImVec4 usage_color(float pct) noexcept {
    if (pct >= 90.0f) return kRed;
    if (pct >= 75.0f) return kAmber;
    return kGreenBright;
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
        config_ = A3PerfConfig::from_preset(PresetId::Balanced);
        const auto cba = std::filesystem::path(config_.arma3_path) / "!Workshop" / "@CBA_A3";
        if (std::filesystem::exists(cba)) {
            config_.extra_mods = cba.string();
        }
        config_.save_to_file(config_path_);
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
}

void LauncherUI::shutdown() {
    if (callbacks_.on_stop_session) {
        callbacks_.on_stop_session();
    }
    ipc_.close();
}

void LauncherUI::save_and_publish() {
    config_.arma3_path = arma3_path_buf_;
    config_.extra_mods = extra_mods_buf_;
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
            } else if (cap_cnt > 0) {
                cloned_mod_count_ = cap_cnt;
            }
            if (updated) {
                config_.save_to_file(config_path_);
                char bmsg[160];
                std::snprintf(bmsg, sizeof(bmsg), "Auto-Clone: %u mods capturados do Arma 3.", cloned_mod_count_);
                status_banner_ = bmsg;
            }
        }
    }

    if (now - last_cpu_sample_ms_ >= 500) {
        last_cpu_sample_ms_ = now;
        cpu_telemetry_.sample(local_cpu_);
    }

    if (now - last_auto_inject_ms_ >= 1500) {
        last_auto_inject_ms_ = now;
        const auto pids = Injector::find_processes_by_name(L"arma3_x64.exe");
        detected_arma_pid_ = pids.empty() ? 0u : pids.front();

        if (auto_inject_enabled_ && detected_arma_pid_ != 0 &&
            !ipc_.is_client_alive(3000) && callbacks_.on_inject_running) {
            if (!Injector::is_module_loaded(detected_arma_pid_, L"a3perf_x64.dll")) {
                save_and_publish();
                status_banner_ = callbacks_.on_inject_running(config_);
            }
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

    // Header Bar
    ImGui::BeginChild("LauncherHeader", ImVec2(0.0f, 44.0f), true, ImGuiWindowFlags_NoScrollbar);
    {
        ImGui::TextColored(kGreenBright, "A3PERF");
        ImGui::SameLine();
        ImGui::TextColored(kMuted, "%s  //  Arma 3 Multi-Core Control", a3perf::kVersionDisplay);
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - 280.0f);
        ImGui::TextColored(client_online ? kGreenBright : kMuted,
                           "[%s]", client_online ? "DLL CONECTADA" : "AGUARDANDO ARMA 3");
        ImGui::SameLine();
        ImGui::TextColored(kMuted, " | Mods: %u", cloned_mod_count_);
    }
    ImGui::EndChild();

    // Primary Action Strip
    ImGui::PushStyleColor(ImGuiCol_Button, kGreenMid);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kGreenBright);
    char inject_lbl[80];
    if (detected_arma_pid_ != 0) {
        std::snprintf(inject_lbl, sizeof(inject_lbl), "Injetar no Arma 3 (PID %u)", detected_arma_pid_);
    } else {
        std::snprintf(inject_lbl, sizeof(inject_lbl), "Injetar no Arma 3");
    }
    if (ImGui::Button(inject_lbl, ImVec2(220.0f, 32.0f))) {
        save_and_publish();
        if (callbacks_.on_inject_running) {
            status_banner_ = callbacks_.on_inject_running(config_);
        }
    }
    ImGui::PopStyleColor(2);

    ImGui::SameLine();
    ImGui::Checkbox("Auto-Injetar", &auto_inject_enabled_);

    ImGui::SameLine(0.0f, 12.0f);
    const uint32_t desired_workers = (local_cpu_.logical_count > 2u)
        ? std::min<uint32_t>(local_cpu_.logical_count - 1u, 15u) : 5u;
    const bool needs_12t_relaunch = client_online &&
        (client_ft_.jobmgr_workers_active > 0u) &&
        (client_ft_.jobmgr_workers_active < desired_workers);
    ImGui::PushStyleColor(ImGuiCol_Button, needs_12t_relaunch
        ? ImVec4(0.72f, 0.42f, 0.04f, 1.0f)
        : ImVec4(0.09f, 0.48f, 0.25f, 1.0f));
    char launch_lbl[64];
    if (needs_12t_relaunch) {
        std::snprintf(launch_lbl, sizeof(launch_lbl), "Relancar %uT (Mods)", local_cpu_.logical_count);
    } else {
        std::snprintf(launch_lbl, sizeof(launch_lbl), "Iniciar Arma 3 (%uT)", local_cpu_.logical_count);
    }
    if (ImGui::Button(launch_lbl, ImVec2(170.0f, 32.0f))) {
        save_and_publish();
        if (callbacks_.on_launch_single) {
            callbacks_.on_launch_single(config_);
            char bb[160];
            std::snprintf(bb, sizeof(bb), "Arma 3 iniciado multi-thread (-enableHT -cpuCount=%u -exThreads=7 -hugePages).", local_cpu_.logical_count);
            status_banner_ = bb;
        }
    }
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 8.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.07f, 0.34f, 0.18f, 1.0f));
    if (ImGui::Button("Conectar HCs", ImVec2(125.0f, 32.0f))) {
        save_and_publish();
        if (callbacks_.on_launch_multicore) {
            callbacks_.on_launch_multicore(config_);
            status_banner_ = "HCs conectados no Host LAN (127.0.0.1).";
        }
    }
    ImGui::PopStyleColor();

    ImGui::SameLine();
    ImGui::BeginDisabled(!session_running);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.48f, 0.12f, 0.12f, 1.0f));
    if (ImGui::Button("Parar HCs", ImVec2(95.0f, 32.0f))) {
        if (callbacks_.on_stop_session) {
            callbacks_.on_stop_session();
            status_banner_ = "HCs encerrados com seguranca.";
        }
    }
    ImGui::PopStyleColor();
    ImGui::EndDisabled();

    ImGui::SameLine();
    const auto b_phase = static_cast<BenchmarkPhase>(client_ft_.benchmark_phase);
    const bool b_running = client_online &&
        (b_phase == BenchmarkPhase::BaselineOff || b_phase == BenchmarkPhase::ActiveOn);
    ImGui::BeginDisabled(!client_online || b_running);
    if (ImGui::Button("Benchmark A/B (30s)", ImVec2(160.0f, 32.0f))) {
        config_.pod.benchmark_request_id += 1u;
        if (config_.pod.benchmark_request_id == 0u) config_.pod.benchmark_request_id = 1u;
        changed = true;
        status_banner_ = "Benchmark A/B disparado no Arma 3.";
    }
    ImGui::EndDisabled();

    // Compact Status Line
    const std::string sess_txt = callbacks_.session_status_text ? callbacks_.session_status_text() : "";
    ImGui::TextColored(kMuted, "%s", !sess_txt.empty() ? sess_txt.c_str() : status_banner_.c_str());

    if (ImGui::BeginTabBar("LauncherTabs")) {
        // ============================================================
        // TAB 1: PAINEL (2-COLUMN EXECUTIVE DASHBOARD)
        // ============================================================
        if (ImGui::BeginTabItem("Painel")) {
            ImGui::Columns(2, "DashCols", false);

            // Left Column: Live KPIs + Frame Budget + Presets
            ImGui::BeginChild("LivePerfCard", ImVec2(0.0f, 220.0f), true);
            {
                ImGui::TextColored(kGreenBright, "DESEMPENHO AO VIVO");
                ImGui::Separator();
                if (client_online) {
                    const ImVec4 fps_col = (client_ft_.fps >= config_.pod.target_fps * 0.92f)
                        ? kGreenBright : ((client_ft_.fps >= 40.0f) ? kAmber : kRed);
                    ImGui::TextColored(fps_col, "FPS: %.1f", client_ft_.fps);
                    ImGui::SameLine(0.0f, 16.0f);
                    ImGui::Text("Avg: %.1f ms  |  p95: %.1f ms  |  RV4 [0x%02X]",
                                client_ft_.avg_frame_time_ms, client_ft_.p95_frame_time_ms,
                                static_cast<unsigned>(client_ft_.rv4_hooks_active));

                    ImGui::Spacing();
                    const auto& fb = client_ft_.frame_budget;
                    const float total = std::max(1.0f, client_ft_.avg_frame_time_ms);
                    const float accounted = fb.scripts_ms + fb.job_wait_ms + fb.scene_draw_ms;
                    const float other = std::max(0.0f, client_ft_.avg_frame_time_ms - accounted);

                    auto draw_bar = [&](const char* name, float ms, float warn_ms) {
                        char lbl[64];
                        std::snprintf(lbl, sizeof(lbl), "%-16s %5.2f ms", name, ms);
                        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, (ms >= warn_ms) ? kAmber : kGreenMid);
                        ImGui::ProgressBar(std::clamp(ms / total, 0.0f, 1.0f), ImVec2(-1.0f, 18.0f), lbl);
                        ImGui::PopStyleColor();
                    };
                    draw_bar("Scripts SQF", fb.scripts_ms, 6.0f);
                    draw_bar("JobWait / uSens", fb.job_wait_ms, 5.0f);
                    draw_bar("Scene Draw", fb.scene_draw_ms, 4.0f);
                    draw_bar("Motor / IA", other, 10.0f);

                    const bool workers_ok = (client_ft_.jobmgr_workers_active >= desired_workers);
                    ImGui::TextColored(workers_ok ? kGreenBright : kAmber,
                                       "enfWorkShort no boot (leitura): %u/%u esperados p/ %uT | uSens: %.2fms | RPT: %u/f",
                                       client_ft_.jobmgr_workers_active, desired_workers, local_cpu_.logical_count,
                                       client_ft_.usens_wall_ms, client_ft_.rpt_async_writes);
                    if (!workers_ok) {
                        ImGui::TextDisabled("Abaixo do esperado: inicie pelo botao multi-thread acima (flags aplicadas no boot).");
                    }
                } else {
                    ImGui::TextDisabled("Abra o Arma 3 pela Steam (sem BattlEye) para ver a telemetria ao vivo.");
                }
            }
            ImGui::EndChild();

            ImGui::BeginChild("PresetsCard", ImVec2(0.0f, 130.0f), true);
            {
                ImGui::TextColored(kGreenBright, "PRESETS RAPIDOS");
                ImGui::Separator();
                const struct { const char* label; PresetId id; } presets[] = {
                    {"Max FPS", PresetId::MaxFps},
                    {"Balanceado", PresetId::Balanced},
                    {"Fidelidade", PresetId::Fidelity},
                    {"Multi-Core HC", PresetId::MultiCoreHC},
                };
                for (int i = 0; i < 4; ++i) {
                    if (i > 0 && i != 2) ImGui::SameLine();
                    const bool active = (config_.pod.preset == static_cast<uint8_t>(presets[i].id));
                    if (active) ImGui::PushStyleColor(ImGuiCol_Button, kGreenMid);
                    if (ImGui::Button(presets[i].label, ImVec2(145.0f, 28.0f))) {
                        config_.apply_preset(presets[i].id);
                        changed = true;
                    }
                    if (active) ImGui::PopStyleColor();
                }

                if (b_running) {
                    ImGui::TextColored(kAmber, "Benchmark A/B: %s (%.1fs)",
                        (b_phase == BenchmarkPhase::BaselineOff) ? "1/2 STOCK OFF" : "2/2 A3PERF ON",
                        client_ft_.bench_phase_remaining_s);
                } else if (client_online && b_phase == BenchmarkPhase::Completed && client_ft_.bench_off_avg_fps > 0.1f) {
                    const float d_fps = client_ft_.bench_on_avg_fps - client_ft_.bench_off_avg_fps;
                    const float d_pct = (d_fps / client_ft_.bench_off_avg_fps) * 100.0f;
                    ImGui::TextColored(d_fps >= 0.0f ? kGreenBright : kRed,
                        "A/B: OFF %.1f -> ON %.1f FPS (%+.1f / %+.1f%%)",
                        client_ft_.bench_off_avg_fps, client_ft_.bench_on_avg_fps, d_fps, d_pct);
                }
            }
            ImGui::EndChild();

            ImGui::NextColumn();

            // Right Column: 12-Thread CPU Distribution + HC Cluster
            ImGui::BeginChild("CpuCard", ImVec2(0.0f, 250.0f), true);
            {
                const CpuSnapshot& cpu = (local_cpu_.logical_count > 0) ? local_cpu_ : client_cpu_;
                const uint32_t n = std::min(cpu.logical_count, kMaxLogicalCpus);
                ImGui::TextColored(kGreenBright, "USO DA CPU  //  %.1f%% GLOBAL (%uT)", cpu.total_usage_pct, n);
                ImGui::Separator();

                if (n == 0u) {
                    ImGui::TextDisabled("Sem dados de CPU.");
                } else {
                    const uint32_t half = (n + 1u) / 2u;
                    ImGui::Columns(2, "InnerCpuCols", false);
                    ImGui::TextColored(kGreenSoft, "Threads logicos 0-%u", half - 1u);
                    for (uint32_t i = 0; i < half; ++i) {
                        char buf[24];
                        std::snprintf(buf, sizeof(buf), "T%02u %4.0f%%", i, cpu.core_usage_pct[i]);
                        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, usage_color(cpu.core_usage_pct[i]));
                        ImGui::ProgressBar(cpu.core_usage_pct[i] / 100.0f, ImVec2(-1.0f, 18.0f), buf);
                        ImGui::PopStyleColor();
                    }
                    ImGui::NextColumn();
                    ImGui::TextColored(kGreenSoft, "Threads logicos %u-%u", half, n - 1u);
                    for (uint32_t i = half; i < n; ++i) {
                        char buf[24];
                        std::snprintf(buf, sizeof(buf), "T%02u %4.0f%%", i, cpu.core_usage_pct[i]);
                        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, usage_color(cpu.core_usage_pct[i]));
                        ImGui::ProgressBar(cpu.core_usage_pct[i] / 100.0f, ImVec2(-1.0f, 18.0f), buf);
                        ImGui::PopStyleColor();
                    }
                    ImGui::Columns(1);
                }
            }
            ImGui::EndChild();

            ImGui::BeginChild("HcCard", ImVec2(0.0f, 100.0f), true);
            {
                ImGui::TextColored(kGreenBright, "CLUSTER MULTI-CORE HC (IPC)");
                ImGui::Separator();
                SharedServerSlot srv{};
                SharedHcSlot hcs[kMaxHeadlessClients]{};
                if (ipc_.is_open()) {
                    ipc_.read_cluster(srv, hcs);
                }
                ImGui::Text("Host/Server: %s  |  Grupos IA: %u  |  Transferidos: %u",
                            srv.active ? "ATIVO" : "Inativo", srv.total_ai_groups, srv.transferred_groups);
                ImGui::TextColored(kMuted, "HC #1: %s (PID=%u, %u grp)   |   HC #2: %s (PID=%u, %u grp)",
                                   hcs[0].active ? "ON" : "OFF", hcs[0].pid, hcs[0].local_groups,
                                   hcs[1].active ? "ON" : "OFF", hcs[1].pid, hcs[1].local_groups);
            }
            ImGui::EndChild();

            ImGui::Columns(1);
            ImGui::EndTabItem();
        }

        // ============================================================
        // TAB 2: MOTOR RV4 & CPU
        // ============================================================
        if (ImGui::BeginTabItem("Motor RV4 & CPU")) {
            ImGui::Columns(2, "CfgCols", false);

            ImGui::BeginChild("CfgLeft", ImVec2(0.0f, 340.0f), true);
            {
                ImGui::TextColored(kGreenBright, "BRIDGE NATIVA RV4");
                ImGui::Separator();
                bool master = config_.pod.enabled != 0;
                if (ImGui::Checkbox("Ativar Motor A3Perf", &master)) {
                    config_.pod.enabled = master ? 1 : 0;
                    changed = true;
                }
                if (ImGui::SliderFloat("FPS Alvo", &config_.pod.target_fps, 30.0f, 120.0f, "%.0f FPS")) {
                    config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                ImGui::Spacing();
                bool usens_on = config_.pod.usens_bridge_enabled != 0;
                if (ImGui::Checkbox("Bridge uSens + AI Plan", &usens_on)) {
                    config_.pod.usens_bridge_enabled = usens_on ? 1 : 0;
                    config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                if (ImGui::SliderFloat("Budget uSens (ms)", &config_.pod.usens_budget_ms, 0.5f, 7.0f, "%.2f ms")) {
                    config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                if (ImGui::SliderFloat("Budget AI Plan (ms)", &config_.pod.ai_plan_budget_ms, 0.5f, 6.0f, "%.2f ms")) {
                    config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                ImGui::Spacing();
                bool sqf_lim = config_.pod.sqf_sched_limiter_enabled != 0;
                if (ImGui::Checkbox("Limitar budget de scripts spawned", &sqf_lim)) {
                    config_.pod.sqf_sched_limiter_enabled = sqf_lim ? 1 : 0;
                    config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                if (ImGui::SliderFloat("Budget spawn (ms)", &config_.pod.sqf_sched_budget_ms, 0.5f, 6.0f, "%.1f ms")) {
                    config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                bool rpt_on = config_.pod.async_rpt_enabled != 0;
                if (ImGui::Checkbox("Offload assincrono .rpt (worker dedicado)", &rpt_on)) {
                    config_.pod.async_rpt_enabled = rpt_on ? 1 : 0;
                    config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
            }
            ImGui::EndChild();

            ImGui::NextColumn();

            ImGui::BeginChild("CfgRight", ImVec2(0.0f, 340.0f), true);
            {
                ImGui::TextColored(kGreenBright, "MOTOR, VISUAL & HCs");
                ImGui::Separator();
                bool jm_on = config_.pod.jobmgr_unlock_enabled != 0;
                if (ImGui::Checkbox("Ler contadores do GJobManager (telemetria)", &jm_on)) {
                    config_.pod.jobmgr_unlock_enabled = jm_on ? 1 : 0;
                    changed = true;
                }
                ImGui::TextDisabled("Workers extras vem das flags de boot (-cpuCount), nao desta opcao.");
                bool ws_on = config_.pod.work_stealing_chunks_enabled != 0;
                if (ImGui::Checkbox("Chunks finos no cSim (via GetWorkerCount, se suportado)", &ws_on)) {
                    config_.pod.work_stealing_chunks_enabled = ws_on ? 1 : 0;
                    changed = true;
                }
                bool aff_on = config_.pod.thread_affinity_tuning != 0;
                if (ImGui::Checkbox("Fixar afinidade (T0 + workers nos cores livres)", &aff_on)) {
                    config_.pod.thread_affinity_tuning = aff_on ? 1 : 0;
                    config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                bool ccx1_iso = config_.pod.ccx1_isolate_secondary != 0;
                if (ImGui::Checkbox("Isolar threads secundarias no 2o bloco (0xFC0, opt-in)", &ccx1_iso)) {
                    config_.pod.ccx1_isolate_secondary = ccx1_iso ? 1 : 0;
                    config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                ImGui::Spacing();
                bool sim_lod = config_.pod.engine_sim_lod_enabled != 0;
                if (ImGui::Checkbox("LOD adaptativo de entidades", &sim_lod)) {
                    config_.pod.engine_sim_lod_enabled = sim_lod ? 1 : 0;
                    config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                bool eng_cull = config_.pod.engine_culling_enabled != 0;
                if (ImGui::Checkbox("Culling Visual de Celulas", &eng_cull)) {
                    config_.pod.engine_culling_enabled = eng_cull ? 1 : 0;
                    config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                bool shd_cull = config_.pod.engine_shadow_cull_enabled != 0;
                if (ImGui::Checkbox("Culling de Sombras Distantes", &shd_cull)) {
                    config_.pod.engine_shadow_cull_enabled = shd_cull ? 1 : 0;
                    config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                    changed = true;
                }
                ImGui::Spacing();
                int hc_cnt = static_cast<int>(config_.pod.hc_count);
                if (ImGui::SliderInt("Qtd HCs Locais", &hc_cnt, 0, 2)) {
                    config_.pod.hc_count = static_cast<uint32_t>(hc_cnt);
                    changed = true;
                }
                if (ImGui::SliderFloat("Intervalo Rebalance HC (s)", &config_.pod.hc_rebalance_interval_sec, 2.0f, 20.0f, "%.1f s")) {
                    changed = true;
                }
            }
            ImGui::EndChild();

            ImGui::Columns(1);
            ImGui::EndTabItem();
        }

        // ============================================================
        // TAB 3: CAMINHOS & MODS
        // ============================================================
        if (ImGui::BeginTabItem("Caminhos & Mods")) {
            ImGui::BeginChild("PathsCard", ImVec2(0.0f, 220.0f), true);
            {
                ImGui::TextColored(kGreenBright, "CONFIGURACAO DE INSTALACAO");
                ImGui::Separator();
                if (ImGui::InputText("Pasta do Arma 3", arma3_path_buf_, sizeof(arma3_path_buf_))) changed = true;
                if (ImGui::InputText("Mods Auto-Clonados", extra_mods_buf_, sizeof(extra_mods_buf_))) changed = true;
                if (ImGui::InputText("Missao Auto-Load", mission_pbo_buf_, sizeof(mission_pbo_buf_))) changed = true;
                int port = config_.pod.server_port;
                if (ImGui::InputInt("Porta Host LAN", &port)) {
                    config_.pod.server_port = static_cast<uint16_t>(std::clamp(port, 1024, 65000));
                    changed = true;
                }
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Button, kGreenMid);
                if (ImGui::Button("Salvar Configuracoes", ImVec2(190.0f, 30.0f))) {
                    save_and_publish();
                    status_banner_ = "Configuracoes salvas e sincronizadas via IPC.";
                }
                ImGui::PopStyleColor();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        // ============================================================
        // TAB 4: LOGS
        // ============================================================
        if (ImGui::BeginTabItem("Logs")) {
            const auto lines = Logger::instance().recent_lines(80);
            ImGui::BeginChild("LauncherLogs", ImVec2(0, 0), true);
            for (const auto& l : lines) {
                ImGui::TextUnformatted(l.c_str());
            }
            ImGui::EndChild();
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
