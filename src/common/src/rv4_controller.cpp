#include "a3perf/rv4_controller.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace a3perf {

namespace {

constexpr uint8_t kSigPrepareRender[16] = {
    0x48, 0x8B, 0xC4, 0x4C, 0x89, 0x40, 0x18, 0x48,
    0x89, 0x48, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41
};

constexpr uint8_t kSigUpdateEntities[16] = {
    0x40, 0x56, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x48,
    0x48, 0x8B, 0xF1, 0x0F, 0x29, 0x74, 0x24, 0x30
};

constexpr uint8_t kSigSqfVmExecute[16] = {
    0x48, 0x8B, 0xC4, 0x44, 0x89, 0x40, 0x18, 0x48,
    0x89, 0x48, 0x08, 0x55, 0x53, 0x41, 0x54, 0x48
};

constexpr uint8_t kSigSqfVmExecute245[16] = {
    0x48, 0x8B, 0xC4, 0x44, 0x89, 0x40, 0x18, 0x48,
    0x89, 0x48, 0x08, 0x55, 0x53, 0x57, 0x48, 0x8D
};

constexpr uint8_t kSigScriptVmSimulate[16] = {
    0x40, 0x53, 0x48, 0x83, 0xEC, 0x70, 0x80, 0x79,
    0x32, 0x00, 0x48, 0x8B, 0xD9, 0x0F, 0x29, 0x74
};

constexpr uint8_t kSigCSimDoWork[16] = {
    0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74,
    0x24, 0x18, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48
};

constexpr uint8_t kSigTriggerMissionEH[16] = {
    0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x81,
    0xEC, 0x80, 0x00, 0x00, 0x00, 0x8B, 0xF2, 0x48
};

constexpr uint8_t kSigEhItemEvaluate[16] = {
    0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x6C,
    0x24, 0x20, 0x56, 0x57, 0x41, 0x56, 0x48, 0x83
};

constexpr uint8_t kSigSimulateScripts[16] = {
    0x48, 0x8B, 0xC4, 0x55, 0x56, 0x48, 0x8D, 0xA8,
    0xC8, 0xF9, 0xFF, 0xFF, 0x48, 0x81, 0xEC, 0x28
};

constexpr uint8_t kSigSimulateAI[16] = {
    0x48, 0x8B, 0xC4, 0x55, 0x48, 0x8D, 0x68, 0xA1,
    0x48, 0x81, 0xEC, 0xE0, 0x00, 0x00, 0x00, 0x48
};

constexpr uint8_t kSigSimEntParallel[16] = {
    0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C,
    0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41
};

constexpr uint8_t kSigJobManagerWait[16] = {
    0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C,
    0x24, 0x08, 0x48, 0x83, 0xEC, 0x58, 0x48, 0x8B
};

constexpr uint8_t kSigMainSimSensorList[16] = {
    0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x55, 0x41,
    0x56, 0x41, 0x57, 0x48, 0x8D, 0xAC, 0x24, 0xF0
};

constexpr uint8_t kSigSceneDraw[16] = {
    0x44, 0x88, 0x4C, 0x24, 0x20, 0x4C, 0x89, 0x44,
    0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48
};

constexpr uint8_t kSigUsensUnitCallback[16] = {
    0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B,
    0xD9, 0x48, 0x8B, 0x49, 0x10, 0xE8, 0xDE, 0xBF
};

constexpr uint8_t kSigWorldUpdateSens[16] = {
    0x40, 0x55, 0x57, 0x48, 0x8D, 0xAC, 0x24, 0x18,
    0xFC, 0xFF, 0xFF, 0x48, 0x81, 0xEC, 0xE8, 0x04
};

constexpr uint8_t kSigQpcElapsedSec[16] = {
    0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x80, 0x3D,
    0x7F, 0x19, 0x0A, 0x02, 0x00, 0x48, 0x8B, 0xD9
};

// RE-0c (154245): prólogos dumpados dos endereços confirmados por xref/decompilação.
constexpr uint8_t kSigQpcElapsedSec245[16] = {
    0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x80, 0x3D,
    0x7F, 0x66, 0x0C, 0x02, 0x00, 0x48, 0x8B, 0xD9
};

constexpr uint8_t kSigWorkerThreadSpawn245[16] = {
    0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83,
    0xEC, 0x20, 0x48, 0x8B, 0xFA, 0x4C, 0x89, 0x49
};

// CheckPauseA/B (154245): par de funções bool; só os 7 primeiros bytes são estáveis (disp RIP varia).
constexpr uint8_t kSigCheckPause245[7] = {
    0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x15
};

// EXP-1 (154245): prólogos dumpados da API de submit (SimEntParallel).
constexpr uint8_t kSigJobDescInit245[16] = {
    0x44, 0x89, 0x4C, 0x24, 0x20, 0x44, 0x89, 0x44,
    0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48
};
constexpr uint8_t kSigJobEnqueue245[16] = {
    0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C,
    0x24, 0x08, 0x48, 0x83, 0xEC, 0x68, 0x48, 0x8B
};
constexpr uint8_t kSigJobWake245[16] = {
    0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C,
    0x24, 0x08, 0x48, 0x81, 0xEC, 0xC8, 0x02, 0x00
};
constexpr uint8_t kSigSliceItemInit245[16] = {
    0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74,
    0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x33
};
constexpr uint8_t kSigSliceThunk245[3] = {0x48, 0x8B, 0x01}; // mov rax,[rcx]; jmp [rax+0x10] (48 FF 60 10)
constexpr uint8_t kSigSensorInsertA245[16] = {
    0x4D, 0x85, 0xC0, 0x0F, 0x84, 0x08, 0x01, 0x00,
    0x00, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x57, 0x48
};
constexpr uint8_t kSigSensorInsertB245[16] = {
    0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83,
    0xEC, 0x20, 0x48, 0x8B, 0xF9, 0x48, 0x8B, 0xF2
};

constexpr uint8_t kSigAiBrainUpdSens[16] = {
    0x40, 0x53, 0x56, 0x41, 0x54, 0x41, 0x55, 0x41,
    0x56, 0x48, 0x81, 0xEC, 0xE0, 0x00, 0x00, 0x00
};

constexpr uint8_t kSigWorkerCtxInit[16] = {
    0x44, 0x89, 0x44, 0x24, 0x18, 0x89, 0x54, 0x24,
    0x10, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x48, 0x83
};

constexpr uint8_t kSigWorkerThreadSpawn[16] = {
    0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83,
    0xEC, 0x50, 0x48, 0x8B, 0xD9, 0x4C, 0x89, 0x49
};

constexpr uint8_t kSigEnfWorkShortLoop[16] = {
    0x48, 0x89, 0x4C, 0x24, 0x08, 0x48, 0x83, 0xEC,
    0x68, 0xB8, 0x50, 0x00, 0x00, 0x00, 0x8B, 0xC0
};

constexpr uint8_t kSigGetWorkerCount[12] = {
    0x48, 0x8B, 0x0D, 0xA9, 0xB2, 0x07, 0x02, 0xE9,
    0xE4, 0xC2, 0xFF, 0xFF
};

constexpr uint8_t kSigPostSimEntities[16] = {
    0x48, 0x8B, 0xC4, 0x4C, 0x89, 0x40, 0x18, 0x55,
    0x53, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0x68
};

constexpr uint8_t kSigCheckPausePrefix[7] = {
    0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x15
};

constexpr uint8_t kSigSubsys1970[14] = {
    0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48,
    0x83, 0xEC, 0x60, 0x48, 0x8B, 0x51, 0x48
};

constexpr uint8_t kSigSubsys1978[14] = {
    0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48,
    0x8B, 0xD9, 0xE8, 0xD2, 0x01, 0x00, 0x00
};

bool match_bytes(const uint8_t* base, size_t image_size, uint32_t rva, const uint8_t* sig, size_t len) noexcept {
    if (!base || static_cast<size_t>(rva) + len > image_size) return false;
    return std::memcmp(base + rva, sig, len) == 0;
}

} // namespace

