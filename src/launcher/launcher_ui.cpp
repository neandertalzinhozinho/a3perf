#include "launcher_ui.hpp"

#include "a3perf/injector.hpp"
#include "a3perf/logger.hpp"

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
        // Auto-detect @CBA_A3 if present in Arma 3 Workshop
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

        // Pull config updates made inside the in-game ImGui Overlay
        SharedConfigPod incoming{};
        if (ipc_.read_config(incoming, last_cfg_seq_)) {
            config_.pod = incoming;
            config_.save_to_file(config_path_);
        }

        ipc_.read_telemetry(client_ft_, client_cpu_, last_tel_seq_);

        // v0.6.0 Auto-Clone: sync live Arma 3 -mod=... list captured by injected DLL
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
                char bmsg[192];
                std::snprintf(bmsg, sizeof(bmsg),
                              "Auto-Clone: %u mod(s) capturados do Arma 3! Prontos para Multi-Core HC (1-Clique).",
                              cloned_mod_count_);
                status_banner_ = bmsg;
            }
        }
    }

    if (now - last_cpu_sample_ms_ >= 500) {
        last_cpu_sample_ms_ = now;
        cpu_telemetry_.sample(local_cpu_);
    }

    // Auto-detect running arma3_x64.exe (launched from Steam/Arma3 Launcher with any mod preset!)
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

    // Header
    ImGui::TextColored(ImVec4(0.95f, 0.67f, 0.20f, 1.0f), "A3PERF v0.9.0-PROBE CLEAN CORE & RV4 FRAME BUDGET");
    ImGui::SameLine(ImGui::GetWindowWidth() - 420.0f);
    ImGui::TextColored(client_online ? ImVec4(0.30f, 0.90f, 0.45f, 1.0f) : ImVec4(0.75f, 0.75f, 0.75f, 1.0f),
                       "Arma 3 DLL: %s", client_online ? "CONECTADA" : "Aguardando jogo");
    ImGui::SameLine();
    ImGui::Text(" | Mods: %u | %s", cloned_mod_count_, preset_to_string(static_cast<PresetId>(config_.pod.preset)));
    ImGui::Separator();

    // Primary Action Strip: External DLL Injector (works with ANY Arma 3 Launcher mod preset!)
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.46f, 0.72f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.58f, 0.88f, 1.0f));
    char inject_lbl[96];
    if (detected_arma_pid_ != 0) {
        std::snprintf(inject_lbl, sizeof(inject_lbl), "Injetar no Arma 3 Aberto (PID %u)", detected_arma_pid_);
    } else {
        std::snprintf(inject_lbl, sizeof(inject_lbl), "Injetar no Arma 3 Aberto (Aguardando...)");
    }
    if (ImGui::Button(inject_lbl, ImVec2(310.0f, 36.0f))) {
        save_and_publish();
        if (callbacks_.on_inject_running) {
            status_banner_ = callbacks_.on_inject_running(config_);
        }
    }
    ImGui::PopStyleColor(2);

    ImGui::SameLine();
    ImGui::Checkbox("Auto-Injetar ao abrir Arma 3", &auto_inject_enabled_);

    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.48f, 0.24f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.62f, 0.32f, 1.0f));
    if (ImGui::Button("Conectar HCs no Host LAN", ImVec2(200.0f, 36.0f))) {
        save_and_publish();
        if (callbacks_.on_launch_multicore) {
            callbacks_.on_launch_multicore(config_);
            status_banner_ = "HCs conectados no seu Host LAN (127.0.0.1) no CCX1 (T8-T11) com seus mods clonados!";
        }
    }
    ImGui::PopStyleColor(2);

    ImGui::SameLine();
    ImGui::BeginDisabled(!session_running);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.58f, 0.18f, 0.18f, 1.0f));
    if (ImGui::Button("Parar HCs", ImVec2(100.0f, 36.0f))) {
        if (callbacks_.on_stop_session) {
            callbacks_.on_stop_session();
            status_banner_ = "Sessao local encerrada com seguranca.";
        }
    }
    ImGui::PopStyleColor();
    ImGui::EndDisabled();

    if (callbacks_.session_status_text) {
        const std::string st = callbacks_.session_status_text();
        if (!st.empty()) {
            ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f), "Status: %s", st.c_str());
        } else {
            ImGui::TextDisabled("Status: %s", status_banner_.c_str());
        }
    } else {
        ImGui::TextDisabled("Status: %s", status_banner_.c_str());
    }
    ImGui::Separator();

    bool changed = false;

    // Presets
    ImGui::Text("Presets Rapidos:");
    ImGui::SameLine();
    const struct { const char* label; PresetId id; } presets[] = {
        {"Max FPS", PresetId::MaxFps},
        {"Balanceado", PresetId::Balanced},
        {"Fidelidade", PresetId::Fidelity},
        {"Multi-Core HC", PresetId::MultiCoreHC},
    };
    for (int i = 0; i < 4; ++i) {
        if (i > 0) ImGui::SameLine();
        const bool active = (config_.pod.preset == static_cast<uint8_t>(presets[i].id));
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.56f, 0.14f, 1.0f));
        if (ImGui::Button(presets[i].label, ImVec2(120.0f, 26.0f))) {
            config_.apply_preset(presets[i].id);
            changed = true;
        }
        if (active) ImGui::PopStyleColor();
    }

    ImGui::SameLine();
    const auto b_phase = static_cast<BenchmarkPhase>(client_ft_.benchmark_phase);
    const bool b_running = client_online &&
        (b_phase == BenchmarkPhase::BaselineOff || b_phase == BenchmarkPhase::ActiveOn);
    ImGui::BeginDisabled(!client_online || b_running);
    if (ImGui::Button("Benchmark A/B (30s)", ImVec2(165.0f, 26.0f))) {
        config_.pod.benchmark_request_id += 1u;
        if (config_.pod.benchmark_request_id == 0u) config_.pod.benchmark_request_id = 1u;
        changed = true;
        status_banner_ = "Benchmark A/B (15s OFF -> 15s ON) disparado no Arma 3!";
    }
    ImGui::EndDisabled();

    if (b_running) {
        ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.25f, 1.0f),
            "Benchmark A/B ativo no jogo: %s (%.1fs restantes)",
            (b_phase == BenchmarkPhase::BaselineOff) ? "Fase 1/2 STOCK OFF" : "Fase 2/2 A3PERF ON",
            client_ft_.bench_phase_remaining_s);
    } else if (client_online && b_phase == BenchmarkPhase::Completed && client_ft_.bench_off_avg_fps > 0.1f) {
        const float d_fps = client_ft_.bench_on_avg_fps - client_ft_.bench_off_avg_fps;
        const float d_pct = (d_fps / client_ft_.bench_off_avg_fps) * 100.0f;
        ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.50f, 1.0f),
            "Resultado A/B: OFF=%.1f FPS (p95 %.1fms) -> ON=%.1f FPS (p95 %.1fms) | Ganho: %+.1f FPS (%+.1f%%)",
            client_ft_.bench_off_avg_fps, client_ft_.bench_off_p95_ms,
            client_ft_.bench_on_avg_fps, client_ft_.bench_on_p95_ms,
            d_fps, d_pct);
    }
    ImGui::Separator();

    if (ImGui::BeginTabBar("LauncherTabs")) {
        if (ImGui::BeginTabItem("Configuracoes & Hooks RV4")) {
            bool master = config_.pod.enabled != 0;
            if (ImGui::Checkbox("Ativar Otimizacao A3Perf", &master)) {
                config_.pod.enabled = master ? 1 : 0;
                changed = true;
            }
            ImGui::SameLine();
            bool ccx1_iso = config_.pod.ccx1_isolate_secondary != 0;
            if (ImGui::Checkbox("Isolar Secundarias no CCX1 (T6-T11)", &ccx1_iso)) {
                config_.pod.ccx1_isolate_secondary = ccx1_iso ? 1 : 0;
                config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            ImGui::SameLine();
            bool pin_ccx0 = config_.pod.pin_client_to_ccx0 != 0;
            if (ImGui::Checkbox("Fixar Cliente CCX0 (Modo HC)", &pin_ccx0)) {
                config_.pod.pin_client_to_ccx0 = pin_ccx0 ? 1 : 0;
                changed = true;
            }

            if (ImGui::SliderFloat("FPS Alvo (60 FPS)", &config_.pod.target_fps, 30.0f, 120.0f, "%.0f FPS")) {
                config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }

            ImGui::SeparatorText("Hooks Nativos RV4 v0.6 (Culling Visual, LOD & SQF Scheduler)");
            bool sqf_lim = config_.pod.sqf_sched_limiter_enabled != 0;
            if (ImGui::Checkbox("Limitador de Budget do Scheduler SQF (+0x373E20, reduz stutters spawn)", &sqf_lim)) {
                config_.pod.sqf_sched_limiter_enabled = sqf_lim ? 1 : 0;
                config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Budget Maximo SQF Scheduled (ms/frame)", &config_.pod.sqf_sched_budget_ms, 0.5f, 6.0f, "%.1f ms")) {
                config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            bool vhc_on = config_.pod.virtual_hc_enabled != 0;
            if (ImGui::Checkbox("Virtual HC Embutido em cSim::DoWork (+0x1388740 - 100% Universal)", &vhc_on)) {
                config_.pod.virtual_hc_enabled = vhc_on ? 1 : 0;
                config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            ImGui::SameLine();
            bool rpt_on = config_.pod.async_rpt_enabled != 0;
            if (ImGui::Checkbox("Offload Assincrono .rpt (CCX1)", &rpt_on)) {
                config_.pod.async_rpt_enabled = rpt_on ? 1 : 0;
                config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Raio Full-Rate Virtual HC (m)", &config_.pod.virtual_hc_near_dist_m, 80.0f, 1000.0f, "%.0f m")) {
                config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            bool eng_cull = config_.pod.engine_culling_enabled != 0;
            if (ImGui::Checkbox("Culling Visual de Celulas (mantem 100% simulado)", &eng_cull)) {
                config_.pod.engine_culling_enabled = eng_cull ? 1 : 0;
                config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            ImGui::SameLine();
            bool shd_cull = config_.pod.engine_shadow_cull_enabled != 0;
            if (ImGui::Checkbox("Culling de Sombras Distantes", &shd_cull)) {
                config_.pod.engine_shadow_cull_enabled = shd_cull ? 1 : 0;
                config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            bool sim_lod = config_.pod.engine_sim_lod_enabled != 0;
            if (ImGui::Checkbox("LOD Adaptativo de Entidades & Escudo Anti-Bombardeio", &sim_lod)) {
                config_.pod.engine_sim_lod_enabled = sim_lod ? 1 : 0;
                config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Raio Seguro Minimo Visual (m)", &config_.pod.culling_min_safe_dist_m, 80.0f, 500.0f, "%.0f m")) {
                config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Distancia Maxima de Objetos (m)", &config_.pod.culling_max_dist_m, 450.0f, 3000.0f, "%.0f m")) {
                config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Distancia Maxima de Sombras (m)", &config_.pod.engine_shadow_max_dist_m, 80.0f, 450.0f, "%.0f m")) {
                config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }
            if (ImGui::SliderFloat("Raio Full-Rate 1/1 Sim/Audio (m)", &config_.pod.engine_near_full_sim_dist_m, 80.0f, 600.0f, "%.0f m")) {
                config_.pod.preset = static_cast<uint8_t>(PresetId::Custom);
                changed = true;
            }

            ImGui::SeparatorText("Headless Clients Locais (Ryzen 5 4600G CCX1: Threads 6-11)");
            int hc_cnt = static_cast<int>(config_.pod.hc_count);
            if (ImGui::SliderInt("Numero de HCs Locais", &hc_cnt, 0, 2)) {
                config_.pod.hc_count = static_cast<uint32_t>(hc_cnt);
                changed = true;
            }
            if (ImGui::SliderFloat("Intervalo Rebalanceamento HC (s)", &config_.pod.hc_rebalance_interval_sec, 2.0f, 20.0f, "%.1f s")) {
                changed = true;
            }
            if (ImGui::SliderFloat("FPS Minimo HC (gatilho de migracao)", &config_.pod.hc_min_fps_threshold, 15.0f, 45.0f, "%.0f FPS")) {
                changed = true;
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Telemetria 12 Threads & Cluster HC")) {
            if (client_online) {
                ImGui::Text("Jogo Ativo [%s] | FPS: %.1f | Frame Avg: %.2f ms (p95: %.2f ms) | Hooks RV4: 0x%X",
                            role_to_string(client_ft_.role),
                            client_ft_.fps, client_ft_.avg_frame_time_ms, client_ft_.p95_frame_time_ms,
                            static_cast<unsigned>(client_ft_.rv4_hooks_active));
                ImGui::Text("Celulas Render: %u (Culled: %u) | Entidades: %u (Throt: %u, Stride: %ux) | ObjCut: %.0fm%s",
                            client_ft_.cells_rendered, client_ft_.cells_culled,
                            client_ft_.entities_updated, client_ft_.entities_throttled,
                            static_cast<unsigned>(client_ft_.active_sim_stride),
                            client_ft_.adaptive_obj_dist_m,
                            client_ft_.no_gain_rollback ? " [Rollback SQF]" : "");
                ImGui::Text("SQF VM MainThread: %.2f ms (Sched: %.2f | Unsched: %.2f) | Pico: %.2f ms | Calls: %u | Clamps: %u",
                            client_ft_.sqf_ms_per_frame,
                            client_ft_.sqf_sched_ms_per_frame,
                            client_ft_.sqf_unsched_ms_per_frame,
                            client_ft_.sqf_peak_block_ms,
                            client_ft_.sqf_calls_per_frame,
                            client_ft_.sqf_sched_clamps_per_frame);
                ImGui::Text("Virtual HC (cSim): Paralelo=%u | MainThread Deferred=%u (Throt=%u) | Async RPT=%u/f",
                            client_ft_.vhc_parallel_sim,
                            client_ft_.vhc_deferred_kept,
                            client_ft_.vhc_deferred_throttled,
                            client_ft_.rpt_async_writes);
                if (client_ft_.frame_budget.probe_mask != 0) {
                    const auto& fb = client_ft_.frame_budget;
                    const float accounted = fb.scripts_ms + fb.sim_ai_ms + fb.par_sim_ms + fb.sensor_main_ms + fb.scene_draw_ms;
                    const float other = (client_ft_.avg_frame_time_ms > accounted) ? (client_ft_.avg_frame_time_ms - accounted) : 0.0f;
                    ImGui::TextColored(ImVec4(0.40f, 0.92f, 1.0f, 1.0f),
                        "RV4 Budget [0x%02X]: Scripts=%.2f | SimAI=%.2f | ParSim=%.2f (Wait=%.2f) | SensorMain=%.2f | SceneDraw=%.2f | Other=%.2f ms",
                        static_cast<unsigned>(fb.probe_mask),
                        fb.scripts_ms, fb.sim_ai_ms, fb.par_sim_ms, fb.job_wait_ms,
                        fb.sensor_main_ms, fb.scene_draw_ms, other);
                }
                if (client_ft_.eachframe_top_count > 0) {
                    ImGui::SeparatorText("Top EachFrame Handlers (Thread 0)");
                    for (uint32_t i = 0; i < client_ft_.eachframe_top_count && i < kMaxEachFrameHandlers; ++i) {
                        const auto& e = client_ft_.eachframe_top[i];
                        ImGui::Text("#%d | %.2fms (pk %.1f) | 1/%u | sk=%u/s%s | %s",
                                    e.handler_id, e.avg_ms_per_frame, e.peak_ms,
                                    static_cast<unsigned>(e.effective_divisor),
                                    e.skipped_per_sec,
                                    e.whitelisted ? " [WL]" : "",
                                    e.source);
                    }
                }
                if (client_ft_.sqf_offender_count > 0) {
                    ImGui::SeparatorText("Top 5 SQF Offenders (Thread 0)");
                    for (uint32_t i = 0; i < client_ft_.sqf_offender_count && i < kMaxSqfOffenders; ++i) {
                        const auto& o = client_ft_.sqf_offenders[i];
                        ImGui::Text("#%u [%-5s] %6.1f ms/s (pk %4.1fms, %3u/s)  %s",
                                    i + 1, o.is_scheduled ? "SCHED" : "UNSCH",
                                    o.total_ms_per_sec, o.peak_ms, o.calls_per_sec, o.label);
                    }
                }
            } else {
                ImGui::TextDisabled("Jogo offline - exibindo telemetria local da CPU.");
            }
            ImGui::Separator();

            const CpuSnapshot& cpu = (local_cpu_.logical_count > 0) ? local_cpu_ : client_cpu_;
            const uint32_t n = std::min(cpu.logical_count, kMaxLogicalCpus);
            ImGui::Text("Uso Global da CPU: %.1f%% (%u threads logicos)", cpu.total_usage_pct, n);

            ImGui::Columns(2, "CcxCols", true);
            ImGui::TextColored(ImVec4(0.4f, 0.85f, 1.0f, 1.0f), "CCX0 (Threads 0-5: Cliente)");
            for (uint32_t i = 0; i < std::min(6u, n); ++i) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "T%02u: %5.1f%%", i, cpu.core_usage_pct[i]);
                ImGui::ProgressBar(cpu.core_usage_pct[i] / 100.0f, ImVec2(-1.0f, 18.0f), buf);
            }
            ImGui::NextColumn();
            ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f), "CCX1 (Threads 6-11: Server/HCs)");
            for (uint32_t i = 6; i < std::min(12u, n); ++i) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "T%02u: %5.1f%%", i, cpu.core_usage_pct[i]);
                ImGui::ProgressBar(cpu.core_usage_pct[i] / 100.0f, ImVec2(-1.0f, 18.0f), buf);
            }
            ImGui::Columns(1);

            ImGui::SeparatorText("Cluster Headless Client (IPC)");
            SharedServerSlot srv{};
            SharedHcSlot hcs[kMaxHeadlessClients]{};
            if (ipc_.is_open()) {
                ipc_.read_cluster(srv, hcs);
            }
            ImGui::Text("Servidor Local: %s | PID=%u | FPS=%.1f | Grupos IA=%u | Transferidos=%u | Rebalances=%u",
                        srv.active ? "ATIVO" : "Inativo",
                        srv.pid, srv.fps, srv.total_ai_groups, srv.transferred_groups, srv.rebalances_count);
            for (uint32_t i = 0; i < 2; ++i) {
                ImGui::Text("HC #%u: %s | PID=%u | Owner=%d | FPS=%.1f | Grupos=%u | Unidades=%u",
                            i + 1, hcs[i].active ? "ATIVO" : "Inativo",
                            hcs[i].pid, hcs[i].owner_id, hcs[i].fps, hcs[i].local_groups, hcs[i].local_units);
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Caminhos & Mods")) {
            if (ImGui::InputText("Pasta do Arma 3", arma3_path_buf_, sizeof(arma3_path_buf_))) changed = true;
            if (ImGui::InputText("Mods Extras (separados por ;)", extra_mods_buf_, sizeof(extra_mods_buf_))) changed = true;
            if (ImGui::InputText("Missao Auto-Load (opcional)", mission_pbo_buf_, sizeof(mission_pbo_buf_))) changed = true;
            int port = config_.pod.server_port;
            if (ImGui::InputInt("Porta Servidor Local", &port)) {
                config_.pod.server_port = static_cast<uint16_t>(std::clamp(port, 1024, 65000));
                changed = true;
            }
            if (ImGui::Button("Salvar Configuracoes Agora")) {
                save_and_publish();
                status_banner_ = "Configuracoes salvas em a3perf_config.json e sincronizadas via IPC.";
            }
            ImGui::EndTabItem();
        }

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
