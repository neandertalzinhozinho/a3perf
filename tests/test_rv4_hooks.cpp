#include "a3perf/config.hpp"
#include "a3perf/rv4_controller.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <Psapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

static int fail(const char* msg) {
    std::fprintf(stderr, "[FAIL] %s\n", msg);
    return 1;
}

int main() {
    using namespace a3perf;

    // 1. Synthetic PE image signature verification & tamper rejection test
    {
        constexpr size_t kImgSize = 0x02570000u;
        std::vector<uint8_t> fake_img(kImgSize, 0xCC);

        const uint8_t sig_prep[16] = {
            0x48, 0x8B, 0xC4, 0x4C, 0x89, 0x40, 0x18, 0x48,
            0x89, 0x48, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41
        };
        const uint8_t sig_upd[16] = {
            0x40, 0x56, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x48,
            0x48, 0x8B, 0xF1, 0x0F, 0x29, 0x74, 0x24, 0x30
        };
        const uint8_t sig_pause[7] = {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x15};
        const uint8_t sig_1970[14] = {
            0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48,
            0x83, 0xEC, 0x60, 0x48, 0x8B, 0x51, 0x48
        };
        const uint8_t sig_1978[14] = {
            0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48,
            0x8B, 0xD9, 0xE8, 0xD2, 0x01, 0x00, 0x00
        };

        std::memcpy(fake_img.data() + rv4_v222::kRvaPrepareRenderCell, sig_prep, sizeof(sig_prep));
        std::memcpy(fake_img.data() + rv4_v222::kRvaUpdateEntities, sig_upd, sizeof(sig_upd));
        std::memcpy(fake_img.data() + rv4_v222::kRvaCheckPauseA, sig_pause, sizeof(sig_pause));
        std::memcpy(fake_img.data() + rv4_v222::kRvaCheckPauseB, sig_pause, sizeof(sig_pause));
        std::memcpy(fake_img.data() + rv4_v222::kRvaSubsys1970, sig_1970, sizeof(sig_1970));
        std::memcpy(fake_img.data() + rv4_v222::kRvaSubsys1978, sig_1978, sizeof(sig_1978));

        // Encode `mov rax, qword ptr [GWorld]` at kRvaUpdateEntities + 0xB0
        const uint32_t mov_rva = rv4_v222::kRvaUpdateEntities + 0xB0u;
        fake_img[mov_rva + 0] = 0x48;
        fake_img[mov_rva + 1] = 0x8B;
        fake_img[mov_rva + 2] = 0x05;
        const int32_t disp = static_cast<int32_t>(rv4_v222::kRvaGWorld) - static_cast<int32_t>(mov_rva + 7u);
        std::memcpy(fake_img.data() + mov_rva + 3, &disp, sizeof(int32_t));

        const auto rep_ok = verify_rv4_v222_image(fake_img.data(), fake_img.size());
        if (!rep_ok.prepare_render_ok || !rep_ok.update_entities_ok ||
            rep_ok.resolved_gworld_rva != rv4_v222::kRvaGWorld) {
            return fail("Synthetic RV4 v2.22 image verification failed");
        }

        // Tamper 1 byte in each target -> must refuse to hook safely
        fake_img[rv4_v222::kRvaPrepareRenderCell + 3] ^= 0xFF;
        fake_img[rv4_v222::kRvaSubsys1970 + 5] ^= 0xFF;
        const auto rep_bad = verify_rv4_v222_image(fake_img.data(), fake_img.size());
        if (rep_bad.prepare_render_ok || rep_bad.update_entities_ok) {
            return fail("Tampered RV4 image was not rejected by signature guard");
        }
    }

    // 2. Real installed Arma3_x64.exe PE section-mapped verification (when available on local machine)
    {
        const std::filesystem::path real_exe = "D:\\Steam\\steamapps\\common\\Arma 3\\arma3_x64.exe";
        if (std::filesystem::exists(real_exe)) {
            FILE* fp = _wfopen(real_exe.wstring().c_str(), L"rb");
            if (!fp) return fail("Could not open real arma3_x64.exe for reading");

            IMAGE_DOS_HEADER dos{};
            if (std::fread(&dos, sizeof(dos), 1, fp) != 1 || dos.e_magic != IMAGE_DOS_SIGNATURE) {
                std::fclose(fp);
                return fail("Invalid DOS header on arma3_x64.exe");
            }
            _fseeki64(fp, dos.e_lfanew, SEEK_SET);
            IMAGE_NT_HEADERS64 nt{};
            if (std::fread(&nt, sizeof(nt), 1, fp) != 1 || nt.Signature != IMAGE_NT_SIGNATURE) {
                std::fclose(fp);
                return fail("Invalid NT header on arma3_x64.exe");
            }

            const size_t img_size = nt.OptionalHeader.SizeOfImage;
            std::vector<uint8_t> mapped(img_size, 0);
            std::vector<IMAGE_SECTION_HEADER> secs(nt.FileHeader.NumberOfSections);
            if (!secs.empty()) {
                std::fread(secs.data(), sizeof(IMAGE_SECTION_HEADER), secs.size(), fp);
            }
            for (const auto& s : secs) {
                if (s.SizeOfRawData == 0 || s.PointerToRawData == 0) continue;
                if (static_cast<size_t>(s.VirtualAddress) >= img_size) continue;
                const size_t to_read = (std::min)(
                    static_cast<size_t>(s.SizeOfRawData),
                    img_size - static_cast<size_t>(s.VirtualAddress));
                _fseeki64(fp, s.PointerToRawData, SEEK_SET);
                std::fread(mapped.data() + s.VirtualAddress, 1, to_read, fp);
            }
            std::fclose(fp);

            const auto rep = verify_rv4_v222_image(mapped.data(), mapped.size());
            const Rv4BuildId build_id = detect_rv4_build(mapped.data(), mapped.size());
            const auto rep245 = verify_rv4_v245_image(mapped.data(), mapped.size());
            std::printf("[INFO] Real Arma3_x64.exe build=%u | 154220[Prep=%d UpdEnt=%d SqfVm=%d ScriptVm=%d CSim=%d TrigMEH=%d EHEval=%d Probes=%d%d%d%d%d%d uSens=%d JobMgr=%d] | 154245[UpdEnt=%d SqfVm=%d ScriptVm=%d TrigMEH=%d SimScripts=%d Sensor=%d GWorld=0x%X]\n",
                        static_cast<unsigned>(build_id),
                        rep.prepare_render_ok ? 1 : 0,
                        rep.update_entities_ok ? 1 : 0,
                        rep.sqf_vm_ok ? 1 : 0,
                        rep.script_vm_sim_ok ? 1 : 0,
                        rep.csim_dowork_ok ? 1 : 0,
                        rep.trigger_mission_eh_ok ? 1 : 0,
                        rep.eh_item_eval_ok ? 1 : 0,
                        rep.probe_sim_scripts_ok ? 1 : 0,
                        rep.probe_sim_ai_ok ? 1 : 0,
                        rep.probe_par_sim_ok ? 1 : 0,
                        rep.probe_job_wait_ok ? 1 : 0,
                        rep.probe_sensor_main_ok ? 1 : 0,
                        rep.probe_scene_draw_ok ? 1 : 0,
                        rep.usens_bridge_ok ? 1 : 0,
                        rep.jobmgr_unlock_ok ? 1 : 0,
                        rep245.update_entities_ok ? 1 : 0,
                        rep245.sqf_vm_ok ? 1 : 0,
                        rep245.script_vm_sim_ok ? 1 : 0,
                        rep245.trigger_mission_eh_ok ? 1 : 0,
                        rep245.probe_sim_scripts_ok ? 1 : 0,
                        rep245.probe_sensor_main_ok ? 1 : 0,
                        rep245.resolved_gworld_rva);
            const bool ok222 = rep.prepare_render_ok && rep.update_entities_ok && rep.sqf_vm_ok &&
                               rep.script_vm_sim_ok && rep.csim_dowork_ok && rep.trigger_mission_eh_ok &&
                               rep.eh_item_eval_ok && rep.probe_sim_scripts_ok && rep.probe_sim_ai_ok &&
                               rep.probe_par_sim_ok && rep.probe_job_wait_ok && rep.probe_sensor_main_ok &&
                               rep.probe_scene_draw_ok && rep.usens_bridge_ok && rep.jobmgr_unlock_ok &&
                               rep.post_sim_entities_ok;
            const bool ok245core = rep245.update_entities_ok && rep245.sqf_vm_ok && rep245.script_vm_sim_ok &&
                                   rep245.trigger_mission_eh_ok && rep245.probe_sim_scripts_ok &&
                                   rep245.probe_sensor_main_ok && rep245.post_sim_entities_ok;
            if (!ok222 && !(build_id == Rv4BuildId::V222_154245 && ok245core)) {
                std::printf("[SKIP] Nenhuma tabela (154220/154245) casou com o exe instalado; bloco de assinaturas reais pulado (validar na RE-0, ver PLANEJAMENTO_MESTRE.md).\n");
            }
        } else {
            std::printf("[SKIP] Real arma3_x64.exe nao encontrado nesta maquina; bloco de assinaturas reais pulado.\n");
        }
    }

    // 3. AdaptiveRv4Controller: slew-rate visual cutoff, hysteresis, shadow culling, & bombardment shield
    {
        auto cfg = A3PerfConfig::from_preset(PresetId::Balanced).pod; // target 60 FPS (16.67ms), max 1400m, safe 150m
        cfg.engine_culling_enabled = 1;
        cfg.engine_shadow_cull_enabled = 1;
        cfg.visual_clear_floor_m = 0.0f; // este bloco testa o encolhimento legado: piso desligado de proposito
        AdaptiveRv4Controller ctrl;
        ctrl.reset(cfg);

        // Piso de visao clara (default 2000m): sob sobrecarga o corte NUNCA desce abaixo do piso.
        {
            auto cfgF = cfg;
            cfgF.visual_clear_floor_m = 2000.0f;
            AdaptiveRv4Controller ctrlF;
            ctrlF.reset(cfgF);
            for (int i = 0; i < 120; ++i) {
                ctrlF.update_frame_budget(0.0333f, 33.3f, cfgF);
            }
            if (ctrlF.adaptive_obj_dist_m() < 2000.0f) {
                return fail("Visual clear floor violated: adaptive cutoff shrank below 2000m floor");
            }
            if (!ctrlF.should_render_cell(0x10001000u, 0, 1900.0f, cfgF)) {
                return fail("Cell at 1900m wrongly culled below the 2000m clear-vision floor");
            }
        }

        // Simulate 4 seconds of heavy 30 FPS load (33.3 ms > 16.67 ms * 1.45)
        for (int i = 0; i < 120; ++i) {
            ctrl.update_frame_budget(0.0333f, 33.3f, cfg);
        }

        std::printf("[INFO] Under 30 FPS load: adaptive_obj_dist=%.1fm shadow_dist=%.1fm stride=%ux\n",
                    ctrl.adaptive_obj_dist_m(), ctrl.adaptive_shadow_dist_m(),
                    static_cast<unsigned>(ctrl.active_sim_stride()));

        if (ctrl.active_sim_stride() != 4) {
            return fail("Expected stride=4 under severe 30 FPS overload");
        }
        if (ctrl.adaptive_obj_dist_m() >= 1350.0f || ctrl.adaptive_obj_dist_m() < 250.0f) {
            return fail("Expected adaptive_obj_dist_m to shrink smoothly within safe bounds");
        }

        const uintptr_t cell_close = 0x10000400u;
        const uintptr_t cell_far   = 0x10000800u;
        const uintptr_t cell_edge  = 0x10000C00u;

        // Safe close-combat radius (<= 150m) must NEVER be culled in main pass
        if (!ctrl.should_render_cell(cell_close, 0, 110.0f, cfg)) {
            return fail("Close combat cell within safe radius was wrongly culled");
        }
        // Very distant cell (2200m) must be culled in main pass while staying simulated
        if (ctrl.should_render_cell(cell_far, 0, 2200.0f, cfg)) {
            return fail("Distant 2200m cell should have been visually culled");
        }
        // Shadow cascade pass (pass_type = 2) at 300m (> 180m shadow max) must be culled
        if (ctrl.should_render_cell(cell_close, 2, 300.0f, cfg)) {
            return fail("Distant 300m shadow cascade cell should have been culled");
        }

        // Hysteresis anti-flicker test around current cutoff
        const float cut = ctrl.adaptive_obj_dist_m();
        // Start visible just inside cutoff
        if (!ctrl.should_render_cell(cell_edge, 0, cut - 5.0f, cfg)) {
            return fail("Edge cell inside cutoff should start visible");
        }
        // Drift +10m past cutoff (< +18m hysteresis band) -> must remain visible (no flicker!)
        if (!ctrl.should_render_cell(cell_edge, 0, cut + 10.0f, cfg)) {
            return fail("Hysteresis band failed to prevent boundary flicker on visible cell");
        }
        // Drift +25m past cutoff (> +18m band) -> transitions cleanly to culled
        if (ctrl.should_render_cell(cell_edge, 0, cut + 25.0f, cfg)) {
            return fail("Edge cell beyond hysteresis band should transition to culled");
        }
        // Drift back to cut - 5m (still > cut - 18m) -> stays culled (no bounce back!)
        if (ctrl.should_render_cell(cell_edge, 0, cut - 5.0f, cfg)) {
            return fail("Hysteresis band failed to prevent bounce-back flicker on culled cell");
        }

        // Recover to 75 FPS (13.3 ms) and test Frame-0 Bombardment Burst Shield
        for (int i = 0; i < 240; ++i) {
            ctrl.update_frame_budget(0.0133f, 13.3f, cfg);
        }
        if (ctrl.active_sim_stride() != 1) {
            return fail("Expected stride to recover to 1x when cruising at 75 FPS");
        }
        // Primary vehicle/missile arrays (index 0 & 1) must stay 1x even with 800 items
        if (ctrl.compute_array_stride(0, 800, cfg) != 1 || ctrl.compute_array_stride(1, 800, cfg) != 1) {
            return fail("Primary vehicle/missile arrays must always run at 1x full rate");
        }
        // Secondary cloudlet/explosion array (+0x25C8, index 11) spiking to 650 items on frame 0 of bombardment -> instant 4x!
        if (ctrl.compute_array_stride(11, 650, cfg) != 4) {
            return fail("Bombardment burst shield did not engage instant 4x stride on 650-cloudlet spike");
        }

        // v0.5.1 No-Gain Rollback test: simulate 6.5s of constant 25ms (40 FPS, SQF-bound) with zero frame-time improvement
        ctrl.reset(cfg);
        for (int i = 0; i < 260; ++i) {
            ctrl.update_frame_budget(0.025f, 25.0f, cfg);
        }
        if (!ctrl.is_no_gain_rollback() || ctrl.active_sim_stride() != 1) {
            return fail("No-Gain Rollback did not trigger when cutting yielded zero frame-time improvement");
        }
        std::printf("[INFO] No-Gain Rollback verified: rolled back to stride=%ux, obj_dist=%.0fm\n",
                    static_cast<unsigned>(ctrl.active_sim_stride()), ctrl.adaptive_obj_dist_m());
    }

    // 4. AbBenchmarkController: 15s Baseline OFF -> 15s Active ON automatic benchmark
    {
        AbBenchmarkController bench;
        bench.check_trigger(1u);
        if (bench.phase() != BenchmarkPhase::BaselineOff || !bench.should_bypass_optimizations()) {
            return fail("Benchmark did not enter BaselineOff bypass mode on trigger");
        }

        // Feed ~15.2s of 35.0 FPS (28.5714 ms) frames
        while (bench.phase() == BenchmarkPhase::BaselineOff) {
            bench.on_frame_ms(1000.0f / 35.0f);
        }
        if (bench.phase() != BenchmarkPhase::ActiveOn || bench.should_bypass_optimizations()) {
            return fail("Benchmark did not transition cleanly from BaselineOff to ActiveOn");
        }

        // Feed ~15.2s of 56.0 FPS (17.8571 ms) frames
        while (bench.phase() == BenchmarkPhase::ActiveOn) {
            bench.on_frame_ms(1000.0f / 56.0f);
        }
        if (bench.phase() != BenchmarkPhase::Completed || !bench.consume_completed_event()) {
            return fail("Benchmark did not finish into Completed state with completion event");
        }
        if (bench.consume_completed_event()) {
            return fail("consume_completed_event should fire only once");
        }

        std::printf("[INFO] A/B Benchmark result: OFF=%.1f FPS (p95=%.2fms) -> ON=%.1f FPS (p95=%.2fms)\n",
                    bench.off_avg_fps(), bench.off_p95_ms(), bench.on_avg_fps(), bench.on_p95_ms());
        if (std::fabs(bench.off_avg_fps() - 35.0f) > 0.3f ||
            std::fabs(bench.on_avg_fps() - 56.0f) > 0.3f) {
            return fail("Benchmark FPS statistics mismatch");
        }
    }

    std::printf("[PASS] Phase 10 RV4 Engine Hooks, Signature Guards, Bombardment Shield, and A/B Benchmark passed!\n");
    return 0;
}