Rv4SignatureReport verify_rv4_v222_image(const uint8_t* image_base, size_t image_size) noexcept {
    Rv4SignatureReport rep{};
    if (!image_base || image_size < 0x02560000u) {
        return rep;
    }

    rep.prepare_render_ok = match_bytes(
        image_base, image_size, rv4_v222::kRvaPrepareRenderCell, kSigPrepareRender, sizeof(kSigPrepareRender));

    rep.sqf_vm_ok = match_bytes(
        image_base, image_size, rv4_v222::kRvaSqfVmExecute, kSigSqfVmExecute, sizeof(kSigSqfVmExecute));

    rep.script_vm_sim_ok = match_bytes(
        image_base, image_size, rv4_v222::kRvaScriptVmSimulate, kSigScriptVmSimulate, sizeof(kSigScriptVmSimulate));

    rep.csim_dowork_ok = match_bytes(
        image_base, image_size, rv4_v222::kRvaCSimDoWork, kSigCSimDoWork, sizeof(kSigCSimDoWork));

    rep.trigger_mission_eh_ok = match_bytes(
        image_base, image_size, rv4_v222::kRvaTriggerMissionEH, kSigTriggerMissionEH, sizeof(kSigTriggerMissionEH));

    rep.eh_item_eval_ok = match_bytes(
        image_base, image_size, rv4_v222::kRvaEhItemEvaluate, kSigEhItemEvaluate, sizeof(kSigEhItemEvaluate));

    rep.probe_sim_scripts_ok = match_bytes(
        image_base, image_size, rv4_v222::kRvaSimulateScripts, kSigSimulateScripts, sizeof(kSigSimulateScripts));
    rep.probe_sim_ai_ok = match_bytes(
        image_base, image_size, rv4_v222::kRvaSimulateAI, kSigSimulateAI, sizeof(kSigSimulateAI));
    rep.probe_par_sim_ok = match_bytes(
        image_base, image_size, rv4_v222::kRvaSimEntParallel, kSigSimEntParallel, sizeof(kSigSimEntParallel));
    rep.probe_job_wait_ok = match_bytes(
        image_base, image_size, rv4_v222::kRvaJobManagerWait, kSigJobManagerWait, sizeof(kSigJobManagerWait));
    rep.probe_sensor_main_ok = match_bytes(
        image_base, image_size, rv4_v222::kRvaMainSimSensorList, kSigMainSimSensorList, sizeof(kSigMainSimSensorList));
    rep.probe_scene_draw_ok = match_bytes(
        image_base, image_size, rv4_v222::kRvaSceneDraw, kSigSceneDraw, sizeof(kSigSceneDraw));

    const bool usens_cb = match_bytes(
        image_base, image_size, rv4_v222::kRvaUsensUnitCallback, kSigUsensUnitCallback, sizeof(kSigUsensUnitCallback));
    const bool usens_world = match_bytes(
        image_base, image_size, rv4_v222::kRvaWorldUpdateSens, kSigWorldUpdateSens, sizeof(kSigWorldUpdateSens));
    const bool usens_qpc = match_bytes(
        image_base, image_size, rv4_v222::kRvaQpcElapsedSec, kSigQpcElapsedSec, sizeof(kSigQpcElapsedSec));
    const bool usens_brain = match_bytes(
        image_base, image_size, rv4_v222::kRvaAiBrainUpdSens, kSigAiBrainUpdSens, sizeof(kSigAiBrainUpdSens));
    rep.usens_cb_ok = usens_cb;
    rep.usens_world_ok = usens_world;
    rep.usens_bridge_ok = (usens_cb && usens_world && usens_qpc && usens_brain);

    const bool jm_ctx = match_bytes(
        image_base, image_size, rv4_v222::kRvaWorkerCtxInit, kSigWorkerCtxInit, sizeof(kSigWorkerCtxInit));
    const bool jm_spw = match_bytes(
        image_base, image_size, rv4_v222::kRvaWorkerThreadSpawn, kSigWorkerThreadSpawn, sizeof(kSigWorkerThreadSpawn));
    const bool jm_loop = match_bytes(
        image_base, image_size, rv4_v222::kRvaEnfWorkShortLoop, kSigEnfWorkShortLoop, sizeof(kSigEnfWorkShortLoop));
    const bool jm_cnt = match_bytes(
        image_base, image_size, rv4_v222::kRvaGetWorkerCount, kSigGetWorkerCount, sizeof(kSigGetWorkerCount));
    rep.jobmgr_unlock_ok = (jm_ctx && jm_spw && jm_loop && jm_cnt);
    rep.post_sim_entities_ok = match_bytes(
        image_base, image_size, rv4_v222::kRvaPostSimEntities, kSigPostSimEntities, sizeof(kSigPostSimEntities));

    const bool upd_prolog = match_bytes(
        image_base, image_size, rv4_v222::kRvaUpdateEntities, kSigUpdateEntities, sizeof(kSigUpdateEntities));
    const bool pause_a = match_bytes(
        image_base, image_size, rv4_v222::kRvaCheckPauseA, kSigCheckPausePrefix, sizeof(kSigCheckPausePrefix));
    const bool pause_b = match_bytes(
        image_base, image_size, rv4_v222::kRvaCheckPauseB, kSigCheckPausePrefix, sizeof(kSigCheckPausePrefix));
    const bool sub_1970 = match_bytes(
        image_base, image_size, rv4_v222::kRvaSubsys1970, kSigSubsys1970, sizeof(kSigSubsys1970));
    const bool sub_1978 = match_bytes(
        image_base, image_size, rv4_v222::kRvaSubsys1978, kSigSubsys1978, sizeof(kSigSubsys1978));

    // Verify RIP-relative `mov rax, qword ptr [GWorld]` at kRvaUpdateEntities + 0xB0 (0x013B3630)
    const uint32_t mov_gworld_rva = rv4_v222::kRvaUpdateEntities + 0xB0u;
    bool gworld_ok = false;
    if (static_cast<size_t>(mov_gworld_rva) + 7 <= image_size) {
        const uint8_t* insn = image_base + mov_gworld_rva;
        if (insn[0] == 0x48 && insn[1] == 0x8B && insn[2] == 0x05) {
            int32_t disp = 0;
            std::memcpy(&disp, insn + 3, sizeof(int32_t));
            const int64_t target = static_cast<int64_t>(mov_gworld_rva) + 7 + static_cast<int64_t>(disp);
            if (target > 0 && static_cast<uint64_t>(target) + 8 <= image_size) {
                rep.resolved_gworld_rva = static_cast<uint32_t>(target);
                gworld_ok = (rep.resolved_gworld_rva == rv4_v222::kRvaGWorld);
            }
        }
    }

    rep.update_entities_ok = upd_prolog && pause_a && pause_b && sub_1970 && sub_1978 && gworld_ok;
    return rep;
}

namespace {

// Resolve o alvo de `mov rax, qword ptr [rip+disp]` em upd_rva+0xB0 (0 se inválido).
uint32_t resolve_gworld_rva_at(const uint8_t* base, size_t size, uint32_t upd_rva) noexcept {
    const uint32_t mov_rva = upd_rva + 0xB0u;
    if (!base || static_cast<size_t>(mov_rva) + 7 > size) return 0;
    const uint8_t* insn = base + mov_rva;
    if (insn[0] != 0x48 || insn[1] != 0x8B || insn[2] != 0x05) return 0;
    int32_t disp = 0;
    std::memcpy(&disp, insn + 3, sizeof(int32_t));
    const int64_t target = static_cast<int64_t>(mov_rva) + 7 + static_cast<int64_t>(disp);
    if (target <= 0 || static_cast<uint64_t>(target) + 8 > size) return 0;
    return static_cast<uint32_t>(target);
}

} // namespace

Rv4BuildId detect_rv4_build(const uint8_t* image_base, size_t image_size) noexcept {
    if (!image_base || image_size < 0x02560000u) return Rv4BuildId::Unknown;
    if (match_bytes(image_base, image_size, rv4_v222::kRvaUpdateEntities, kSigUpdateEntities, sizeof(kSigUpdateEntities)) &&
        resolve_gworld_rva_at(image_base, image_size, rv4_v222::kRvaUpdateEntities) == rv4_v222::kRvaGWorld) {
        return Rv4BuildId::V222_154220;
    }
    if (match_bytes(image_base, image_size, rv4_v245::kRvaUpdateEntities, kSigUpdateEntities, sizeof(kSigUpdateEntities)) &&
        resolve_gworld_rva_at(image_base, image_size, rv4_v245::kRvaUpdateEntities) == rv4_v245::kRvaGWorld) {
        return Rv4BuildId::V222_154245;
    }
    return Rv4BuildId::Unknown;
}

Rv4SignatureReport verify_rv4_v245_image(const uint8_t* image_base, size_t image_size) noexcept {
    Rv4SignatureReport rep{};
    if (!image_base || image_size < 0x02560000u) return rep;

    rep.prepare_render_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaPrepareRenderCell, kSigPrepareRender, sizeof(kSigPrepareRender));
    rep.sqf_vm_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaSqfVmExecute, kSigSqfVmExecute245, sizeof(kSigSqfVmExecute245));
    rep.script_vm_sim_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaScriptVmSimulate, kSigScriptVmSimulate, sizeof(kSigScriptVmSimulate));
    rep.trigger_mission_eh_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaTriggerMissionEH, kSigTriggerMissionEH, sizeof(kSigTriggerMissionEH));
    rep.probe_sim_scripts_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaSimulateScripts, kSigSimulateScripts, sizeof(kSigSimulateScripts));
    rep.probe_sim_ai_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaSimulateAI, kSigSimulateAI, sizeof(kSigSimulateAI));
    rep.probe_sensor_main_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaMainSimSensorList, kSigMainSimSensorList, sizeof(kSigMainSimSensorList));
    // RE-0c (11/12/2026): resolvidos por xref/decompilação Ghidra + prólogo exato em 0x...245.
    rep.csim_dowork_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaCSimDoWork, kSigCSimDoWork, sizeof(kSigCSimDoWork));
    rep.eh_item_eval_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaEhItemEvaluate, kSigEhItemEvaluate, sizeof(kSigEhItemEvaluate));
    rep.probe_par_sim_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaSimEntParallel, kSigSimEntParallel, sizeof(kSigSimEntParallel));
    rep.probe_job_wait_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaJobManagerWait, kSigJobManagerWait, sizeof(kSigJobManagerWait));
    rep.probe_scene_draw_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaSceneDraw, kSigSceneDraw, sizeof(kSigSceneDraw));
    rep.post_sim_entities_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaPostSimEntities, kSigPostSimEntities, sizeof(kSigPostSimEntities));
    static constexpr uint8_t kSigJobVisParSubmit245[16] = {
        0x44, 0x89, 0x4C, 0x24, 0x20, 0x4C, 0x89, 0x44,
        0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48
    };
    static constexpr uint8_t kSigJobVisParItem245[16] = {
        0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x74,
        0x24, 0x20, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48
    };
    rep.job_vis_par_ok =
        match_bytes(image_base, image_size, rv4_v245::kRvaJobVisParSubmit, kSigJobVisParSubmit245, sizeof(kSigJobVisParSubmit245)) &&
        match_bytes(image_base, image_size, rv4_v245::kRvaJobVisParItem, kSigJobVisParItem245, sizeof(kSigJobVisParItem245));
    static constexpr uint8_t kSigSubstepPos245[8] = {
        0xF3, 0x0F, 0x10, 0x35, 0xE0, 0x02, 0x9D, 0x00
    };
    static constexpr uint8_t kSigSubstepNeg245[9] = {
        0xF3, 0x44, 0x0F, 0x10, 0x15, 0x5E, 0x05, 0xAA, 0x00
    };
    rep.sim_substep_ok =
        match_bytes(image_base, image_size, rv4_v245::kRvaSimSubstepPosInsn, kSigSubstepPos245, sizeof(kSigSubstepPos245)) &&
        match_bytes(image_base, image_size, rv4_v245::kRvaSimSubstepNegInsn, kSigSubstepNeg245, sizeof(kSigSubstepNeg245));
    static constexpr uint8_t kSigNativeParallelFor245[16] = {
        0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x53, 0x56,
        0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41
    };
    rep.native_parallel_for_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaNativeParallelFor, kSigNativeParallelFor245, sizeof(kSigNativeParallelFor245));
    static constexpr uint8_t kSigSimEntTierLoop245[16] = {
        0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C,
        0x24, 0x18, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x33
    };
    static constexpr uint8_t kSigSimEntTierItem245[16] = {
        0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83,
        0xEC, 0x30, 0xF6, 0x81, 0xCD, 0x01, 0x00, 0x00
    };
    rep.sim_ent_12t_ok =
        rep.native_parallel_for_ok &&
        match_bytes(image_base, image_size, rv4_v245::kRvaSimEntTierLoop, kSigSimEntTierLoop245, sizeof(kSigSimEntTierLoop245)) &&
        match_bytes(image_base, image_size, rv4_v245::kRvaSimEntTierItem, kSigSimEntTierItem245, sizeof(kSigSimEntTierItem245));
    static constexpr uint8_t kSigSensorVisQuery245[16] = {
        0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x18, 0x48,
        0x89, 0x70, 0x20, 0x55, 0x57, 0x41, 0x54, 0x41
    };
    rep.sensor_vis_query_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaSensorVisQuery, kSigSensorVisQuery245, sizeof(kSigSensorVisQuery245));
    static constexpr uint8_t kSigAiTargetSideUpdate245[16] = {
        0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x56, 0x41,
        0x57, 0x48, 0x8D, 0x6C, 0x24, 0xD1, 0x48, 0x81
    };
    rep.ai_target_side_update_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaAiTargetSideUpdate, kSigAiTargetSideUpdate245, sizeof(kSigAiTargetSideUpdate245));
    static constexpr uint8_t kSigEntitySimStep245[16] = {
        0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83,
        0xEC, 0x50, 0xF6, 0x81, 0xCD, 0x01, 0x00, 0x00
    };
    rep.entity_sim_step_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaEntitySimStep, kSigEntitySimStep245, sizeof(kSigEntitySimStep245));

    // rel32 do call interno mudou na 154245: casar só os 13 bytes do prólogo.
    const bool usens_cb = match_bytes(
        image_base, image_size, rv4_v245::kRvaUsensUnitCallback, kSigUsensUnitCallback, 13);
    const bool usens_world = match_bytes(
        image_base, image_size, rv4_v245::kRvaWorldUpdateSens, kSigWorldUpdateSens, sizeof(kSigWorldUpdateSens));
    const bool usens_brain = match_bytes(
        image_base, image_size, rv4_v245::kRvaAiBrainUpdSens, kSigAiBrainUpdSens, sizeof(kSigAiBrainUpdSens));
    const bool usens_qpc = match_bytes(
        image_base, image_size, rv4_v245::kRvaQpcElapsedSec, kSigQpcElapsedSec245, sizeof(kSigQpcElapsedSec245));
    // EXP-1: API completa de submit presente? (desc/enqueue/wake/slice-init/thunk/inserts)
    rep.usens_transplant_ok =
        match_bytes(image_base, image_size, rv4_v245::kRvaJobDescInit, kSigJobDescInit245, sizeof(kSigJobDescInit245)) &&
        match_bytes(image_base, image_size, rv4_v245::kRvaJobEnqueue, kSigJobEnqueue245, sizeof(kSigJobEnqueue245)) &&
        match_bytes(image_base, image_size, rv4_v245::kRvaJobWake, kSigJobWake245, sizeof(kSigJobWake245)) &&
        match_bytes(image_base, image_size, rv4_v245::kRvaSliceItemInit, kSigSliceItemInit245, sizeof(kSigSliceItemInit245)) &&
        match_bytes(image_base, image_size, rv4_v245::kRvaSliceThunk, kSigSliceThunk245, sizeof(kSigSliceThunk245)) &&
        match_bytes(image_base, image_size, rv4_v245::kRvaSensorInsertA, kSigSensorInsertA245, sizeof(kSigSensorInsertA245)) &&
        match_bytes(image_base, image_size, rv4_v245::kRvaSensorInsertB, kSigSensorInsertB245, sizeof(kSigSensorInsertB245));
    rep.usens_cb_ok = usens_cb;
    rep.usens_world_ok = usens_world;
    rep.usens_bridge_ok = (usens_cb && usens_world && usens_brain && usens_qpc);

    const bool jm_loop = match_bytes(
        image_base, image_size, rv4_v245::kRvaEnfWorkShortLoop, kSigEnfWorkShortLoop, sizeof(kSigEnfWorkShortLoop));
    bool jm_cnt = false;
    {
        const uint32_t rva = rv4_v245::kRvaGetWorkerCount;
        if (static_cast<size_t>(rva) + 12 <= image_size) {
            const uint8_t* p = image_base + rva;
            if (p[0] == 0x48 && p[1] == 0x8B && p[2] == 0x0D && p[7] == 0xE9) {
                int32_t disp = 0;
                std::memcpy(&disp, p + 3, sizeof(int32_t));
                jm_cnt = (static_cast<int64_t>(rva) + 7 + disp == static_cast<int64_t>(rv4_v245::kRvaGJobManagerPtr));
            }
        }
    }
    const bool jm_ctx = match_bytes(
        image_base, image_size, rv4_v245::kRvaWorkerCtxInit, kSigWorkerCtxInit, sizeof(kSigWorkerCtxInit));
    const bool jm_spw = match_bytes(
        image_base, image_size, rv4_v245::kRvaWorkerThreadSpawn, kSigWorkerThreadSpawn245, sizeof(kSigWorkerThreadSpawn245));
    (void)jm_ctx; (void)jm_spw; (void)jm_loop; (void)jm_cnt;
    // RE-0c: ctx/spawn remapeados e verificados, MAS o gate segue FECHADO de propósito:
    // instalar o hook GetWorkerCount inflando p/ 23 chunks sem provar quem consome o valor
    // é o risco OOB já rejeitado no mestre §4. Abrir só após o RE-1 (consumidores).
    rep.jobmgr_unlock_ok = false;

    const bool upd_prolog = match_bytes(
        image_base, image_size, rv4_v245::kRvaUpdateEntities, kSigUpdateEntities, sizeof(kSigUpdateEntities));
    const bool sub_1970 = match_bytes(
        image_base, image_size, rv4_v245::kRvaSubsys1970, kSigSubsys1970, sizeof(kSigSubsys1970));
    const bool sub_1978 = match_bytes(
        image_base, image_size, rv4_v245::kRvaSubsys1978, kSigSubsys1978, sizeof(kSigSubsys1978));
    const uint32_t gw = resolve_gworld_rva_at(image_base, image_size, rv4_v245::kRvaUpdateEntities);
    rep.resolved_gworld_rva = gw;
    const bool gworld_ok = (gw == rv4_v245::kRvaGWorld);
    // RE-0c: CheckPauseA/B remapeados (par bool no gate) — exigidos p/ o detour sair da delegação.
    const bool pause_a_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaCheckPauseA, kSigCheckPause245, sizeof(kSigCheckPause245));
    const bool pause_b_ok = match_bytes(
        image_base, image_size, rv4_v245::kRvaCheckPauseB, kSigCheckPause245, sizeof(kSigCheckPause245));
    rep.update_entities_ok = upd_prolog && sub_1970 && sub_1978 && gworld_ok && pause_a_ok && pause_b_ok;
    return rep;
}

float compute_entity_sim_min_step_sec(float dist_sq,
                                      float near_m,
                                      float avg_frame_ms,
                                      float target_ms) noexcept {
    if (!std::isfinite(dist_sq) || dist_sq < 0.0f ||
        !std::isfinite(avg_frame_ms) || !std::isfinite(target_ms) || target_ms <= 1.0f) {
        return 0.0f;
    }
    // Sem sobrecarga: mantem 100% da taxa nativa da engine em todas as distancias.
    if (avg_frame_ms <= target_ms * 1.04f) {
        return 0.0f;
    }
    const float safe_near = std::clamp(near_m, 250.0f, 800.0f);
    const float near_sq = safe_near * safe_near;
    if (dist_sq <= near_sq) {
        return 0.0f; // Combate proximo / player / veiculo do player: 60 Hz intacto.
    }
    const bool heavy_load = (avg_frame_ms > target_ms * 1.35f);
    if (dist_sq <= 650.0f * 650.0f) {
        return heavy_load ? 0.066f : 0.050f; // 15 Hz / 20 Hz
    }
    if (dist_sq <= 1200.0f * 1200.0f) {
        return heavy_load ? 0.125f : 0.100f; // 8 Hz / 10 Hz
    }
    return heavy_load ? 0.250f : 0.166f; // 4 Hz / 6 Hz (> 1200 m)
}

AdaptiveRv4Controller::AdaptiveRv4Controller() noexcept = default;

void AdaptiveRv4Controller::reset(const SharedConfigPod& cfg) noexcept {
    const float floor_m = std::clamp(cfg.visual_clear_floor_m, 0.0f, 6000.0f);
    adaptive_obj_dist_m_ = std::max(std::clamp(cfg.culling_max_dist_m, 350.0f, 4000.0f), floor_m);
    adaptive_shadow_dist_m_ = std::clamp(cfg.engine_shadow_max_dist_m, 80.0f, 600.0f);
    active_sim_stride_ = 1;
    cut_eval_active_ = false;
    no_gain_rollback_ = false;
    cut_eval_timer_sec_ = 0.0f;
    cut_baseline_ms_ = 0.0f;
    rollback_cooldown_sec_ = 0.0f;
    for (auto& slot : cell_cache_) {
        slot.tag = 0;
        slot.culled = false;
    }
}

void AdaptiveRv4Controller::update_frame_budget(
    float dt_sec, float avg_frame_ms, const SharedConfigPod& cfg) noexcept {
    const float clamped_dt = std::clamp(dt_sec, 0.001f, 0.25f);
    const float floor_m = std::clamp(cfg.visual_clear_floor_m, 0.0f, 6000.0f);
    const float min_obj = std::max({cfg.culling_min_safe_dist_m + 120.0f, 320.0f, floor_m});
    const float max_obj = std::max(min_obj, cfg.culling_max_dist_m);
    const float max_shd = std::clamp(cfg.engine_shadow_max_dist_m, 80.0f, 600.0f);
    const float min_shd = std::min(90.0f, max_shd);

    if (cfg.enabled == 0) {
        adaptive_obj_dist_m_ = max_obj;
        adaptive_shadow_dist_m_ = max_shd;
        active_sim_stride_ = 1;
        cut_eval_active_ = false;
        no_gain_rollback_ = false;
        return;
    }

    if (avg_frame_ms <= 0.1f || !std::isfinite(avg_frame_ms)) {
        adaptive_obj_dist_m_ = std::clamp(adaptive_obj_dist_m_, min_obj, max_obj);
        adaptive_shadow_dist_m_ = std::clamp(adaptive_shadow_dist_m_, min_shd, max_shd);
        return;
    }

    const float target_fps = std::clamp(cfg.target_fps, 30.0f, 144.0f);
    const float target_ms = 1000.0f / target_fps;

    // v0.5.1 / v0.9.16: Visual No-Gain Rollback cooldown restores ONLY visual draw distance,
    // NEVER resetting active_sim_stride_ (entity simulation LOD must remain stable).
    if (no_gain_rollback_) {
        rollback_cooldown_sec_ -= clamped_dt;
        adaptive_obj_dist_m_ = std::min(max_obj, adaptive_obj_dist_m_ + 140.0f * clamped_dt);
        adaptive_shadow_dist_m_ = std::min(max_shd, adaptive_shadow_dist_m_ + 60.0f * clamped_dt);
        if (rollback_cooldown_sec_ <= 0.0f) {
            no_gain_rollback_ = false;
            cut_eval_active_ = false;
            cut_eval_timer_sec_ = 0.0f;
        }
    } else {
        // 1. Slew-rate-limited adaptive object render cutoff (max 90 m/s shrink, 55 m/s recovery -> zero pop-in)
        if (avg_frame_ms > target_ms * 1.06f) {
            const float overload_ratio = std::min(2.0f, (avg_frame_ms - target_ms) / target_ms);
            adaptive_obj_dist_m_ -= (35.0f + 55.0f * overload_ratio) * clamped_dt;
            adaptive_shadow_dist_m_ -= (25.0f + 35.0f * overload_ratio) * clamped_dt;
        } else if (avg_frame_ms < target_ms * 0.90f) {
            adaptive_obj_dist_m_ += 55.0f * clamped_dt;
            adaptive_shadow_dist_m_ += 30.0f * clamped_dt;
        }
    }

    adaptive_obj_dist_m_ = std::clamp(adaptive_obj_dist_m_, min_obj, max_obj);
    adaptive_shadow_dist_m_ = std::clamp(adaptive_shadow_dist_m_, min_shd, max_shd);

    // 2. Hysteretic entity update stride (1x -> 2x -> 4x)
    if (cfg.engine_sim_lod_enabled == 0) {
        active_sim_stride_ = 1;
    } else {
        if (avg_frame_ms > target_ms * 1.45f) {
            active_sim_stride_ = 4;
        } else if (avg_frame_ms > target_ms * 1.08f && active_sim_stride_ < 2) {
            active_sim_stride_ = 2;
        } else if (active_sim_stride_ == 4 && avg_frame_ms < target_ms * 1.25f) {
            active_sim_stride_ = 2;
        } else if (active_sim_stride_ == 2 && avg_frame_ms < target_ms * 0.95f) {
            active_sim_stride_ = 1;
        }
    }

    // 3. Visual No-Gain Rollback detector (ONLY when visual culling is actually cutting draw distance!):
    //    If shrinking draw distance aggressively for 5s yielded < 1.0ms gain, rendering is not the bottleneck ->
    //    restore visual draw distance cleanly, while NEVER disabling entity simulation LOD!
    const bool cutting_aggressively = (!no_gain_rollback_) && (cfg.engine_culling_enabled != 0) &&
        (adaptive_obj_dist_m_ < max_obj * 0.80f);
    if (cutting_aggressively) {
        if (!cut_eval_active_) {
            cut_eval_active_ = true;
            cut_eval_timer_sec_ = 0.0f;
            cut_baseline_ms_ = avg_frame_ms;
        } else {
            cut_eval_timer_sec_ += clamped_dt;
            if (cut_eval_timer_sec_ >= 5.0f) {
                const float gain_ms = cut_baseline_ms_ - avg_frame_ms;
                if (gain_ms < 1.0f && avg_frame_ms > target_ms * 1.08f) {
                    no_gain_rollback_ = true;
                    rollback_cooldown_sec_ = 15.0f;
                } else {
                    // Cutting is helping! Keep evaluating on a fresh 5s window.
                    cut_eval_timer_sec_ = 0.0f;
                    cut_baseline_ms_ = avg_frame_ms;
                }
            }
        }
    } else if (!no_gain_rollback_) {
        cut_eval_active_ = false;
        cut_eval_timer_sec_ = 0.0f;
    }
}

bool AdaptiveRv4Controller::should_render_cell(
    uintptr_t cell_ptr, uint8_t pass_type, float edge_dist_m, const SharedConfigPod& cfg) noexcept {
    if (cfg.enabled == 0 || cfg.engine_culling_enabled == 0) {
        return true;
    }

    if (!std::isfinite(edge_dist_m) || edge_dist_m <= 0.0f) {
        return true;
    }

    // Shadow cascade passes (pass_type >= 2)
    if (pass_type >= 2) {
        if (cfg.engine_shadow_cull_enabled == 0) {
            return true;
        }
        return edge_dist_m <= adaptive_shadow_dist_m_;
    }

    // Main camera & PiP passes: always preserve close combat radius
    const float safe_radius = std::max(60.0f, cfg.culling_min_safe_dist_m);
    if (edge_dist_m <= safe_radius) {
        return true;
    }

    // Piso de visao clara: nunca cortar abaixo do configurado (default 2000 m),
    // mesmo se adaptive_obj_dist_m_ estiver defasado apos mudanca de config ao vivo.
    const float floor_m = std::clamp(cfg.visual_clear_floor_m, 0.0f, 6000.0f);
    const float cutoff_m = std::max(adaptive_obj_dist_m_, floor_m);

    const size_t idx = static_cast<size_t>((cell_ptr >> 6) ^ (cell_ptr >> 18)) & (kHysteresisSlots - 1);
    auto& slot = cell_cache_[idx];

    bool cull = false;
    if (slot.tag == cell_ptr) {
        if (slot.culled) {
            // Stay culled until cell enters inside (cutoff - band)
            cull = (edge_dist_m > std::max(safe_radius, cutoff_m - kHysteresisBandM));
        } else {
            // Stay visible until cell exceeds (cutoff + band)
            cull = (edge_dist_m > cutoff_m + kHysteresisBandM);
        }
    } else {
        cull = (edge_dist_m > cutoff_m);
        slot.tag = cell_ptr;
    }
    slot.culled = cull;
    return !cull;
}

uint8_t AdaptiveRv4Controller::compute_array_stride(
    size_t array_idx, int32_t array_count, const SharedConfigPod& cfg) const noexcept {
    if (cfg.enabled == 0 || cfg.engine_sim_lod_enabled == 0) {
        return 1;
    }
    if (array_idx < rv4_v222::kWorldEntityArrays.size() &&
        rv4_v222::kWorldEntityArrays[array_idx].always_full_rate) {
        return 1;
    }

    uint8_t stride = active_sim_stride_;
    // Instant Frame-0 Bombardment / Explosion Cloudlet Burst Shield
    if (array_count >= 500 && stride < 4) {
        stride = 4;
    } else if (array_count >= 220 && stride < 2) {
        stride = 2;
    }
    return stride;
}

void AbBenchmarkController::check_trigger(uint32_t request_id) noexcept {
    if (request_id != 0 && request_id != last_request_id_) {
        last_request_id_ = request_id;
        start_now();
    } else if (last_request_id_ == 0) {
        last_request_id_ = request_id;
    }
}

void AbBenchmarkController::start_now() noexcept {
    phase_ = BenchmarkPhase::BaselineOff;
    phase_elapsed_sec_ = 0.0f;
    completed_event_pending_ = false;
    current_samples_ms_.clear();
    current_samples_ms_.reserve(2048);
    off_avg_fps_ = 0.0f;
    off_p95_ms_ = 0.0f;
    on_avg_fps_ = 0.0f;
    on_p95_ms_ = 0.0f;
}

void AbBenchmarkController::on_frame_ms(float frame_ms) noexcept {
    if (!is_running()) return;
    if (!std::isfinite(frame_ms) || frame_ms <= 0.1f || frame_ms > 250.0f) return;

    phase_elapsed_sec_ += frame_ms * 0.001f;
    if (phase_elapsed_sec_ >= kWarmupDiscardSec) {
        current_samples_ms_.push_back(frame_ms);
    }

    if (phase_elapsed_sec_ >= kPhaseDurationSec) {
        if (phase_ == BenchmarkPhase::BaselineOff) {
            compute_stats(current_samples_ms_, off_avg_fps_, off_p95_ms_);
            current_samples_ms_.clear();
            phase_elapsed_sec_ = 0.0f;
            phase_ = BenchmarkPhase::ActiveOn;
        } else if (phase_ == BenchmarkPhase::ActiveOn) {
            compute_stats(current_samples_ms_, on_avg_fps_, on_p95_ms_);
            current_samples_ms_.clear();
            phase_elapsed_sec_ = 0.0f;
            phase_ = BenchmarkPhase::Completed;
            completed_event_pending_ = true;
        }
    }
}

float AbBenchmarkController::phase_remaining_sec() const noexcept {
    if (!is_running()) return 0.0f;
    return std::max(0.0f, kPhaseDurationSec - phase_elapsed_sec_);
}

bool AbBenchmarkController::consume_completed_event() noexcept {
    if (!completed_event_pending_) return false;
    completed_event_pending_ = false;
    return true;
}

void AbBenchmarkController::compute_stats(
    std::vector<float>& samples_ms, float& out_fps, float& out_p95_ms) noexcept {
    if (samples_ms.empty()) {
        out_fps = 0.0f;
        out_p95_ms = 0.0f;
        return;
    }
    double sum = 0.0;
    for (float v : samples_ms) sum += static_cast<double>(v);
    const float avg_ms = static_cast<float>(sum / static_cast<double>(samples_ms.size()));
    out_fps = (avg_ms > 0.01f) ? (1000.0f / avg_ms) : 0.0f;

    std::sort(samples_ms.begin(), samples_ms.end());
    const size_t idx95 = std::min(samples_ms.size() - 1, (samples_ms.size() * 95) / 100);
    out_p95_ms = samples_ms[idx95];
}

} // namespace a3perf
