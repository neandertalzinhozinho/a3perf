#include "rv4_engine_hooks.hpp"

#include "a3perf/job_system.hpp"
#include "a3perf/present_wait_timer.hpp"
#include "a3perf/logger.hpp"
#include "a3perf/usens_schedule.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <Psapi.h>
#include <intrin.h>

#include <MinHook.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <shared_mutex>
#include "a3perf/vis_batch.hpp"
#include <thread>
#include <vector>

namespace a3perf {

namespace {

using FnPrepareRenderCell = void(__fastcall*)(void* scene, void* pass_ctx, void* grid_cell);
using FnUpdateEntities    = void(__fastcall*)(void* world, void* focus_entity, float delta_t);
using FnSqfVmExecute      = bool(__fastcall*)(void* a1, void* a2, uint32_t a3, void* a4, void* a5);
using FnScriptVmSimulate  = bool(__fastcall*)(void* script_vm, float delta_t, float time_budget_sec);
using FnCSimDoWork        = void(__fastcall*)(void* job);
using FnTriggerMissionEH  = int64_t(__fastcall*)(void* world, uint32_t event_id, void* a3, void* a4);
using FnEhItemEvaluate    = void*(__fastcall*)(void* eh_code, void* out_ret, void* game_state);
using FnSimulateScripts   = void(__fastcall*)(void* world, float dt, float dt2);
using FnSimulateAI        = void(__fastcall*)(void* world, float dt);
using FnSimEntParallel    = void*(__fastcall*)(void* world, void* out_ret, double a3, void* a4);
using FnJobManagerWait    = int64_t(__fastcall*)(void* job_mgr, void* barrier);
using FnMainSimSensorList = int64_t(__fastcall*)(void* world, void* a2);
using FnSceneDraw         = int64_t(__fastcall*)(void* world, void* a2, void* a3, uint8_t a4, float a5);
using FnUsensUnitCallback = void(__fastcall*)(void* job_item);
using FnWorldUpdateSens   = void(__fastcall*)(void* world, float dt);
using FnQpcElapsedSec     = float(__fastcall*)(int64_t start_tick);
using FnAiBrainUpdSens    = char(__fastcall*)(void* ai_brain, float budget_sec);
using FnJobDescInit       = void(__fastcall*)(void* desc, void* vtbl, int32_t type, int32_t flags);
using FnJobEnqueue        = void(__fastcall*)(void* item_desc, void* desc);
using FnJobWake           = void(__fastcall*)(void* job_mgr, void* wake_list); // {void** begin; uint64 count}
using FnSliceItemInit     = void(__fastcall*)(void* item, void* range_pair, uint32_t ctx);
using FnSensorInsertA     = void*(__fastcall*)(void* a, void* b, void* c);
using FnSensorInsertB     = void(__fastcall*)(void* a, void* b);
using FnSensorVisQuery    = float(__fastcall*)(void* sensor_list, void* from, void* to, float param3);
using FnWorkerCtxInit     = int64_t(__fastcall*)(void* ctx_ptr, int32_t ctx_id, uint32_t queue_cap);
using FnWorkerThreadSpawn = uint8_t(__fastcall*)(void* thr_ptr, const char* name, void* ctx_ptr, void* loop_fn, uint32_t core_hint);
using FnGetWorkerCount    = uint32_t(__fastcall*)(void* unused);
using FnPostSimEntityCb   = void(__fastcall*)(void* ent_adj, float dt, uint32_t tier);
struct alignas(16) Rv4Pmf16 {
    FnPostSimEntityCb fn;
    int32_t this_offset;
    int32_t pad;
};
static_assert(sizeof(Rv4Pmf16) == 16, "Rv4Pmf16 must match 16-byte movups in sub_1413D5930");
using FnPostSimEntities   = void(__fastcall*)(void* world, float dt, const Rv4Pmf16* pmf);
using FnJobVisParSubmit   = void(__fastcall*)(void* subdiv_buf, const char* name, void* parent_sync, int32_t begin, int32_t end, void* ctx_pair);
using FnJobVisParItem     = int64_t(__fastcall*)(uint64_t* ctx_pair, uint64_t worker_id, uint32_t item_idx);
struct Rv4PtrSpan {
    void**   data;
    uint64_t count;
};
struct Rv4FunctorVtbl {
    void (__fastcall *invoke)(void* self, void** elem_ptr, int32_t* worker_idx);
    void* pad8;
    void (__fastcall *destroy)(void* self);
};
using FnNativeParallelFor = uint64_t(__fastcall*)(Rv4PtrSpan* span, void* functor);
using FnSimEntTierLoop    = uint8_t(__fastcall*)(void* list_ptr, void* ctx_ptr);
using FnSimEntTierItem    = void(__fastcall*)(void* ent, float dt, uint32_t tier);
using FnEntitySimStep     = void(__fastcall*)(void* ent, float dt, uint32_t tier);
using FnAiTargetSideUpd   = void(__fastcall*)(void* owner, void* target_info);
using FnWriteFile         = BOOL(WINAPI*)(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED);
using FnFlushFileBuffers  = BOOL(WINAPI*)(HANDLE);
using FnCheckPause        = bool(__fastcall*)();
using FnSubsys1970        = void(__fastcall*)(void* subsys, float delta_t, const Vec3* cam_pos);
using FnSubsys1978        = void(__fastcall*)(void* subsys);
using VfnSoundListener48  = void(__fastcall*)(void* sound_scene, const Vec3* pos, const void* vel, const Vec3* dir, const Vec3* up);
using VfnGetVisState1A8   = void*(__fastcall*)(void* entity);
using VfnUpdateEntityC50  = void(__fastcall*)(void* entity, uint8_t is_focus, float delta_t);

FnPrepareRenderCell g_orig_prepare_render = nullptr;
FnUpdateEntities    g_orig_update_entities = nullptr;
FnSqfVmExecute      g_orig_sqf_vm_execute = nullptr;
FnScriptVmSimulate  g_orig_script_vm_sim = nullptr;
FnCSimDoWork        g_orig_csim_dowork = nullptr;
FnTriggerMissionEH  g_orig_trigger_mission_eh = nullptr;
FnEhItemEvaluate    g_orig_eh_item_eval = nullptr;
FnSimulateScripts   g_orig_sim_scripts = nullptr;
FnSimulateAI        g_orig_sim_ai = nullptr;
FnSimEntParallel    g_orig_par_sim = nullptr;
FnJobManagerWait    g_orig_job_wait = nullptr;
FnMainSimSensorList g_orig_sensor_main = nullptr;
FnSceneDraw         g_orig_scene_draw = nullptr;
FnUsensUnitCallback g_orig_usens_unit = nullptr;
FnWorldUpdateSens   g_orig_world_update_sens = nullptr;
FnQpcElapsedSec     g_fn_qpc_elapsed_sec = nullptr;
FnAiBrainUpdSens    g_fn_aibrain_update_sensors = nullptr;
FnAiBrainUpdSens    g_orig_aibrain_hook = nullptr;
FnJobDescInit       g_fn_desc_init = nullptr;
FnJobEnqueue        g_fn_job_enqueue = nullptr;
FnJobWake           g_fn_job_wake = nullptr;
FnSliceItemInit     g_fn_slice_init = nullptr;
FnSensorInsertA     g_orig_insert_a = nullptr;
FnSensorInsertB     g_orig_insert_b = nullptr;
FnSensorVisQuery    g_orig_sensor_vis_query = nullptr;
void*               g_target_sensor_vis_query = nullptr;
std::shared_mutex   g_sensor_vis_matrix_rwlock;
FnAiTargetSideUpd   g_orig_ai_target_side_update = nullptr;
void*               g_target_ai_target_side_update = nullptr;
struct alignas(64) AiTargetSideShard {
    std::recursive_mutex mu;
};
AiTargetSideShard   g_ai_target_side_shards[64]{};
std::atomic<bool>   g_usens_in_flight{false};
bool                g_transplant_api_ready = false;
std::atomic<bool>   g_transplant_active{false};
constexpr size_t kSensorInsertShards = 64;
struct alignas(64) SensorInsertShard {
    std::mutex mu;
};
SensorInsertShard   g_sensor_insert_shards[kSensorInsertShards]{};
inline std::mutex& sensor_insert_mutex_for(void* target_list) noexcept {
    const size_t h = (reinterpret_cast<uintptr_t>(target_list) >> 6) & (kSensorInsertShards - 1u);
    return g_sensor_insert_shards[h].mu;
}
std::atomic<uint64_t> g_acc_usens_serial_ticks{0};
std::atomic<uint64_t> g_acc_usens_par12t_ticks{0};
std::atomic<uint64_t> g_acc_usens_split_calls{0};
UsensSchedule       g_usens_schedule;
FnWorkerCtxInit     g_fn_worker_ctx_init = nullptr;
FnWorkerThreadSpawn g_fn_worker_thread_spawn = nullptr;
void*               g_addr_enfworkshort_loop = nullptr;
FnGetWorkerCount    g_orig_get_worker_count = nullptr;
FnPostSimEntities   g_orig_post_sim_entities = nullptr;
FnJobVisParSubmit   g_orig_vis_par_submit = nullptr;
FnJobVisParItem     g_orig_vis_par_item = nullptr;
FnNativeParallelFor g_fn_native_parallel_for = nullptr;
FnSimEntTierLoop    g_orig_sim_ent_tier_loop = nullptr;
FnSimEntTierItem    g_fn_sim_ent_tier_item = nullptr;
void*               g_target_sim_ent_tier_loop = nullptr;
std::atomic<bool>   g_entsim_tripped{false};
std::atomic<uint64_t> g_entsim_fault_addr{0};
thread_local bool   tl_in_entsim_12t = false;
std::once_flag      g_native_veh_once;
void*               g_target_vis_par_submit = nullptr;
void*               g_target_vis_par_item = nullptr;
FnEntitySimStep     g_orig_entity_sim_step = nullptr;
void*               g_target_entity_sim_step = nullptr;
std::atomic<uint64_t> g_acc_entsim_lod_run{0};
std::atomic<uint64_t> g_acc_entsim_lod_skip{0};
std::atomic<bool>   g_cached_cam_valid{false};
Vec3                g_cached_cam_pos{}; // Escrito apenas na Main Thread em on_present_frame

// v0.9.16: Breakdown lock-free de JobManager::Wait (0x40A320) por RVA do caller (_ReturnAddress)
constexpr size_t kJobWaitBuckets = 8;
constexpr const char* kJobWaitBucketNames[kJobWaitBuckets] = {
    "uSens", "mtVehS", "snd", "jobVisPar", "aiTLiG", "sAAL_sligt", "CLPrep", "other"
};
std::atomic<uint64_t> g_acc_jobwait_buckets[kJobWaitBuckets]{};
float g_jobwait_log_timer_sec = 0.0f;

inline size_t classify_job_wait_caller_245(uintptr_t ret_rva) noexcept {
    if (ret_rva >= 0x13E3F00u && ret_rva <= 0x13E4050u) return 0; // uSens (0x13E2F10)
    if (ret_rva >= 0x13E5D80u && ret_rva <= 0x13E5EA0u) return 1; // mtVehS (0x13E5AF0)
    if (ret_rva >= 0x13E7450u && ret_rva <= 0x13E7560u) return 2; // snd (0x13E6E10)
    if (ret_rva >= 0x0163100u && ret_rva <= 0x0163220u) return 3; // jobVisPar (0x0162F70)
    if (ret_rva >= 0x07C6D00u && ret_rva <= 0x07C6E50u) return 4; // aiTLiGMng_task (0x07C65F0)
    if (ret_rva >= 0x154C800u && ret_rva <= 0x154DF00u) return 5; // sAAL / sligt (0x154C360/CDC0/DA50)
    if (ret_rva >= 0x184A300u && ret_rva <= 0x184A450u) return 6; // CLPrep (0x1849F30)
    return 7; // other
}

struct VisParChunkState {
    VisBatchWindow window;
    std::atomic<bool> overlap_reported{false};
    std::atomic<uint64_t> bounds{0};
    std::atomic<uint64_t> active_owner{0};
    std::atomic<uint64_t> active_deadline{0};
    std::atomic<uint32_t> active_chunks{0};
    std::atomic<uint64_t> acc_orig_items{0};
    std::atomic<uint64_t> acc_chunks_sent{0};
    std::atomic<uint64_t> acc_items_run{0};
    std::atomic<uint64_t> acc_early_breaks{0};
    std::atomic<uint64_t> acc_submits{0};
};
VisParChunkState    g_vis_par_state{};

// v0.9.8: redirecionamento RIP-relative das constantes +/-0.025f em World::SimulateEntities (0x13E5AF0)
// Quebra a espiral de sub-passos (4x-10x/frame sob carga pesada) preservando 100% da velocidade real do tempo.
struct SimSubstepPage {
    volatile float pos;
    volatile float neg;
};
struct SimSubstepPatchState {
    SimSubstepPage* page = nullptr;
    uint8_t* pos_disp_addr = nullptr;
    uint8_t* neg_disp_addr = nullptr;
    int32_t orig_pos_disp = 0;
    int32_t orig_neg_disp = 0;
    bool patched = false;
    float last_step = 0.025f;
};
SimSubstepPatchState g_substep_patch{};

void* alloc_near_exe(const uint8_t* exe_base, size_t exe_size) noexcept {
    const uintptr_t base_addr = reinterpret_cast<uintptr_t>(exe_base);
    const uintptr_t gran = 0x10000u; // 64 KB
    // Tenta logo apos a imagem do exe (ate +1.5 GB)
    const uintptr_t start_hi = (base_addr + exe_size + gran) & ~(gran - 1u);
    for (uintptr_t off = 0; off < 0x60000000ull; off += gran) {
        void* p = VirtualAlloc(reinterpret_cast<void*>(start_hi + off), 4096,
                               MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (p) return p;
    }
    // Fallback: antes da imagem do exe (ate -1.5 GB)
    const uintptr_t start_lo = (base_addr > gran) ? ((base_addr - gran) & ~(gran - 1u)) : 0;
    for (uintptr_t off = 0; off < 0x60000000ull && start_lo > off + gran; off += gran) {
        void* p = VirtualAlloc(reinterpret_cast<void*>(start_lo - off), 4096,
                               MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (p) return p;
    }
    return nullptr;
}

bool write_rip_disp32(uint8_t* disp_addr, int32_t new_disp) noexcept {
    DWORD old_prot = 0;
    if (!VirtualProtect(disp_addr, sizeof(int32_t), PAGE_EXECUTE_READWRITE, &old_prot)) {
        return false;
    }
    std::memcpy(disp_addr, &new_disp, sizeof(int32_t));
    FlushInstructionCache(GetCurrentProcess(), disp_addr, sizeof(int32_t));
    DWORD dummy = 0;
    VirtualProtect(disp_addr, sizeof(int32_t), old_prot, &dummy);
    return true;
}

void install_sim_substep_patch(bool sig_ok, Rv4BuildId build_id, const uint8_t* exe_base, size_t exe_size) noexcept {
    if (!sig_ok || build_id != Rv4BuildId::V222_154245 || g_substep_patch.patched || !exe_base) return;
    void* mem = alloc_near_exe(exe_base, exe_size);
    if (!mem) {
        Logger::instance().warn("RV4Hooks", "v0.9.8: falha ao alocar pagina near-exe para SimSubstep");
        return;
    }
    auto* page = reinterpret_cast<SimSubstepPage*>(mem);
    page->pos = 0.025f;
    page->neg = -0.025f;

    uint8_t* pos_insn = const_cast<uint8_t*>(exe_base + rv4_v245::kRvaSimSubstepPosInsn);
    uint8_t* neg_insn = const_cast<uint8_t*>(exe_base + rv4_v245::kRvaSimSubstepNegInsn);
    // movss xmm6, [rip+disp32] = 8 bytes (disp em +4, next_rip em +8)
    // movss xmm10, [rip+disp32] = 9 bytes (disp em +5, next_rip em +9)
    const int64_t d_pos = reinterpret_cast<intptr_t>(&page->pos) - reinterpret_cast<intptr_t>(pos_insn + 8);
    const int64_t d_neg = reinterpret_cast<intptr_t>(&page->neg) - reinterpret_cast<intptr_t>(neg_insn + 9);
    if (d_pos < INT32_MIN || d_pos > INT32_MAX || d_neg < INT32_MIN || d_neg > INT32_MAX) {
        VirtualFree(mem, 0, MEM_RELEASE);
        Logger::instance().warn("RV4Hooks", "v0.9.8: pagina fora do alcance RIP +/-2GB");
        return;
    }
    int32_t orig_pos = 0, orig_neg = 0;
    std::memcpy(&orig_pos, pos_insn + 4, sizeof(int32_t));
    std::memcpy(&orig_neg, neg_insn + 5, sizeof(int32_t));
    if (!write_rip_disp32(pos_insn + 4, static_cast<int32_t>(d_pos))) {
        VirtualFree(mem, 0, MEM_RELEASE);
        return;
    }
    if (!write_rip_disp32(neg_insn + 5, static_cast<int32_t>(d_neg))) {
        write_rip_disp32(pos_insn + 4, orig_pos);
        VirtualFree(mem, 0, MEM_RELEASE);
        return;
    }
    g_substep_patch.page = page;
    g_substep_patch.pos_disp_addr = pos_insn + 4;
    g_substep_patch.neg_disp_addr = neg_insn + 5;
    g_substep_patch.orig_pos_disp = orig_pos;
    g_substep_patch.orig_neg_disp = orig_neg;
    g_substep_patch.patched = true;
    g_substep_patch.last_step = 0.025f;
    Logger::instance().info("RV4Hooks",
        "v0.9.8 Patch SimSubstep Adaptativo instalado em 13E5AF0 (+0x13E5E28 / +0x13E5E45): quebra espiral dt>0.025s sem slow-motion");
}

void uninstall_sim_substep_patch() noexcept {
    if (!g_substep_patch.patched) return;
    write_rip_disp32(g_substep_patch.pos_disp_addr, g_substep_patch.orig_pos_disp);
    write_rip_disp32(g_substep_patch.neg_disp_addr, g_substep_patch.orig_neg_disp);
    if (g_substep_patch.page) {
        VirtualFree(g_substep_patch.page, 0, MEM_RELEASE);
    }
    g_substep_patch = {};
}

void update_sim_substep_adaptive(const SharedConfigPod& cfg, bool bypass, float avg_frame_ms) noexcept {
    if (!g_substep_patch.patched || !g_substep_patch.page) return;
    float desired = 0.025f;
    if (cfg.enabled != 0 && !bypass) {
        if (avg_frame_ms > 55.0f) {
            desired = 0.075f; // <18 FPS: max ~1.3x sub-steps em vez de 4x-10x
        } else if (avg_frame_ms > 28.0f) {
            desired = 0.050f; // 18-35 FPS: 20 Hz sub-steps em vez de 40 Hz (corta 13EBE20 pela metade)
        } else if (g_substep_patch.last_step > 0.025f && avg_frame_ms > 23.0f) {
            desired = 0.050f; // histerese para evitar oscilacao em ~38-42 FPS
        }
    }
    if (std::fabs(desired - g_substep_patch.last_step) > 0.001f) {
        g_substep_patch.page->pos = desired;
        g_substep_patch.page->neg = -desired;
        g_substep_patch.last_step = desired;
        char sbuf[128];
        std::snprintf(sbuf, sizeof(sbuf),
            "SimSubstep adaptativo -> %.3fs (%.1f Hz) | avg_frame=%.1fms",
            desired, 1.0f / desired, avg_frame_ms);
        Logger::instance().info("SimSubstep", sbuf);
    }
}
FnWriteFile         g_orig_write_file = nullptr;
FnFlushFileBuffers  g_orig_flush_file_buffers = nullptr;
void*               g_target_prepare_render = nullptr;
void*               g_target_update_entities = nullptr;
void*               g_target_sqf_vm_execute = nullptr;
void*               g_target_script_vm_sim = nullptr;
void*               g_target_csim_dowork = nullptr;
void*               g_target_trigger_mission_eh = nullptr;
void*               g_target_eh_item_eval = nullptr;
void*               g_target_sim_scripts = nullptr;
void*               g_target_sim_ai = nullptr;
void*               g_target_par_sim = nullptr;
void*               g_target_job_wait = nullptr;
void*               g_target_sensor_main = nullptr;
void*               g_target_scene_draw = nullptr;
void*               g_target_usens_unit = nullptr;
void*               g_target_world_update_sens = nullptr;
void*               g_target_get_worker_count = nullptr;
void*               g_target_post_sim_entities = nullptr;
void*               g_target_write_file = nullptr;
void*               g_target_flush_file = nullptr;

const uint8_t*      g_exe_base = nullptr;

// Tabela RVA ativa selecionada em install() pela build detectada (RE-0b).
// Campos zerados = não remapeados nesta build: hook/ponteiro correspondente fica desligado.
struct ActiveRv4Table {
    Rv4BuildId build = Rv4BuildId::Unknown;
    uint32_t prepare_render = 0, update_entities = 0, sqf_vm = 0, script_vm_sim = 0;
    uint32_t trigger_meh = 0, sim_scripts = 0, sim_ai = 0, par_sim = 0, job_wait = 0;
    uint32_t sensor_list = 0, scene_draw = 0, csim_dowork = 0, eh_item_eval = 0;
    uint32_t usens_cb = 0, world_sens = 0, qpc = 0, aibrain = 0;
    uint32_t worker_ctx = 0, worker_spawn = 0, enf_loop = 0, get_worker_count = 0;
    uint32_t pause_a = 0, pause_b = 0, subsys1970 = 0, subsys1978 = 0;
    uint32_t gworld = 0, gjobmanager_ptr = 0, sound_scene = 0, sound_gate = 0, pause_flag = 0, nil_vtbl = 0;
    uint32_t post_sim = 0;
    uint32_t desc_init = 0, job_enqueue = 0, job_wake = 0, slice_init = 0, slice_thunk = 0, insert_a = 0, insert_b = 0;
    uint32_t vis_par_submit = 0, vis_par_item = 0;
    uint32_t entity_sim_step = 0;
};
ActiveRv4Table g_active{};

ActiveRv4Table make_active_table(Rv4BuildId build) noexcept {
    ActiveRv4Table t{};
    t.build = build;
    if (build == Rv4BuildId::V222_154220) {
        t.prepare_render = rv4_v222::kRvaPrepareRenderCell;
        t.update_entities = rv4_v222::kRvaUpdateEntities;
        t.sqf_vm = rv4_v222::kRvaSqfVmExecute;
        t.script_vm_sim = rv4_v222::kRvaScriptVmSimulate;
        t.trigger_meh = rv4_v222::kRvaTriggerMissionEH;
        t.sim_scripts = rv4_v222::kRvaSimulateScripts;
        t.sim_ai = rv4_v222::kRvaSimulateAI;
        t.par_sim = rv4_v222::kRvaSimEntParallel;
        t.job_wait = rv4_v222::kRvaJobManagerWait;
        t.sensor_list = rv4_v222::kRvaMainSimSensorList;
        t.scene_draw = rv4_v222::kRvaSceneDraw;
        t.csim_dowork = rv4_v222::kRvaCSimDoWork;
        t.eh_item_eval = rv4_v222::kRvaEhItemEvaluate;
        t.usens_cb = rv4_v222::kRvaUsensUnitCallback;
        t.world_sens = rv4_v222::kRvaWorldUpdateSens;
        t.qpc = rv4_v222::kRvaQpcElapsedSec;
        t.aibrain = rv4_v222::kRvaAiBrainUpdSens;
        t.worker_ctx = rv4_v222::kRvaWorkerCtxInit;
        t.worker_spawn = rv4_v222::kRvaWorkerThreadSpawn;
        t.enf_loop = rv4_v222::kRvaEnfWorkShortLoop;
        t.get_worker_count = rv4_v222::kRvaGetWorkerCount;
        t.pause_a = rv4_v222::kRvaCheckPauseA;
        t.pause_b = rv4_v222::kRvaCheckPauseB;
        t.subsys1970 = rv4_v222::kRvaSubsys1970;
        t.subsys1978 = rv4_v222::kRvaSubsys1978;
        t.gworld = rv4_v222::kRvaGWorld;
        t.gjobmanager_ptr = rv4_v222::kRvaGJobManagerPtr;
        t.sound_scene = rv4_v222::kRvaGSoundScene;
        t.sound_gate = rv4_v222::kRvaSoundGate;
        t.pause_flag = rv4_v222::kRvaPauseFlag;
        t.nil_vtbl = rv4_v222::kRvaGameValueNilVtbl;
        t.post_sim = rv4_v222::kRvaPostSimEntities;
    } else if (build == Rv4BuildId::V222_154245) {
        // Só o remapeado com evidência (scan AOB 11/12/2026); restante fica 0 até o xref.
        t.prepare_render = rv4_v245::kRvaPrepareRenderCell;
        t.update_entities = rv4_v245::kRvaUpdateEntities;
        t.sqf_vm = rv4_v245::kRvaSqfVmExecute;
        t.script_vm_sim = rv4_v245::kRvaScriptVmSimulate;
        t.trigger_meh = rv4_v245::kRvaTriggerMissionEH;
        t.sim_scripts = rv4_v245::kRvaSimulateScripts;
        t.sim_ai = rv4_v245::kRvaSimulateAI;
        t.sensor_list = rv4_v245::kRvaMainSimSensorList;
        t.world_sens = rv4_v245::kRvaWorldUpdateSens;
        t.usens_cb = rv4_v245::kRvaUsensUnitCallback;
        t.aibrain = rv4_v245::kRvaAiBrainUpdSens;
        t.enf_loop = rv4_v245::kRvaEnfWorkShortLoop;
        t.get_worker_count = rv4_v245::kRvaGetWorkerCount;
        t.subsys1970 = rv4_v245::kRvaSubsys1970;
        t.subsys1978 = rv4_v245::kRvaSubsys1978;
        t.gworld = rv4_v245::kRvaGWorld;
        t.gjobmanager_ptr = rv4_v245::kRvaGJobManagerPtr;
        // RE-0c (11/12/2026): xref/decompilação — probes, som/pausa e QPC agora ativos na 154245.
        t.par_sim = rv4_v245::kRvaSimEntParallel;
        t.job_wait = rv4_v245::kRvaJobManagerWait;
        t.scene_draw = rv4_v245::kRvaSceneDraw;
        t.csim_dowork = rv4_v245::kRvaCSimDoWork;
        t.eh_item_eval = rv4_v245::kRvaEhItemEvaluate;
        t.qpc = rv4_v245::kRvaQpcElapsedSec;
        t.pause_a = rv4_v245::kRvaCheckPauseA;
        t.pause_b = rv4_v245::kRvaCheckPauseB;
        t.sound_scene = rv4_v245::kRvaGSoundScene;
        t.sound_gate = rv4_v245::kRvaSoundGate;
        t.pause_flag = rv4_v245::kRvaPauseFlag;
        t.post_sim = rv4_v245::kRvaPostSimEntities;
        t.worker_ctx = rv4_v245::kRvaWorkerCtxInit;
        t.worker_spawn = rv4_v245::kRvaWorkerThreadSpawn;
        t.desc_init = rv4_v245::kRvaJobDescInit;
        t.job_enqueue = rv4_v245::kRvaJobEnqueue;
        t.job_wake = rv4_v245::kRvaJobWake;
        t.slice_init = rv4_v245::kRvaSliceItemInit;
        t.slice_thunk = rv4_v245::kRvaSliceThunk;
        t.insert_a = rv4_v245::kRvaSensorInsertA;
        t.insert_b = rv4_v245::kRvaSensorInsertB;
        t.vis_par_submit = rv4_v245::kRvaJobVisParSubmit;
        t.vis_par_item = rv4_v245::kRvaJobVisParItem;
        t.entity_sim_step = rv4_v245::kRvaEntitySimStep;
        t.nil_vtbl = rv4_v245::kRvaGameValueNilVtbl;
    }
    return t;
}
size_t              g_exe_size = 0;
FnCheckPause        g_fn_pause_a = nullptr;
FnCheckPause        g_fn_pause_b = nullptr;
FnSubsys1970        g_fn_subsys_1970 = nullptr;
FnSubsys1978        g_fn_subsys_1978 = nullptr;

std::mutex          g_hook_mutex;
std::atomic<uint8_t> g_installed_mask{0};
std::atomic<uint32_t> g_main_tid{0};
std::atomic<uint32_t> g_frame_index{0};
std::atomic<bool>   g_bench_bypass{false};

// Seqlock-protected config copy so hooks never block on a mutex
std::atomic<uint32_t> g_cfg_seq{0};
SharedConfigPod     g_cfg_pod{};

AdaptiveRv4Controller g_adaptive;
AbBenchmarkController g_benchmark;
std::atomic<float>  g_pub_obj_dist_m{1400.0f};
std::atomic<float>  g_pub_shd_dist_m{180.0f};
std::atomic<uint8_t> g_pub_sim_stride{1};
std::atomic<bool>   g_pub_no_gain_rollback{false};
std::atomic<bool>   g_auto_scenedraw_cull{false};
std::atomic<uint32_t> g_frame_usens_dispatched{0};

// Per-frame accumulators (reset each Present) and published last-frame values
std::atomic<uint32_t> g_acc_cells_rendered{0};
std::atomic<uint32_t> g_acc_cells_culled{0};
std::atomic<uint32_t> g_acc_entities_updated{0};
std::atomic<uint32_t> g_acc_entities_throttled{0};

std::atomic<uint64_t> g_acc_sqf_qpc_ticks{0};
std::atomic<uint64_t> g_acc_sqf_sched_ticks{0};
std::atomic<uint64_t> g_acc_sqf_unsched_ticks{0};
std::atomic<uint64_t> g_acc_sqf_peak_ticks{0};
std::atomic<uint32_t> g_acc_sqf_calls{0};
std::atomic<uint32_t> g_acc_sqf_sched_clamps{0};
std::atomic<uint32_t> g_acc_vhc_parallel{0};
std::atomic<uint32_t> g_acc_vhc_def_kept{0};
std::atomic<uint32_t> g_acc_vhc_def_throt{0};
std::atomic<uint32_t> g_acc_rpt_async_writes{0};
std::atomic<uint64_t> g_acc_eachframe_qpc_ticks{0};
std::atomic<uint32_t> g_acc_eachframe_handlers{0};
std::atomic<uint32_t> g_acc_eachframe_skipped{0};
std::atomic<uint64_t> g_acc_probe_scripts{0};
std::atomic<uint64_t> g_acc_probe_sim_ai{0};
std::atomic<uint64_t> g_acc_probe_par_sim{0};
thread_local PresentWaitTimer tl_job_wait;
std::atomic<uint64_t> g_acc_probe_sensor_main{0};
std::atomic<uint64_t> g_acc_probe_scene_draw{0};
std::atomic<uint64_t> g_acc_usens_wall_ticks{0};
std::atomic<uint32_t> g_acc_usens_run{0};
std::atomic<uint32_t> g_acc_usens_skipped{0};
std::atomic<uint32_t> g_acc_ai_plan_clamps{0};
std::atomic<uint8_t>  g_probe_mask{0};
double                g_qpc_to_ms = 0.0;
std::atomic<float>    g_last_avg_frame_ms{16.6f};

std::atomic<uint32_t> g_last_cells_rendered{0};
std::atomic<uint32_t> g_last_cells_culled{0};
std::atomic<uint32_t> g_last_entities_updated{0};
std::atomic<uint32_t> g_last_entities_throttled{0};

std::atomic<float>    g_last_sqf_ms{0.0f};
std::atomic<float>    g_last_sqf_sched_ms{0.0f};
std::atomic<float>    g_last_sqf_unsched_ms{0.0f};
std::atomic<float>    g_last_sqf_peak_ms{0.0f};
std::atomic<uint32_t> g_last_sqf_calls{0};
std::atomic<uint32_t> g_last_sqf_sched_clamps{0};
std::atomic<uint32_t> g_last_vhc_parallel{0};
std::atomic<uint32_t> g_last_vhc_def_kept{0};
std::atomic<uint32_t> g_last_vhc_def_throt{0};
std::atomic<uint32_t> g_last_rpt_async_writes{0};
std::atomic<float>    g_last_eachframe_ms{0.0f};
std::atomic<uint32_t> g_last_eachframe_handlers{0};
std::atomic<uint32_t> g_last_eachframe_skipped{0};
std::atomic<float>    g_last_probe_scripts_ms{0.0f};
std::atomic<float>    g_last_probe_sim_ai_ms{0.0f};
std::atomic<float>    g_last_probe_par_sim_ms{0.0f};
std::atomic<float>    g_last_probe_job_wait_ms{0.0f};
std::atomic<float>    g_last_probe_sensor_main_ms{0.0f};
std::atomic<float>    g_last_probe_scene_draw_ms{0.0f};
std::atomic<float>    g_last_usens_wall_ms{0.0f};
std::atomic<uint32_t> g_last_usens_run{0};
std::atomic<uint32_t> g_last_usens_skipped{0};
std::atomic<uint32_t> g_last_ai_plan_clamps{0};
std::atomic<bool>     g_jobmgr_unlock_capable{false};
std::atomic<bool>     g_jobmgr_unlock_done{false};
std::atomic<uint32_t> g_jobmgr_workers_initial{0};
std::atomic<uint32_t> g_jobmgr_workers_active{0};
std::atomic<uint32_t> g_jobmgr_workers_added{0};
std::atomic<uint32_t> g_jobmgr_contexts_active{0};
thread_local bool     tl_in_par_sim = false;

SharedConfigPod read_cfg_lockfree() noexcept;

// v0.7.0: Async RPT I/O Offload queue (runs on CCX1 so Main Thread never stalls on .rpt disk writes)
struct AsyncRptChunk {
    HANDLE handle;
    std::vector<uint8_t> data;
};
std::atomic<HANDLE>     g_rpt_handle{INVALID_HANDLE_VALUE};
std::mutex              g_rpt_mutex;
std::condition_variable g_rpt_cv;
std::deque<AsyncRptChunk> g_rpt_queue;
size_t                  g_rpt_queued_bytes = 0;
std::atomic<bool>       g_rpt_worker_running{false};
std::thread             g_rpt_worker_thread;
constexpr size_t        kMaxRptQueuedBytes = 4u * 1024u * 1024u; // 4 MB cap

bool is_rpt_file_handle(HANDLE hFile) noexcept {
    if (hFile == nullptr || hFile == INVALID_HANDLE_VALUE) return false;
    if (GetFileType(hFile) != FILE_TYPE_DISK) return false;
    wchar_t path_buf[MAX_PATH]{};
    const DWORD len = GetFinalPathNameByHandleW(hFile, path_buf, MAX_PATH - 1, FILE_NAME_NORMALIZED);
    if (len < 4 || len >= MAX_PATH) return false;
    return std::towlower(path_buf[len - 4]) == L'.' &&
           std::towlower(path_buf[len - 3]) == L'r' &&
           std::towlower(path_buf[len - 2]) == L'p' &&
           std::towlower(path_buf[len - 1]) == L't';
}

void rpt_worker_loop() {
    // Steer RPT I/O writer to CCX1 (T6..T11) so it never touches Core 0 Main Thread
    DWORD_PTR pm = 0, sm = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm)) {
        const DWORD_PTR ccx1 = static_cast<DWORD_PTR>(0x0FC0u) & sm;
        if (ccx1 != 0) SetThreadAffinityMask(GetCurrentThread(), ccx1);
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);

    for (;;) {
        std::deque<AsyncRptChunk> batch;
        {
            std::unique_lock<std::mutex> lk(g_rpt_mutex);
            g_rpt_cv.wait(lk, []() {
                return !g_rpt_queue.empty() || !g_rpt_worker_running.load(std::memory_order_acquire);
            });
            if (g_rpt_queue.empty() && !g_rpt_worker_running.load(std::memory_order_acquire)) {
                break;
            }
            batch.swap(g_rpt_queue);
            g_rpt_queued_bytes = 0;
        }
        for (const auto& chunk : batch) {
            if (g_orig_write_file && chunk.handle != INVALID_HANDLE_VALUE && !chunk.data.empty()) {
                DWORD written = 0;
                g_orig_write_file(chunk.handle, chunk.data.data(),
                                  static_cast<DWORD>(chunk.data.size()), &written, nullptr);
            }
        }
    }
}

BOOL WINAPI hooked_write_file(HANDLE hFile, LPCVOID lpBuffer, DWORD nNumberOfBytesToWrite,
                              LPDWORD lpNumberOfBytesWritten, LPOVERLAPPED lpOverlapped) {
    if (lpOverlapped == nullptr && lpBuffer != nullptr &&
        nNumberOfBytesToWrite > 0 && nNumberOfBytesToWrite <= 65536 &&
        g_rpt_worker_running.load(std::memory_order_relaxed)) {
        HANDLE known_rpt = g_rpt_handle.load(std::memory_order_relaxed);
        bool match = (known_rpt != INVALID_HANDLE_VALUE && hFile == known_rpt);
        if (!match && known_rpt == INVALID_HANDLE_VALUE && is_rpt_file_handle(hFile)) {
            g_rpt_handle.compare_exchange_strong(known_rpt, hFile, std::memory_order_release);
            match = true;
        }
        if (match && !g_bench_bypass.load(std::memory_order_relaxed)) {
            const SharedConfigPod cfg = read_cfg_lockfree();
            if (cfg.enabled != 0 && cfg.async_rpt_enabled != 0) {
                bool enqueued = false;
                {
                    std::lock_guard<std::mutex> lk(g_rpt_mutex);
                    if (g_rpt_queued_bytes + nNumberOfBytesToWrite <= kMaxRptQueuedBytes) {
                        AsyncRptChunk chunk;
                        chunk.handle = hFile;
                        chunk.data.resize(nNumberOfBytesToWrite);
                        std::memcpy(chunk.data.data(), lpBuffer, nNumberOfBytesToWrite);
                        g_rpt_queued_bytes += nNumberOfBytesToWrite;
                        g_rpt_queue.push_back(std::move(chunk));
                        enqueued = true;
                    }
                }
                if (enqueued) {
                    g_rpt_cv.notify_one();
                    g_acc_rpt_async_writes.fetch_add(1, std::memory_order_relaxed);
                    if (lpNumberOfBytesWritten) *lpNumberOfBytesWritten = nNumberOfBytesToWrite;
                    return TRUE;
                }
            }
        }
    }
    return g_orig_write_file(hFile, lpBuffer, nNumberOfBytesToWrite, lpNumberOfBytesWritten, lpOverlapped);
}

BOOL WINAPI hooked_flush_file_buffers(HANDLE hFile) {
    const HANDLE known_rpt = g_rpt_handle.load(std::memory_order_relaxed);
    if (known_rpt != INVALID_HANDLE_VALUE && hFile == known_rpt &&
        !g_bench_bypass.load(std::memory_order_relaxed) &&
        g_rpt_worker_running.load(std::memory_order_relaxed)) {
        const SharedConfigPod cfg = read_cfg_lockfree();
        if (cfg.enabled != 0 && cfg.async_rpt_enabled != 0) {
            return TRUE; // Async worker handles batched disk writes on CCX1
        }
    }
    return g_orig_flush_file_buffers(hFile);
}

// Pure POD + SEH helper: runs inside RV4 parallel worker threads (cSim::DoWork +0x1388740)
// to filter distant non-critical entities out of the Main Thread deferred queue with zero Thread 0 cost.
void seh_vhc_filter_csim_deferred(const uint8_t* exe_base,
                                  void* job,
                                  uint32_t frame_idx,
                                  uint8_t stride,
                                  float near_dist_m,
                                  bool do_filter,
                                  uint32_t* out_parallel,
                                  uint32_t* out_kept,
                                  uint32_t* out_throt) noexcept {
    if (!exe_base || !job) return;
    __try {
        const uintptr_t j = reinterpret_cast<uintptr_t>(job);
        const int64_t chunk_cnt = *reinterpret_cast<const int64_t*>(j + 0x28u);
        int32_t def_cnt = *reinterpret_cast<const int32_t*>(j + 0x40u);
        if (chunk_cnt < 0 || chunk_cnt > 100000 || def_cnt < 0 || def_cnt > 100000) return;

        const uint32_t par = (chunk_cnt > def_cnt) ? static_cast<uint32_t>(chunk_cnt - def_cnt) : 0u;
        *out_parallel = par;

        if (!do_filter || stride <= 1u || def_cnt == 0) {
            *out_kept = static_cast<uint32_t>(def_cnt);
            *out_throt = 0u;
            return;
        }

        const uintptr_t gworld = *reinterpret_cast<const uintptr_t*>(exe_base + g_active.gworld);
        if (gworld < 0x10000u) {
            *out_kept = static_cast<uint32_t>(def_cnt);
            return;
        }
        const uintptr_t cam_frame = *reinterpret_cast<const uintptr_t*>(gworld + 0xDF0u);
        if (cam_frame < 0x10000u) {
            *out_kept = static_cast<uint32_t>(def_cnt);
            return;
        }
        const Vec3 cam_pos = *reinterpret_cast<const Vec3*>(cam_frame + 0x2Cu);
        if (!std::isfinite(cam_pos.x) || !std::isfinite(cam_pos.y) || !std::isfinite(cam_pos.z)) {
            *out_kept = static_cast<uint32_t>(def_cnt);
            return;
        }

        void** def_arr = *reinterpret_cast<void***>(j + 0x38u);
        if (!def_arr) {
            *out_kept = static_cast<uint32_t>(def_cnt);
            return;
        }

        const float near_sq = near_dist_m * near_dist_m;
        int32_t write_idx = 0;
        uint32_t throt = 0;

        for (int32_t i = 0; i < def_cnt; ++i) {
            void* ent = def_arr[i];
            if (!ent) continue;

            bool keep = true;
            const uintptr_t e_addr = reinterpret_cast<uintptr_t>(ent);
            const int32_t refcnt = *reinterpret_cast<const int32_t*>(e_addr + 0x08u);
            if (refcnt > 1) {
                const uintptr_t vtbl = *reinterpret_cast<const uintptr_t*>(e_addr);
                if (vtbl >= 0x10000u) {
                    auto vfn_get_vis = *reinterpret_cast<VfnGetVisState1A8 const*>(vtbl + 0x1A8u);
                    void* vis = vfn_get_vis(ent);
                    if (vis != nullptr) {
                        const Vec3 e_pos = *reinterpret_cast<const Vec3*>(reinterpret_cast<uintptr_t>(vis) + 0x2Cu);
                        if (std::isfinite(e_pos.x) && std::isfinite(e_pos.y) && std::isfinite(e_pos.z)) {
                            const float dx = e_pos.x - cam_pos.x;
                            const float dy = e_pos.y - cam_pos.y;
                            const float dz = e_pos.z - cam_pos.z;
                            const float dist_sq = dx * dx + dy * dy + dz * dz;
                            if (dist_sq > near_sq) {
                                const uint32_t slot_hash = static_cast<uint32_t>((e_addr >> 4) + frame_idx);
                                if ((slot_hash % stride) != 0u) {
                                    keep = false;
                                }
                            }
                        }
                    }
                }
            }

            if (keep) {
                def_arr[write_idx++] = ent;
            } else {
                // Mirror cSim::DoWork's `lock inc dword ptr [rax+8]` safely (refcnt > 1 guaranteed above)
                InterlockedDecrement(reinterpret_cast<volatile LONG*>(e_addr + 0x08u));
                ++throt;
            }
        }

        *reinterpret_cast<int32_t*>(j + 0x40u) = write_idx;
        *out_kept = static_cast<uint32_t>(write_idx);
        *out_throt = throt;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Leave native deferred queue untouched on any unexpected pointer layout
    }
}

void __fastcall hooked_csim_dowork(void* job) {
    // 1. Run native RV4 parallel simulation in this worker thread first
    g_orig_csim_dowork(job);

    // 2. Embedded Virtual HC: triage Main Thread deferred queue right here inside the worker thread!
    const SharedConfigPod cfg = read_cfg_lockfree();
    const bool bypass = g_bench_bypass.load(std::memory_order_relaxed);
    const bool rollback = g_pub_no_gain_rollback.load(std::memory_order_relaxed);
    const uint8_t stride = g_pub_sim_stride.load(std::memory_order_relaxed);
    const bool do_filter = (!bypass && !rollback && cfg.enabled != 0 && cfg.virtual_hc_enabled != 0 && stride > 1u);

    uint32_t par = 0, kept = 0, throt = 0;
    seh_vhc_filter_csim_deferred(
        g_exe_base, job, g_frame_index.load(std::memory_order_relaxed),
        stride, std::max(80.0f, cfg.virtual_hc_near_dist_m), do_filter,
        &par, &kept, &throt);

    g_acc_vhc_parallel.fetch_add(par, std::memory_order_relaxed);
    g_acc_vhc_def_kept.fetch_add(kept, std::memory_order_relaxed);
    g_acc_vhc_def_throt.fetch_add(throt, std::memory_order_relaxed);
}

thread_local uint32_t tl_sqf_depth = 0;

// v0.7.1: Live Top 5 SQF Offenders tracker (tracks scripts/expressions >= 0.40ms over 1-second windows)
constexpr size_t kSqfOffenderPoolSize = 48;
struct SqfOffenderAccum {
    char label[72]{};
    double total_ms = 0.0;
    float peak_ms = 0.0f;
    uint32_t calls = 0;
    uint8_t is_scheduled = 0;
    bool used = false;
};
std::mutex g_sqf_offender_mutex;
SqfOffenderAccum g_sqf_offender_acc[kSqfOffenderPoolSize]{};
float g_sqf_offender_window_sec = 0.0f;
uint32_t g_pub_sqf_offender_count = 0;
SqfOffenderEntry g_pub_sqf_offenders[kMaxSqfOffenders]{};

bool seh_try_read_rstring(uintptr_t rstr_ptr, char* out, size_t out_cap, bool* out_looks_like_path) noexcept {
    if (rstr_ptr < 0x10000u || rstr_ptr > 0x00007FFFFFFFFFFFu || !out || out_cap < 8) return false;
    __try {
        const int32_t refcnt = *reinterpret_cast<const int32_t*>(rstr_ptr + 0x00u);
        const uint64_t len   = *reinterpret_cast<const uint64_t*>(rstr_ptr + 0x08u);
        if (refcnt < 1 || refcnt > 5000000 || len < 4 || len > 131072) return false;

        const char* txt = reinterpret_cast<const char*>(rstr_ptr + 0x10u);
        // Quick ASCII printability check on first few bytes
        size_t check_n = (len < 12) ? static_cast<size_t>(len) : 12u;
        size_t printable = 0;
        for (size_t i = 0; i < check_n; ++i) {
            const unsigned char c = static_cast<unsigned char>(txt[i]);
            if (c == 0) break;
            if ((c >= 32 && c < 127) || c == '\t' || c == '\r' || c == '\n') ++printable;
        }
        if (printable * 4 < check_n * 3) return false;

        // Skip leading whitespace and `#line N ` directive if present
        size_t start = 0;
        const size_t max_scan = (len < 256) ? static_cast<size_t>(len) : 256u;
        while (start < max_scan && (txt[start] == ' ' || txt[start] == '\t' || txt[start] == '\r' || txt[start] == '\n')) {
            ++start;
        }
        if (start + 6 < max_scan && std::memcmp(txt + start, "#line ", 6) == 0) {
            start += 6;
            while (start < max_scan && txt[start] >= '0' && txt[start] <= '9') ++start;
            while (start < max_scan && (txt[start] == ' ' || txt[start] == '"')) ++start;
        }

        bool has_path_hint = false;
        size_t w = 0;
        for (size_t i = start; i < max_scan && w + 1 < out_cap; ++i) {
            const unsigned char c = static_cast<unsigned char>(txt[i]);
            if (c == 0) break;
            if (c == '"' && has_path_hint) break;
            if (c == '\\' || c == '/') has_path_hint = true;
            if (c == '\r' || c == '\n' || c == '\t') {
                if (w > 0 && out[w - 1] != ' ') out[w++] = ' ';
            } else if (c >= 32 && c < 127) {
                out[w++] = static_cast<char>(c);
            }
        }
        while (w > 0 && out[w - 1] == ' ') --w;
        if (w < 3) return false;
        out[w] = '\0';

        if (std::strstr(out, ".sqf") != nullptr || std::strstr(out, ".SQF") != nullptr ||
            std::strstr(out, ".fsm") != nullptr || std::strstr(out, ".hpp") != nullptr) {
            has_path_hint = true;
        }
        if (out_looks_like_path) *out_looks_like_path = has_path_hint;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void seh_extract_sqf_label(void* vm_ctx, void* game_state, char* out_buf, size_t out_cap) noexcept {
    if (!out_buf || out_cap < 8) return;
    out_buf[0] = '\0';
    __try {
        char best_fallback[72]{};
        if (vm_ctx != nullptr) {
            const uintptr_t vm = reinterpret_cast<uintptr_t>(vm_ctx);
            const int32_t stack_sz = *reinterpret_cast<const int32_t*>(vm + 0x10u);
            if (stack_sz > 0 && stack_sz <= 1024) {
                const uintptr_t* arr = *reinterpret_cast<const uintptr_t* const*>(vm + 0x08u);
                if (arr != nullptr) {
                    // Inspect top frame first, then root frame (arr[0]) for file path or expression
                    const int32_t indices[2] = { stack_sz - 1, 0 };
                    const int32_t n_idx = (stack_sz > 1) ? 2 : 1;
                    for (int k = 0; k < n_idx; ++k) {
                        const uintptr_t item = arr[indices[k]];
                        if (item < 0x10000u) continue;
                        for (uint32_t off = 0x18u; off <= 0x68u; off += 0x08u) {
                            const uintptr_t cand = *reinterpret_cast<const uintptr_t*>(item + off);
                            char tmp[72]{};
                            bool is_path = false;
                            if (seh_try_read_rstring(cand, tmp, sizeof(tmp), &is_path)) {
                                if (is_path) {
                                    std::strncpy(out_buf, tmp, out_cap - 1);
                                    out_buf[out_cap - 1] = '\0';
                                    return;
                                }
                                if (best_fallback[0] == '\0') {
                                    std::strncpy(best_fallback, tmp, sizeof(best_fallback) - 1);
                                }
                            }
                        }
                    }
                }
            }
        }
        if (best_fallback[0] != '\0') {
            std::strncpy(out_buf, best_fallback, out_cap - 1);
            out_buf[out_cap - 1] = '\0';
            return;
        }
        if (game_state != nullptr) {
            const uintptr_t gs = reinterpret_cast<uintptr_t>(game_state);
            const uintptr_t eval_ctx = *reinterpret_cast<const uintptr_t*>(gs + 0x268u);
            if (eval_ctx >= 0x10000u) {
                const uintptr_t rstr = *reinterpret_cast<const uintptr_t*>(eval_ctx + 0x28u);
                bool is_path = false;
                if (seh_try_read_rstring(rstr, out_buf, out_cap, &is_path)) {
                    return;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    if (out_buf[0] == '\0') {
        std::strncpy(out_buf, "<sqf_anonymous>", out_cap - 1);
        out_buf[out_cap - 1] = '\0';
    }
}

void record_sqf_offender(const char* label, double dt_ms, bool is_scheduled) noexcept {
    if (!label || label[0] == '\0' || dt_ms < 0.40) return;
    std::lock_guard<std::mutex> lk(g_sqf_offender_mutex);
    const uint8_t sched_flag = is_scheduled ? 1u : 0u;
    int empty_slot = -1;
    int min_slot = 0;
    double min_total = 1e18;

    for (size_t i = 0; i < kSqfOffenderPoolSize; ++i) {
        if (!g_sqf_offender_acc[i].used) {
            if (empty_slot < 0) empty_slot = static_cast<int>(i);
            continue;
        }
        if (g_sqf_offender_acc[i].is_scheduled == sched_flag &&
            std::strcmp(g_sqf_offender_acc[i].label, label) == 0) {
            g_sqf_offender_acc[i].total_ms += dt_ms;
            if (static_cast<float>(dt_ms) > g_sqf_offender_acc[i].peak_ms) {
                g_sqf_offender_acc[i].peak_ms = static_cast<float>(dt_ms);
            }
            ++g_sqf_offender_acc[i].calls;
            return;
        }
        if (g_sqf_offender_acc[i].total_ms < min_total) {
            min_total = g_sqf_offender_acc[i].total_ms;
            min_slot = static_cast<int>(i);
        }
    }

    const int dst = (empty_slot >= 0) ? empty_slot : min_slot;
    if (empty_slot < 0 && dt_ms <= min_total) return;

    auto& e = g_sqf_offender_acc[dst];
    std::strncpy(e.label, label, sizeof(e.label) - 1);
    e.label[sizeof(e.label) - 1] = '\0';
    e.total_ms = dt_ms;
    e.peak_ms = static_cast<float>(dt_ms);
    e.calls = 1;
    e.is_scheduled = sched_flag;
    e.used = true;
}

bool __fastcall hooked_sqf_vm_execute(void* a1, void* a2, uint32_t a3, void* a4, void* a5) {
    g_acc_sqf_calls.fetch_add(1, std::memory_order_relaxed);
    const uint32_t depth = tl_sqf_depth++;
    const bool is_scheduled = (a5 != nullptr) &&
        (*reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(a5) + 0x08u) != 0u);
    LARGE_INTEGER t0{};
    if (depth == 0) {
        QueryPerformanceCounter(&t0);
    }

    struct SqfTimingGuard {
        uint32_t depth;
        bool is_scheduled;
        LARGE_INTEGER t0;
        ~SqfTimingGuard() {
            --tl_sqf_depth;
            if (depth == 0) {
                LARGE_INTEGER t1{};
                QueryPerformanceCounter(&t1);
                const uint64_t dt = (t1.QuadPart > t0.QuadPart)
                    ? static_cast<uint64_t>(t1.QuadPart - t0.QuadPart)
                    : 0ull;
                g_acc_sqf_qpc_ticks.fetch_add(dt, std::memory_order_relaxed);
                if (is_scheduled) {
                    g_acc_sqf_sched_ticks.fetch_add(dt, std::memory_order_relaxed);
                } else {
                    g_acc_sqf_unsched_ticks.fetch_add(dt, std::memory_order_relaxed);
                }
                uint64_t cur_peak = g_acc_sqf_peak_ticks.load(std::memory_order_relaxed);
                while (dt > cur_peak &&
                       !g_acc_sqf_peak_ticks.compare_exchange_weak(cur_peak, dt, std::memory_order_relaxed)) {
                }
            }
        }
    } guard{depth, is_scheduled, t0};

    return g_orig_sqf_vm_execute(a1, a2, a3, a4, a5);
}

// v0.9.3: Master World::SimulateScripts (+0x13D4EF0) Native Budget Controller + QPC Probe.
// IDA Pro 9.3 proved parameter `budget_sec` (a3 / xmm2) governs RV4's unified priority-aged scheduler
// (sub_141380F00) across ALL 3 scheduled pools together: SQS (Type 1), SQF spawn/execVM (Type 2),
// AND AI FSMs (Type 3: danger.fsm, SCAI, FRAI, combat FSMs) — with zero starvation or diag_tickTime rebound!
void __fastcall hooked_probe_sim_scripts(void* world, float dt, float budget_sec) {
    float eff_budget = budget_sec;
    if (!g_bench_bypass.load(std::memory_order_relaxed) &&
        std::isfinite(budget_sec) && budget_sec > 0.0004f) {
        const SharedConfigPod cfg = read_cfg_lockfree();
        if (cfg.enabled != 0 && cfg.sqf_sched_limiter_enabled != 0) {
            const float target_ms = (cfg.target_fps >= 20.0f) ? (1000.0f / cfg.target_fps) : 16.67f;
            const float avg_ms = g_last_avg_frame_ms.load(std::memory_order_relaxed);
            if (avg_ms > target_ms * 1.03f) {
                const float cfg_ms = std::clamp(cfg.sqf_sched_budget_ms, 0.5f, 6.0f);
                // Scale proportionally under heavy frame deficit down to [0.75ms .. cfg_ms]
                const float overload = std::clamp((avg_ms - target_ms) / target_ms, 0.0f, 1.0f);
                const float min_ms = std::max(0.75f, cfg_ms * 0.45f);
                const float dyn_ms = cfg_ms - (cfg_ms - min_ms) * overload;
                const float cap_sec = dyn_ms * 0.001f;
                if (eff_budget > cap_sec) {
                    eff_budget = cap_sec;
                    g_acc_sqf_sched_clamps.fetch_add(1, std::memory_order_relaxed);
                }
            }
        }
    }
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    g_orig_sim_scripts(world, dt, eff_budget);
    QueryPerformanceCounter(&t1);
    if (t1.QuadPart > t0.QuadPart) {
        g_acc_probe_scripts.fetch_add(static_cast<uint64_t>(t1.QuadPart - t0.QuadPart), std::memory_order_relaxed);
    }
}

void __fastcall hooked_probe_sim_ai(void* world, float dt) {
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    g_orig_sim_ai(world, dt);
    QueryPerformanceCounter(&t1);
    if (t1.QuadPart > t0.QuadPart) {
        g_acc_probe_sim_ai.fetch_add(static_cast<uint64_t>(t1.QuadPart - t0.QuadPart), std::memory_order_relaxed);
    }
}

void* __fastcall hooked_probe_par_sim(void* world, void* out_ret, double a3, void* a4) {
    tl_in_par_sim = true;
    struct ParGuard { ~ParGuard() { tl_in_par_sim = false; } } guard;
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    void* ret = g_orig_par_sim(world, out_ret, a3, a4);
    QueryPerformanceCounter(&t1);
    if (t1.QuadPart > t0.QuadPart) {
        g_acc_probe_par_sim.fetch_add(static_cast<uint64_t>(t1.QuadPart - t0.QuadPart), std::memory_order_relaxed);
    }
    return ret;
}

uint32_t __fastcall hooked_get_worker_count(void* unused) {
    const uint32_t real_cnt = g_orig_get_worker_count(unused);
    const bool bypass = g_bench_bypass.load(std::memory_order_relaxed);
    if (bypass) {
        const uint32_t init_cnt = g_jobmgr_workers_initial.load(std::memory_order_relaxed);
        return (init_cnt > 0u) ? init_cnt : real_cnt;
    }
    // Never inflate beyond real boot worker count: RV4 consumers size (cnt + 1) arrays from GetWorkerCount.
    return real_cnt;
}

struct JobMgrUnlockResult {
    bool ok;
    uint32_t initial_workers;
    uint32_t active_workers;
    uint32_t added_workers;
    uint32_t active_contexts;
};

// Pure POD + SEH helper: inspects GJobManager's native boot-allocated enfWorkShort workers & contexts.
// CRITICAL (v0.9.2 zero-crash guarantee): RV4 subsystems (sub_141A28D30 & sub_141A06D40) pre-allocate
// fixed (bootWorkers + 1) * 328KB per-worker scratch buffers at boot (inside sub_1404002D0).
// Spawning extra enfWorkShort workers POST-boot gives them contextIdx >= bootWorkers+1, causing OOB
// writes in those 328KB buffers. Instead, Arma 3 must boot with -enableHT -cpuCount=<logicalCPUs>
// (which a3perf_launcher passes automatically) so sub_1404002D0 allocates ALL 11 native workers AND
// ALL 12 per-worker scratch buffers cleanly at millisecond 0 — zero crash risk!
JobMgrUnlockResult seh_unlock_gjobmanager(const uint8_t* exe_base, uint32_t logical_cpus) noexcept {
    JobMgrUnlockResult res{false, 0, 0, 0, 0};
    if (!exe_base || g_active.gjobmanager_ptr == 0) {
        return res;
    }
    __try {
        const uintptr_t mgr = *reinterpret_cast<const uintptr_t*>(exe_base + g_active.gjobmanager_ptr);
        if (mgr < 0x10000u) return res;

        const uint32_t cur_short = *reinterpret_cast<const uint32_t*>(mgr + 6184u);
        const uint32_t cur_total_ctx = *reinterpret_cast<const uint32_t*>(mgr + 6188u);
        const uint32_t queue_cap = *reinterpret_cast<const uint32_t*>(mgr + 6192u);
        if (cur_short < 1u || cur_short > 16u || cur_total_ctx < cur_short || cur_total_ctx > 20u ||
            queue_cap < 64u || queue_cap > 65536u) {
            return res;
        }

        res.initial_workers = cur_short;
        res.active_workers = cur_short;
        res.added_workers = 0;
        res.active_contexts = cur_total_ctx;
        res.ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        res.ok = false;
    }
    (void)logical_cpus;
    return res;
}

void try_unlock_gjobmanager_once() noexcept {
    if (g_jobmgr_unlock_done.load(std::memory_order_acquire)) {
        return;
    }
    if (!g_jobmgr_unlock_capable.load(std::memory_order_acquire) && g_active.gjobmanager_ptr == 0) {
        return;
    }
    const SharedConfigPod cfg = read_cfg_lockfree();
    if (cfg.enabled == 0 || cfg.jobmgr_unlock_enabled == 0) return;

    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const uint32_t logical_cpus = (si.dwNumberOfProcessors > 0) ? si.dwNumberOfProcessors : 6u;
    const uint32_t desired_short = (logical_cpus > 2u) ? std::min<uint32_t>(logical_cpus - 1u, 15u) : 1u;
    const auto r = seh_unlock_gjobmanager(g_exe_base, logical_cpus);
    if (r.ok) {
        g_jobmgr_workers_initial.store(r.initial_workers, std::memory_order_relaxed);
        g_jobmgr_workers_active.store(r.active_workers, std::memory_order_relaxed);
        g_jobmgr_workers_added.store(r.added_workers, std::memory_order_relaxed);
        g_jobmgr_contexts_active.store(r.active_contexts, std::memory_order_relaxed);
        g_jobmgr_unlock_done.store(true, std::memory_order_release);
        char msg[256];
        if (r.active_workers >= desired_short) {
            std::snprintf(msg, sizeof(msg),
                          "CPU 100%% DESTRAVADA NO BOOT (Zero-Crash)! GJobManager: %u/%u enfWorkShort nativos | Contextos: %u/20 | 24 micro-chunks ativos (CPU %uT)",
                          r.active_workers, desired_short, r.active_contexts, logical_cpus);
            Logger::instance().info("CPUUnlock", msg);
        } else {
            std::snprintf(msg, sizeof(msg),
                          "Modo Seguro (Zero-Crash): GJobManager iniciou com %u/%u workers (sem -enableHT -cpuCount=%u). Ative Hyper-Threading/CPU Count=%u no Launcher ou inicie via a3perf_launcher para destravar %u workers nativos!",
                          r.active_workers, desired_short, logical_cpus, logical_cpus, desired_short);
            Logger::instance().warn("CPUUnlock", msg);
        }
    }
}

int64_t __fastcall hooked_probe_job_wait(void* job_mgr, void* barrier) {
    const uint32_t main_tid = g_main_tid.load(std::memory_order_relaxed);
    PresentWaitTimer::Scope scope(tl_job_wait, main_tid, GetCurrentThreadId());
    if (!scope) {
        return g_orig_job_wait(job_mgr, barrier);
    }
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const int64_t ret = g_orig_job_wait(job_mgr, barrier);
    QueryPerformanceCounter(&t1);
    scope.finish(t0.QuadPart, t1.QuadPart);
    if (t1.QuadPart > t0.QuadPart && g_exe_base != nullptr && g_active.build == Rv4BuildId::V222_154245) {
        const uintptr_t ret_addr = reinterpret_cast<uintptr_t>(_ReturnAddress());
        const uintptr_t base_addr = reinterpret_cast<uintptr_t>(g_exe_base);
        if (ret_addr > base_addr && (ret_addr - base_addr) < g_exe_size) {
            const size_t b = classify_job_wait_caller_245(ret_addr - base_addr);
            g_acc_jobwait_buckets[b].fetch_add(static_cast<uint64_t>(t1.QuadPart - t0.QuadPart), std::memory_order_relaxed);
        }
    }
    return ret;
}

int64_t __fastcall hooked_probe_sensor_main(void* world, void* a2) {
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const int64_t ret = g_orig_sensor_main(world, a2);
    QueryPerformanceCounter(&t1);
    if (t1.QuadPart > t0.QuadPart) {
        g_acc_probe_sensor_main.fetch_add(static_cast<uint64_t>(t1.QuadPart - t0.QuadPart), std::memory_order_relaxed);
    }
    return ret;
}

int64_t __fastcall hooked_probe_scene_draw(void* world, void* a2, void* a3, uint8_t a4, float a5) {
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const int64_t ret = g_orig_scene_draw(world, a2, a3, a4, a5);
    QueryPerformanceCounter(&t1);
    if (t1.QuadPart > t0.QuadPart) {
        g_acc_probe_scene_draw.fetch_add(static_cast<uint64_t>(t1.QuadPart - t0.QuadPart), std::memory_order_relaxed);
    }
    return ret;
}

// v0.9.0: Native RV4 Engine Bridge — Adaptive AI Sensor (uSens) & Subgroup Plan Budget
// Replaces Bohemia's hardcoded 7.0ms (0.007f) cap in sub_14139CCC0 and clamps GWorld+0x2C88
// while keeping highest-priority combat/nearby AIs running first (RV4 sorts by priority beforehand).
void __fastcall hooked_usens_unit_callback(void* job_item) {
    if (!job_item || !g_fn_qpc_elapsed_sec || !g_fn_aibrain_update_sensors ||
        g_bench_bypass.load(std::memory_order_relaxed)) {
        g_orig_usens_unit(job_item);
        return;
    }
    const SharedConfigPod cfg = read_cfg_lockfree();
    if (cfg.enabled == 0 || cfg.usens_bridge_enabled == 0) {
        g_orig_usens_unit(job_item);
        return;
    }

    const float target_ms = (cfg.target_fps >= 20.0f) ? (1000.0f / cfg.target_fps) : 16.67f;
    const float avg_ms = g_last_avg_frame_ms.load(std::memory_order_relaxed);
    float budget_sec = 0.007f; // Stock 7.0ms when already >= target FPS
    if (avg_ms > target_ms * 1.03f) {
        budget_sec = std::clamp(cfg.usens_budget_ms, 0.5f, 7.0f) * 0.001f;
    }

    const uintptr_t p = reinterpret_cast<uintptr_t>(job_item);
    void* unit = *reinterpret_cast<void* const*>(p + 0x08u);
    const int64_t start_tick = *reinterpret_cast<const int64_t*>(p + 0x10u);
    const float priority = *reinterpret_cast<const float*>(p + 0x18u);
    const float elapsed = g_fn_qpc_elapsed_sec(start_tick);
    const uint32_t order = g_frame_usens_dispatched.fetch_add(1u, std::memory_order_relaxed);
    // v0.9.15 fix: pass exact remaining budget in XMM1 (`float budget_sec`) to sub_1415B24E0(unit, budget_sec)
    // so internal LOS scan hysteresis `(2*dt + rem*200 > 1.0)` works properly without straggler explosion.
    const bool capturing = UsensCaptureScope::active();
    float unit_budget_sec = 0.0f;
    if (capturing) {
        g_fn_aibrain_update_sensors(unit, budget_sec);
    } else if (compute_usens_unit_budget_sec(budget_sec, priority, elapsed, order, &unit_budget_sec)) {
        g_acc_usens_run.fetch_add(1, std::memory_order_relaxed);
        g_fn_aibrain_update_sensors(unit, unit_budget_sec);
    } else {
        g_acc_usens_skipped.fetch_add(1, std::memory_order_relaxed);
    }
}

// EXP-1 permanece em quarentena. O pool histórico não autoriza o despacho.
std::atomic<bool> g_transplant_tripped{false}; // breaker: fault em worker -> desliga na sessão
std::atomic<uint64_t> g_fault_addr{0};
thread_local bool tl_in_transplant_aibrain = false;
// VEH diagnostico: grava endereco do fault apenas no contexto AiBrain transplantado (x64 nao tem _exception_info).
LONG WINAPI transplant_fault_veh(EXCEPTION_POINTERS* info) noexcept {
    if ((tl_in_transplant_aibrain || tl_in_entsim_12t) && info && info->ExceptionRecord &&
        info->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
        const uint64_t addr = reinterpret_cast<uint64_t>(info->ExceptionRecord->ExceptionAddress);
        if (tl_in_transplant_aibrain) g_fault_addr.store(addr, std::memory_order_relaxed);
        if (tl_in_entsim_12t) g_entsim_fault_addr.store(addr, std::memory_order_relaxed);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}


char __fastcall hooked_aibrain(void* unit, float budget_sec) {
    if (UsensCaptureScope::capture(unit)) return 0;
    return g_orig_aibrain_hook(unit, budget_sec);
}

void* __fastcall hooked_sensor_insert_a(void* a, void* b, void* c) {
    if (g_transplant_active.load(std::memory_order_relaxed)) {
        std::lock_guard<std::mutex> lk(sensor_insert_mutex_for(a));
        return g_orig_insert_a(a, b, c);
    }
    return g_orig_insert_a(a, b, c);
}

void __fastcall hooked_sensor_insert_b(void* a, void* b) {
    if (g_transplant_active.load(std::memory_order_relaxed)) {
        std::lock_guard<std::mutex> lk(sensor_insert_mutex_for(a));
        g_orig_insert_b(a, b);
        return;
    }
    g_orig_insert_b(a, b);
}

bool sensor_vis_needs_write_seh(const void* from, const void* to) noexcept {
    if (!from || !to) return true;
    __try {
        const int32_t row_id = *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(from) + 0xC40u);
        const int32_t col_id = *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(to) + 0x670u);
        return (row_id < 0) || (col_id < 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true;
    }
}

float __fastcall hooked_sensor_vis_query(void* sensor_list, void* from, void* to, float param3) {
    if (!g_transplant_active.load(std::memory_order_relaxed)) {
        return g_orig_sensor_vis_query(sensor_list, from, to, param3);
    }
    if (sensor_vis_needs_write_seh(from, to)) {
        std::unique_lock<std::shared_mutex> lk(g_sensor_vis_matrix_rwlock);
        return g_orig_sensor_vis_query(sensor_list, from, to, param3);
    }
    std::shared_lock<std::shared_mutex> lk(g_sensor_vis_matrix_rwlock);
    return g_orig_sensor_vis_query(sensor_list, from, to, param3);
}

void __fastcall hooked_ai_target_side_update(void* owner, void* target_info) {
    if (!g_transplant_active.load(std::memory_order_relaxed)) {
        g_orig_ai_target_side_update(owner, target_info);
        return;
    }
    const size_t shard = (reinterpret_cast<uintptr_t>(owner) >> 6) & 63u;
    std::lock_guard<std::recursive_mutex> lk(g_ai_target_side_shards[shard].mu);
    g_orig_ai_target_side_update(owner, target_info);
}

// Helper SEH isolado (sem C++ EH/objetos na mesma função — MSVC C2712/C2713).
bool call_aibrain_seh(void* unit, float budget_sec, uint32_t* out_code = nullptr, uint64_t* out_addr = nullptr) noexcept {
    tl_in_transplant_aibrain = true;
    __try {
        g_orig_aibrain_hook(unit, budget_sec);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        tl_in_transplant_aibrain = false;
        if (out_code) *out_code = static_cast<uint32_t>(_exception_code());
        if (out_addr) *out_addr = g_fault_addr.load(std::memory_order_relaxed);
        return false;
    }
    tl_in_transplant_aibrain = false;
    return true;
}

// Retorna: 0 = não submetido (fallback sequencial), 1 = processado.
// Rejeitar o lote antes de rotacionar ou executar qualquer unidade. O retorno
// de begin() escolhe a prioridade e não autoriza a execução concorrente.
int try_submit_sensor_transplant(void* world, std::vector<void*>& units) noexcept {
    const size_t total = units.size();
    const bool use_native_12t = (g_fn_native_parallel_for != nullptr);
    if (total < 16 || !g_orig_aibrain_hook || !use_native_12t ||
        !UsensSchedule::distinct_capture(units)) {
        g_usens_schedule.reset();
        return 0;
    }
    std::vector<UsensUnitState> done(total);
    std::atomic<uint32_t> rejected{0};
    std::atomic<uint32_t> faults{0};
    std::atomic<uint32_t> fault_code{0};
    std::atomic<uint64_t> fault_addr{0};
    std::atomic<uint64_t> fault_unit{0};
    std::atomic<uint64_t> fault_index{UINT64_MAX};
    std::atomic<uint32_t> worker_mask{0};
    {
        std::call_once(g_native_veh_once, []() {
            AddVectoredExceptionHandler(1, &transplant_fault_veh);
        });
        // v0.9.12: rotacao round-robin justa + deadline de parede nos 12 threads
        // (evita processar 100% das 84 unidades sem teto = ~300 thread-ms/frame = 26ms parede).
        static std::atomic<uint64_t> s_rr_cursor{0};
        const size_t rr_off = static_cast<size_t>(s_rr_cursor.load(std::memory_order_relaxed) % total);
        if (rr_off > 0 && rr_off < total) {
            std::rotate(units.begin(), units.begin() + static_cast<std::ptrdiff_t>(rr_off), units.end());
        }
        const SharedConfigPod cfg_now = read_cfg_lockfree();
        const float wall_budget_ms = std::clamp(cfg_now.usens_budget_ms * 1.6f, 2.0f, 7.0f);
        const double ticks_per_ms = (g_qpc_to_ms > 0.0) ? (1.0 / g_qpc_to_ms) : 10000.0;
        static std::vector<uint64_t> unit_ticks;
        bool use_priority = false;
        try {
            unit_ticks.assign(total, 0);
            use_priority = g_usens_schedule.begin(world, units, ticks_per_ms);
        } catch (...) {
            unit_ticks.clear();
            g_usens_schedule.reset();
        }
        std::atomic<size_t> next_priority{0};
        LARGE_INTEGER start_qpc{};
        QueryPerformanceCounter(&start_qpc);
        const int64_t deadline_qpc = start_qpc.QuadPart + static_cast<int64_t>(wall_budget_ms * ticks_per_ms);

        std::atomic<uint32_t> ran_count{0};
        std::atomic<uint32_t> skip_count{0};
        std::atomic<uint64_t> max_unit_ticks{0};
        struct UsensNativeFunctor {
            const Rv4FunctorVtbl* vtbl;
            void** base_ptr;
            UsensUnitState* done_arr;
            uint64_t* unit_ticks;
            std::atomic<size_t>* next_priority;
            size_t total;
            int64_t deadline_qpc;
            std::atomic<uint32_t>* ran_count;
            std::atomic<uint32_t>* skip_count;
            std::atomic<uint64_t>* max_unit_ticks;
            std::atomic<uint32_t>* faults;
            std::atomic<uint32_t>* fault_code;
            std::atomic<uint64_t>* fault_addr;
            std::atomic<uint64_t>* fault_unit;
            std::atomic<uint64_t>* fault_index;
            std::atomic<uint32_t>* worker_mask;
            std::atomic<uint32_t>* rejected;
        };
        static const Rv4FunctorVtbl kVtbl = {
            [](void* self_raw, void** elem_ptr, int32_t* worker_idx) {
                auto* s = static_cast<UsensNativeFunctor*>(self_raw);
                if (worker_idx) {
                    s->worker_mask->fetch_or(1u << (static_cast<uint32_t>(*worker_idx) & 31u), std::memory_order_relaxed);
                }
                if (!elem_ptr) {
                    s->rejected->fetch_add(1, std::memory_order_relaxed);
                    return;
                }
                // The native worker's slice need not start at index zero. Claim a
                // unique queue index in priority mode and use it for all outcomes.
                const size_t idx = s->next_priority
                    ? s->next_priority->fetch_add(1, std::memory_order_relaxed)
                    : static_cast<size_t>(elem_ptr - s->base_ptr);
                if (idx >= s->total || !s->done_arr[idx].claim()) {
                    s->rejected->fetch_add(1, std::memory_order_relaxed);
                    return;
                }
                void* unit = s->base_ptr[idx];
                if (!unit) {
                    s->done_arr[idx].finish(UsensUnitState::Skipped);
                    return;
                }
                // Verifica deadline de parede antes de iniciar nova unidade.
                LARGE_INTEGER now_qpc{};
                QueryPerformanceCounter(&now_qpc);
                if (now_qpc.QuadPart > s->deadline_qpc) {
                    s->skip_count->fetch_add(1, std::memory_order_relaxed);
                    s->done_arr[idx].finish(UsensUnitState::Skipped);
                    return;
                }
                uint32_t code = 0;
                uint64_t addr = 0;
                const float rem_sec = std::clamp(
                    static_cast<float>(s->deadline_qpc - now_qpc.QuadPart) * static_cast<float>(g_qpc_to_ms * 0.001),
                    0.00025f, 0.0035f);
                if (!call_aibrain_seh(unit, rem_sec, &code, &addr)) {
                    uint32_t expected = 0;
                    if (s->fault_code->compare_exchange_strong(expected, code)) {
                        s->fault_addr->store(addr, std::memory_order_relaxed);
                        s->fault_unit->store(reinterpret_cast<uint64_t>(unit), std::memory_order_relaxed);
                        s->fault_index->store(static_cast<uint64_t>(idx), std::memory_order_relaxed);
                    }
                    s->faults->fetch_add(1, std::memory_order_relaxed);
                    s->done_arr[idx].finish(UsensUnitState::Fault);
                    return;
                }
                LARGE_INTEGER end_qpc{};
                QueryPerformanceCounter(&end_qpc);
                const uint64_t dt_u = (end_qpc.QuadPart > now_qpc.QuadPart)
                                          ? static_cast<uint64_t>(end_qpc.QuadPart - now_qpc.QuadPart) : 0u;
                if (s->unit_ticks) s->unit_ticks[idx] = std::max<uint64_t>(dt_u, 1u);
                uint64_t prev_max = s->max_unit_ticks->load(std::memory_order_relaxed);
                while (dt_u > prev_max &&
                       !s->max_unit_ticks->compare_exchange_weak(prev_max, dt_u, std::memory_order_relaxed)) {}
                s->ran_count->fetch_add(1, std::memory_order_relaxed);
                g_acc_usens_run.fetch_add(1, std::memory_order_relaxed);
                s->done_arr[idx].finish(UsensUnitState::Completed);
            },
            nullptr,
            [](void*) {} // stack functor: no-op destroy
        };
        UsensNativeFunctor fn{
            &kVtbl, units.data(), done.data(), unit_ticks.empty() ? nullptr : unit_ticks.data(),
            use_priority ? &next_priority : nullptr, total, deadline_qpc,
            &ran_count, &skip_count, &max_unit_ticks,
            &faults, &fault_code, &fault_addr, &fault_unit, &fault_index, &worker_mask, &rejected
        };
        Rv4PtrSpan span{ units.data(), static_cast<uint64_t>(total) };
        g_fn_native_parallel_for(&span, &fn);

        // The native join owns callback lifetime. Validate before consuming timings.
        const UsensBatchAudit audit(done);
        const auto invalid = rejected.load(std::memory_order_relaxed);
        const auto ran_now = ran_count.load(std::memory_order_relaxed);
        const auto skip_now = skip_count.load(std::memory_order_relaxed);
        const auto errors = faults.load(std::memory_order_relaxed);
        const bool publish = audit.publishable(invalid, ran_now, skip_now, errors);
        static UsensSchedule::Frame schedule_window{};
        static uint32_t priority_submits = 0;
        if (!publish) {
            g_usens_schedule.reset();
            schedule_window = {};
            priority_submits = 0;
            if (!errors) g_transplant_tripped.store(true, std::memory_order_release);
            char message[192];
            std::snprintf(message, sizeof(message),
                          "EXP-1 batch discarded: rejected=%u pending=%u running=%u completed=%u/%u skipped=%u/%u faults=%u",
                          invalid, audit.pending, audit.running, audit.completed, ran_now, audit.skipped, skip_now, errors);
            Logger::instance().error("RV4Hooks", message);
        } else if (!unit_ticks.empty()) {
            const auto sample = g_usens_schedule.finish(units, unit_ticks);
            schedule_window.eligible += sample.eligible;
            schedule_window.predictable += sample.predictable;
            schedule_window.completed += sample.completed;
            schedule_window.expensive_promoted += sample.expensive_promoted;
            schedule_window.overdue_promoted += sample.overdue_promoted;
            schedule_window.interval_count += sample.interval_count;
            schedule_window.interval_sum += sample.interval_sum;
            schedule_window.interval_max = std::max(schedule_window.interval_max, sample.interval_max);
            schedule_window.pending_max = std::max(schedule_window.pending_max, sample.pending_max);
            for (size_t i = 0; i < sample.durations.size(); ++i) {
                schedule_window.durations[i] += sample.durations[i];
            }
            if (use_priority) ++priority_submits;
        }

        if (publish && skip_now > 0) {
            s_rr_cursor.fetch_add(ran_now > 0 ? ran_now : 12u, std::memory_order_relaxed);
        }

        static std::atomic<uint64_t> s_native_calls{0};
        static std::atomic<uint32_t> s_accum_wmask{0};
        static std::atomic<uint64_t> s_accum_ran{0};
        static std::atomic<uint64_t> s_accum_skip{0};
        static std::atomic<uint64_t> s_accum_max_unit{0};
        s_accum_wmask.fetch_or(worker_mask.load(std::memory_order_relaxed), std::memory_order_relaxed);
        s_accum_ran.fetch_add(ran_now, std::memory_order_relaxed);
        s_accum_skip.fetch_add(skip_now, std::memory_order_relaxed);
        {
            const uint64_t mu = max_unit_ticks.load(std::memory_order_relaxed);
            uint64_t pm = s_accum_max_unit.load(std::memory_order_relaxed);
            while (mu > pm && !s_accum_max_unit.compare_exchange_weak(pm, mu, std::memory_order_relaxed)) {}
        }
        const uint64_t nc = s_native_calls.fetch_add(1, std::memory_order_relaxed) + 1;
        if (nc == 1 || (nc % 40) == 0) {
            const uint32_t wm = s_accum_wmask.exchange(0, std::memory_order_relaxed);
            uint32_t wcnt = 0;
            for (uint32_t b = wm; b; b &= (b - 1)) ++wcnt;
            const uint64_t sc = g_acc_usens_split_calls.exchange(0, std::memory_order_relaxed);
            const uint64_t st = g_acc_usens_serial_ticks.exchange(0, std::memory_order_relaxed);
            const uint64_t pt = g_acc_usens_par12t_ticks.exchange(0, std::memory_order_relaxed);
            const uint64_t ar = s_accum_ran.exchange(0, std::memory_order_relaxed);
            const uint64_t as = s_accum_skip.exchange(0, std::memory_order_relaxed);
            const uint64_t amu = s_accum_max_unit.exchange(0, std::memory_order_relaxed);
            const uint64_t denom = (nc == 1) ? 1u : 40u;
            const double inv = (sc > 0) ? (g_qpc_to_ms / static_cast<double>(sc)) : 0.0;
            char nbuf[256];
            std::snprintf(nbuf, sizeof(nbuf),
                "v0.9.14 uSens Native 12T (deadline=%.1fms): calls=%llu ran=%llu/%zu skip=%llu workers=%u (mask=0x%04X) serial=%.2fms par12t=%.2fms max_u=%.2fms faults=%u",
                wall_budget_ms, static_cast<unsigned long long>(nc),
                static_cast<unsigned long long>(ar / denom), total,
                static_cast<unsigned long long>(as / denom),
                wcnt, wm,
                static_cast<double>(st) * inv, static_cast<double>(pt) * inv,
                static_cast<double>(amu) * g_qpc_to_ms,
                faults.load(std::memory_order_relaxed));
            Logger::instance().info("UsensNative12T", nbuf);
            const auto& s = schedule_window;
            const double mean_interval = s.interval_count > 0
                ? static_cast<double>(s.interval_sum) / s.interval_count : 0.0;
            char schedule_buf[320];
            std::snprintf(schedule_buf, sizeof(schedule_buf),
                "calls=%llu priority_submits=%u/%llu completed=%u/%u predictable=%u lpt=%u overdue=%u "
                "interval_samples=%u interval_mean_submits=%.2f interval_max_submits=%llu pending_max_submits=%llu "
                "duration_bins_ms(<0.5,<2,<5,<10,>=10)=%u,%u,%u,%u,%u",
                static_cast<unsigned long long>(nc), priority_submits, static_cast<unsigned long long>(denom),
                s.completed, s.eligible, s.predictable, s.expensive_promoted, s.overdue_promoted,
                s.interval_count, mean_interval, static_cast<unsigned long long>(s.interval_max),
                static_cast<unsigned long long>(s.pending_max), s.durations[0], s.durations[1], s.durations[2],
                s.durations[3], s.durations[4]);
            Logger::instance().info("UsensSchedule", schedule_buf);
            schedule_window = {};
            priority_submits = 0;
        }
    }
    const uint32_t n_faults = faults.load(std::memory_order_relaxed);
    if (n_faults > 0) {
        static std::atomic<uint64_t> s_last_diag_ms{0};
        const uint64_t now_ms = GetTickCount64();
        if (now_ms - s_last_diag_ms.load(std::memory_order_relaxed) >= 5000) {
            s_last_diag_ms.store(now_ms, std::memory_order_relaxed);
            char diag[256];
            const uint64_t fa = fault_addr.load(std::memory_order_relaxed);
            const uint64_t rva = (g_exe_base && fa >= reinterpret_cast<uint64_t>(g_exe_base))
                                     ? fa - reinterpret_cast<uint64_t>(g_exe_base) : fa;
            std::snprintf(diag, sizeof(diag),
                          "EXP-1 fault diag: code=0x%08X addr_rva=0x%llX unit=0x%llX idx=%llu faults=%u (unidade pulada)",
                          fault_code.load(std::memory_order_relaxed),
                          static_cast<unsigned long long>(rva),
                          static_cast<unsigned long long>(fault_unit.load(std::memory_order_relaxed)),
                          static_cast<unsigned long long>(fault_index.load(std::memory_order_relaxed)),
                          n_faults);
            Logger::instance().warn("RV4Hooks", diag);
        }
        // Do not replay a partial batch after a fault. Its objects may be invalid.
        if (!g_transplant_tripped.exchange(true, std::memory_order_acq_rel)) {
            SharedConfigPod cfg = read_cfg_lockfree();
            cfg.usens_transplant_enabled = 0;
            Rv4EngineHooks::instance().set_config(cfg);
            char buf[256];
            std::snprintf(buf, sizeof(buf),
                          "EXP-1 AUTO-DESLIGADO: %u faults no lote, bloqueado nesta sessao", n_faults);
            Logger::instance().error("RV4Hooks", buf);
        }
    }
    return 1;
}


void __fastcall hooked_world_update_sensors(void* world, float dt) {
    if (UsensCaptureScope::active()) {
        UsensCaptureScope nested(nullptr, UsensLifetime::CallbackOnly);
        g_orig_world_update_sens(world, dt);
        return;
    }
    g_frame_usens_dispatched.store(0u, std::memory_order_relaxed);
    if (world && !g_bench_bypass.load(std::memory_order_relaxed)) {
        const SharedConfigPod cfg = read_cfg_lockfree();
        if (cfg.enabled != 0 && cfg.usens_bridge_enabled != 0) {
            const float target_ms = (cfg.target_fps >= 20.0f) ? (1000.0f / cfg.target_fps) : 16.67f;
            const float avg_ms = g_last_avg_frame_ms.load(std::memory_order_relaxed);
            if (avg_ms > target_ms * 1.03f) {
                auto* plan_budget = reinterpret_cast<float*>(reinterpret_cast<uintptr_t>(world) + 0x2C88u);
                const float cap_sec = std::clamp(cfg.ai_plan_budget_ms, 0.5f, 6.0f) * 0.001f;
                if (std::isfinite(*plan_budget) && *plan_budget > cap_sec) {
                    *plan_budget = cap_sec;
                    g_acc_ai_plan_clamps.fetch_add(1, std::memory_order_relaxed);
                }
            }
        }
    }
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);

    const SharedConfigPod cfg_now = read_cfg_lockfree();
    if constexpr (!kUsensTransplantQuarantined) {
        const bool native_12t_ready = (g_fn_native_parallel_for != nullptr && g_transplant_api_ready && g_target_sensor_vis_query != nullptr && g_target_ai_target_side_update != nullptr);
        const bool transplant_on = allow_usens_transplant(
            cfg_now.enabled != 0, cfg_now.usens_transplant_enabled != 0, native_12t_ready,
            g_transplant_tripped.load(std::memory_order_relaxed),
            g_bench_bypass.load(std::memory_order_relaxed), kUsensTransplantQuarantined,
            kUsensNativeLifetime);
        const bool acquired_usens = transplant_on && !g_usens_in_flight.exchange(true, std::memory_order_acq_rel);
        if (acquired_usens) {
            struct ReleaseBatch {
                ~ReleaseBatch() {
                    g_transplant_active.store(false, std::memory_order_release);
                    g_usens_in_flight.store(false, std::memory_order_release);
                }
            } release_batch;
            g_usens_schedule.apply_pending_reset();
            std::vector<void*> captured;
            const float eff_dt = (cfg_now.enabled != 0 && !g_bench_bypass.load(std::memory_order_relaxed) && dt > 0.10f) ? 0.10f : dt;
            {
                UsensCaptureScope scope(&captured, kUsensNativeLifetime);
                g_orig_world_update_sens(world, eff_dt);
            }
            g_transplant_active.store(true, std::memory_order_relaxed);
            LARGE_INTEGER t_mid{}, t_par{};
            QueryPerformanceCounter(&t_mid);
            const int sub = try_submit_sensor_transplant(world, captured);
            QueryPerformanceCounter(&t_par);
            if (t_mid.QuadPart > t0.QuadPart) {
                g_acc_usens_serial_ticks.fetch_add(static_cast<uint64_t>(t_mid.QuadPart - t0.QuadPart), std::memory_order_relaxed);
            }
            if (t_par.QuadPart > t_mid.QuadPart) {
                g_acc_usens_par12t_ticks.fetch_add(static_cast<uint64_t>(t_par.QuadPart - t_mid.QuadPart), std::memory_order_relaxed);
            }
            g_acc_usens_split_calls.fetch_add(1, std::memory_order_relaxed);
            g_transplant_active.store(false, std::memory_order_relaxed);
            if (sub == 0) {
                for (void* unit : captured) {
                    if (unit) {
                        g_orig_aibrain_hook(unit, 0.001f);
                        g_acc_usens_run.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            }
            QueryPerformanceCounter(&t1);
            if (t1.QuadPart > t0.QuadPart) {
                g_acc_usens_wall_ticks.fetch_add(static_cast<uint64_t>(t1.QuadPart - t0.QuadPart), std::memory_order_relaxed);
            }
            return;
        }
        if (!transplant_on) g_usens_schedule.request_reset();
    }
    const float eff_dt = (cfg_now.enabled != 0 && !g_bench_bypass.load(std::memory_order_relaxed) && dt > 0.10f) ? 0.10f : dt;
    g_orig_world_update_sens(world, eff_dt);
    QueryPerformanceCounter(&t1);
    if (t1.QuadPart > t0.QuadPart) {
        g_acc_usens_wall_ticks.fetch_add(static_cast<uint64_t>(t1.QuadPart - t0.QuadPart), std::memory_order_relaxed);
    }
}

bool __fastcall hooked_script_vm_simulate(void* script_vm, float delta_t, float time_budget_sec) {
    float eff_budget = time_budget_sec;
    if (!g_bench_bypass.load(std::memory_order_relaxed) &&
        std::isfinite(time_budget_sec) && time_budget_sec > 0.0005f) {
        const SharedConfigPod cfg = read_cfg_lockfree();
        if (cfg.enabled != 0 && cfg.sqf_sched_limiter_enabled != 0) {
            const float target_ms = (cfg.target_fps >= 20.0f) ? (1000.0f / cfg.target_fps) : 16.67f;
            const float avg_ms = g_last_avg_frame_ms.load(std::memory_order_relaxed);
            const float max_frame_budget_ms = std::clamp(cfg.sqf_sched_budget_ms, 0.5f, 6.0f);
            const double spent_sched_ms =
                static_cast<double>(g_acc_sqf_sched_ticks.load(std::memory_order_relaxed)) * g_qpc_to_ms;

            // Clamp per-script spawn budget when frame time exceeds target or scheduled budget is nearly spent
            if (avg_ms > target_ms * 1.05f || spent_sched_ms > max_frame_budget_ms * 0.75) {
                const float rem_ms = std::max(0.5f, max_frame_budget_ms - static_cast<float>(spent_sched_ms));
                const float cap_sec = rem_ms * 0.001f;
                if (eff_budget > cap_sec) {
                    eff_budget = cap_sec;
                    g_acc_sqf_sched_clamps.fetch_add(1, std::memory_order_relaxed);
                }
            }
        }
    }
    return g_orig_script_vm_sim(script_vm, delta_t, eff_budget);
}

// v0.8.0: Native EachFrame MissionEventHandler Profiler & Selective Rate-Limiter
// (+0x13771C0 World::TriggerMissionEventHandler & +0x04CB760 EventHandlerItem::Evaluate)
constexpr uint32_t kMissionEventEachFrame = 20u;
constexpr size_t   kEachFramePoolSize = 64;

thread_local uint32_t tl_eachframe_depth = 0;

struct EachFrameAccum {
    int32_t handler_id = -1;
    bool used = false;
    bool whitelisted = false;
    float ema_ms = 0.0f;
    float win_total_ms = 0.0f;
    float win_peak_ms = 0.0f;
    uint32_t win_calls = 0;
    uint32_t win_skipped = 0;
    uint8_t last_divisor = 1;
    uint8_t last_override = 0;
    char source[64]{};
};

std::mutex        g_eachframe_mutex;
EachFrameAccum    g_eachframe_pool[kEachFramePoolSize]{};
float             g_eachframe_window_sec = 0.0f;
uint32_t          g_pub_eachframe_count = 0;
EachFrameEntry    g_pub_eachframe_top[kMaxEachFrameHandlers]{};

bool is_eachframe_source_whitelisted(const char* src) noexcept {
    if (!src || src[0] == '\0') return false;
    char low[64]{};
    size_t n = 0;
    for (; n < sizeof(low) - 1 && src[n] != '\0'; ++n) {
        char c = src[n];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        low[n] = c;
    }
    low[n] = '\0';
    static constexpr const char* kProtected[] = {
        "camera", "cam_", "input", "keydown", "mouse", "recoil", "sway",
        "drawicon", "drawline", "draw3d", "hud", "dui", "radar", "compass",
        "thermal", "nvg", "freelook", "aim", "weapon"
    };
    for (const char* kw : kProtected) {
        if (std::strstr(low, kw) != nullptr) return true;
    }
    return false;
}

bool seh_extract_eh_item_info(const void* eh_code,
                              int32_t* out_id,
                              uint8_t* out_compiled,
                              char* out_src,
                              size_t out_cap) noexcept {
    if (!eh_code || !out_id || !out_compiled || !out_src || out_cap < 8) return false;
    out_src[0] = '\0';
    __try {
        const uintptr_t p = reinterpret_cast<uintptr_t>(eh_code);
        *out_id = *reinterpret_cast<const int32_t*>(p + 0x00u);
        *out_compiled = *reinterpret_cast<const uint8_t*>(p + 0x10u);
        const uintptr_t rstr = *reinterpret_cast<const uintptr_t*>(p + 0x08u);
        bool is_path = false;
        seh_try_read_rstring(rstr, out_src, out_cap, &is_path);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint8_t lookup_user_eachframe_override(const SharedConfigPod& cfg, int32_t handler_id) noexcept {
    for (uint32_t i = 0; i < kMaxEachFrameHandlers; ++i) {
        if (cfg.eachframe_overrides[i].handler_id == handler_id) {
            return cfg.eachframe_overrides[i].divisor;
        }
    }
    return 0; // auto
}

int64_t __fastcall hooked_trigger_mission_eh(void* world, uint32_t event_id, void* a3, void* a4) {
    const bool is_ef = (event_id == kMissionEventEachFrame);
    if (is_ef) ++tl_eachframe_depth;
    struct EfGuard {
        bool active;
        ~EfGuard() {
            if (active) --tl_eachframe_depth;
        }
    } guard{is_ef};
    return g_orig_trigger_mission_eh(world, event_id, a3, a4);
}

void* __fastcall hooked_eh_item_evaluate(void* eh_code, void* out_ret, void* game_state) {
    if (tl_eachframe_depth == 0 || !eh_code || !out_ret) {
        return g_orig_eh_item_eval(eh_code, out_ret, game_state);
    }

    int32_t handler_id = -1;
    uint8_t is_compiled = 0;
    char src_buf[64]{};
    if (!seh_extract_eh_item_info(eh_code, &handler_id, &is_compiled, src_buf, sizeof(src_buf))) {
        return g_orig_eh_item_eval(eh_code, out_ret, game_state);
    }

    g_acc_eachframe_handlers.fetch_add(1, std::memory_order_relaxed);

    const SharedConfigPod cfg = read_cfg_lockfree();
    const bool bypass = g_bench_bypass.load(std::memory_order_relaxed) ||
                        cfg.enabled == 0 || cfg.eachframe_limiter_enabled == 0;
    const uint8_t user_ov = lookup_user_eachframe_override(cfg, handler_id);
    const float avg_ms = g_last_avg_frame_ms.load(std::memory_order_relaxed);
    const float target_ms = (cfg.target_fps >= 20.0f) ? (1000.0f / cfg.target_fps) : 16.67f;

    int slot = -1;
    uint8_t eff_div = 1;
    {
        std::lock_guard<std::mutex> lk(g_eachframe_mutex);
        int empty_slot = -1;
        for (size_t i = 0; i < kEachFramePoolSize; ++i) {
            if (g_eachframe_pool[i].used && g_eachframe_pool[i].handler_id == handler_id) {
                slot = static_cast<int>(i);
                break;
            }
            if (!g_eachframe_pool[i].used && empty_slot < 0) {
                empty_slot = static_cast<int>(i);
            }
        }
        if (slot < 0 && empty_slot >= 0) {
            slot = empty_slot;
            auto& e = g_eachframe_pool[slot];
            e = {};
            e.used = true;
            e.handler_id = handler_id;
            std::strncpy(e.source, src_buf[0] ? src_buf : "<eachframe>", sizeof(e.source) - 1);
            e.source[sizeof(e.source) - 1] = '\0';
            e.whitelisted = is_eachframe_source_whitelisted(e.source);
        }

        if (slot >= 0) {
            auto& e = g_eachframe_pool[slot];
            if (!bypass && is_compiled != 0) {
                if (user_ov >= 1 && user_ov <= 4) {
                    eff_div = user_ov;
                } else if (cfg.eachframe_auto_throttle != 0 && !e.whitelisted &&
                           avg_ms > target_ms * 1.05f &&
                           e.ema_ms >= cfg.eachframe_heavy_threshold_ms) {
                    const uint8_t max_d = std::clamp<uint8_t>(cfg.eachframe_max_divisor, 2u, 4u);
                    if (e.ema_ms >= cfg.eachframe_heavy_threshold_ms * 2.5f) {
                        eff_div = max_d;
                    } else if (e.ema_ms >= cfg.eachframe_heavy_threshold_ms * 1.5f) {
                        eff_div = std::min<uint8_t>(max_d, 3u);
                    } else {
                        eff_div = 2u;
                    }
                }
            }
            e.last_divisor = eff_div;
            e.last_override = user_ov;

            const uint32_t frame_idx = g_frame_index.load(std::memory_order_relaxed);
            if (eff_div > 1u &&
                ((frame_idx + static_cast<uint32_t>(handler_id)) % eff_div) != 0u &&
                g_exe_base != nullptr) {
                ++e.win_skipped;
                g_acc_eachframe_skipped.fetch_add(1, std::memory_order_relaxed);
                auto* out_q = reinterpret_cast<uintptr_t*>(out_ret);
                out_q[0] = reinterpret_cast<uintptr_t>(g_exe_base + g_active.nil_vtbl);
                out_q[1] = 0;
                return out_ret;
            }
        }
    }

    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    void* ret = g_orig_eh_item_eval(eh_code, out_ret, game_state);
    QueryPerformanceCounter(&t1);

    const uint64_t dt = (t1.QuadPart > t0.QuadPart) ? static_cast<uint64_t>(t1.QuadPart - t0.QuadPart) : 0ull;
    g_acc_eachframe_qpc_ticks.fetch_add(dt, std::memory_order_relaxed);
    const float dt_ms = static_cast<float>(static_cast<double>(dt) * g_qpc_to_ms);

    if (slot >= 0) {
        std::lock_guard<std::mutex> lk(g_eachframe_mutex);
        auto& e = g_eachframe_pool[slot];
        if (e.used && e.handler_id == handler_id) {
            e.ema_ms = (e.ema_ms <= 0.001f) ? dt_ms : (e.ema_ms * 0.85f + dt_ms * 0.15f);
            e.win_total_ms += dt_ms;
            if (dt_ms > e.win_peak_ms) e.win_peak_ms = dt_ms;
            ++e.win_calls;
        }
    }
    return ret;
}

std::atomic<uint8_t> g_pub_bench_phase{0};
std::atomic<float>   g_pub_bench_rem_s{0.0f};
std::atomic<float>   g_pub_bench_off_fps{0.0f};
std::atomic<float>   g_pub_bench_off_p95{0.0f};
std::atomic<float>   g_pub_bench_on_fps{0.0f};
std::atomic<float>   g_pub_bench_on_p95{0.0f};

SharedConfigPod read_cfg_lockfree() noexcept {
    SharedConfigPod out{};
    for (int retry = 0; retry < 8; ++retry) {
        const uint32_t s0 = g_cfg_seq.load(std::memory_order_acquire);
        if (s0 & 1u) continue;
        out = g_cfg_pod;
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint32_t s1 = g_cfg_seq.load(std::memory_order_relaxed);
        if (s0 == s1) return out;
    }
    return out;
}

struct CellEvalInfoPod {
    uint8_t pass_type;
    float edge_dist_m;
};

// Pure POD + SEH helper: safely extracts camera position, pass type, and GridCell sphere distance.
bool seh_extract_cell_info(const uint8_t* exe_base,
                           const void* pass_ctx,
                           const void* grid_cell,
                           CellEvalInfoPod* out_info) noexcept {
    if (!exe_base || !pass_ctx || !grid_cell || !out_info) return false;
    __try {
        const uintptr_t gworld = *reinterpret_cast<const uintptr_t*>(exe_base + g_active.gworld);
        if (gworld < 0x10000u) return false;

        const uintptr_t cam_frame = *reinterpret_cast<const uintptr_t*>(gworld + 0xDF0u);
        if (cam_frame < 0x10000u) return false;

        const uintptr_t inner_pass = *reinterpret_cast<const uintptr_t*>(pass_ctx);
        if (inner_pass < 0x10000u) return false;

        const uintptr_t cell_addr = reinterpret_cast<uintptr_t>(grid_cell);
        const int32_t obj_count = *reinterpret_cast<const int32_t*>(cell_addr + 0x48u);
        const int32_t grp_count = *reinterpret_cast<const int32_t*>(cell_addr + 0x60u);
        if (obj_count <= 0 && grp_count <= 0) return false;

        const Vec3 cam_pos = *reinterpret_cast<const Vec3*>(cam_frame + 0x2Cu);
        const Vec3 cell_center = *reinterpret_cast<const Vec3*>(cell_addr + 0x20u);
        const float cell_radius = *reinterpret_cast<const float*>(cell_addr + 0x2Cu);

        if (!std::isfinite(cam_pos.x) || !std::isfinite(cam_pos.y) || !std::isfinite(cam_pos.z) ||
            !std::isfinite(cell_center.x) || !std::isfinite(cell_center.y) || !std::isfinite(cell_center.z) ||
            !std::isfinite(cell_radius) || cell_radius < 0.0f || cell_radius > 20000.0f) {
            return false;
        }

        const float dx = cell_center.x - cam_pos.x;
        const float dy = cell_center.y - cam_pos.y;
        const float dz = cell_center.z - cam_pos.z;
        const float center_dist = std::sqrt(dx * dx + dy * dy + dz * dz);

        out_info->pass_type = *reinterpret_cast<const uint8_t*>(inner_pass + 0x18u);
        out_info->edge_dist_m = (center_dist > cell_radius) ? (center_dist - cell_radius) : 0.0f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void __fastcall hooked_prepare_render_cell(void* scene, void* pass_ctx, void* grid_cell) {
    if (g_bench_bypass.load(std::memory_order_relaxed)) {
        g_acc_cells_rendered.fetch_add(1, std::memory_order_relaxed);
        g_orig_prepare_render(scene, pass_ctx, grid_cell);
        return;
    }

    SharedConfigPod cfg = read_cfg_lockfree();
    const bool auto_cull = g_auto_scenedraw_cull.load(std::memory_order_relaxed);
    if (cfg.enabled == 0 || (cfg.engine_culling_enabled == 0 && !auto_cull)) {
        g_acc_cells_rendered.fetch_add(1, std::memory_order_relaxed);
        g_orig_prepare_render(scene, pass_ctx, grid_cell);
        return;
    }
    if (auto_cull) {
        cfg.engine_culling_enabled = 1;
        cfg.engine_shadow_cull_enabled = 1;
    }

    CellEvalInfoPod info{};
    if (!seh_extract_cell_info(g_exe_base, pass_ctx, grid_cell, &info)) {
        g_orig_prepare_render(scene, pass_ctx, grid_cell);
        return;
    }

    bool render = true;
    const uint32_t cur_tid = GetCurrentThreadId();
    const uint32_t main_tid = g_main_tid.load(std::memory_order_relaxed);
    if (main_tid != 0 && cur_tid == main_tid) {
        render = g_adaptive.should_render_cell(
            reinterpret_cast<uintptr_t>(grid_cell), info.pass_type, info.edge_dist_m, cfg);
    } else {
        // Thread-safe fallback if an auxiliary worker ever invokes PrepareRenderCell
        if (info.pass_type >= 2) {
            render = (cfg.engine_shadow_cull_enabled == 0) ||
                     (info.edge_dist_m <= g_pub_shd_dist_m.load(std::memory_order_relaxed));
        } else {
            const float safe_r = std::max(60.0f, cfg.culling_min_safe_dist_m);
            render = (info.edge_dist_m <= safe_r) ||
                     (info.edge_dist_m <= g_pub_obj_dist_m.load(std::memory_order_relaxed));
        }
    }

    if (!render) {
        g_acc_cells_culled.fetch_add(1, std::memory_order_relaxed);
        return; // Skip draw-call submission; simulation & terrain remain 100% active!
    }

    g_acc_cells_rendered.fetch_add(1, std::memory_order_relaxed);
    g_orig_prepare_render(scene, pass_ctx, grid_cell);
}

// Pure POD + SEH check: inspects entity array counts and decides if native passthrough is optimal.
bool seh_inspect_world_arrays(const void* world,
                              uint32_t* out_total_entities,
                              bool* out_has_burst) noexcept {
    if (!world || !out_total_entities || !out_has_burst) return false;
    __try {
        const uintptr_t w = reinterpret_cast<uintptr_t>(world);
        uint32_t total = 0;
        bool burst = false;
        for (size_t a = 0; a < rv4_v222::kWorldEntityArrays.size(); ++a) {
            const int32_t cnt = *reinterpret_cast<const int32_t*>(w + rv4_v222::kWorldEntityArrays[a].count_offset);
            if (cnt < 0 || cnt > 200000) return false;
            total += static_cast<uint32_t>(cnt);
            if (!rv4_v222::kWorldEntityArrays[a].always_full_rate && cnt >= 220) {
                burst = true;
            }
        }
        *out_total_entities = total;
        *out_has_burst = burst;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Pure POD + SEH per-entity update helper so a single bad modded entity pointer cannot crash or abort the frame.
void seh_process_single_entity(void* ent,
                               const void* focus_entity,
                               uintptr_t gworld_addr,
                               const Vec3* cam_pos,
                               float near_full_sq,
                               uint8_t stride,
                               uint32_t slot_hash,
                               float delta_t,
                               uint32_t* io_updated,
                               uint32_t* io_throttled) noexcept {
    if (!ent) return;
    __try {
        const uintptr_t e_addr = reinterpret_cast<uintptr_t>(ent);
        const uint8_t flags_1cd = *reinterpret_cast<const uint8_t*>(e_addr + 0x1CDu);
        if ((flags_1cd & 0x30u) != 0) {
            return;
        }

        const uintptr_t vtbl = *reinterpret_cast<const uintptr_t*>(e_addr);
        if (vtbl < 0x10000u) return;

        auto vfn_get_vis = *reinterpret_cast<VfnGetVisState1A8 const*>(vtbl + 0x1A8u);
        void* vis = vfn_get_vis(ent);

        bool full_rate = (stride <= 1u) || (ent == focus_entity);
        if (!full_rate && vis != nullptr) {
            const Vec3 e_pos = *reinterpret_cast<const Vec3*>(reinterpret_cast<uintptr_t>(vis) + 0x2Cu);
            const float dx = e_pos.x - cam_pos->x;
            const float dy = e_pos.y - cam_pos->y;
            const float dz = e_pos.z - cam_pos->z;
            if ((dx * dx + dy * dy + dz * dz) <= near_full_sq) {
                full_rate = true;
            }
        }

        if (!full_rate && ((slot_hash % stride) != 0u)) {
            ++(*io_throttled);
            return;
        }

        const uintptr_t cur_gworld = *reinterpret_cast<const uintptr_t*>(gworld_addr);
        bool allow_focus = true;
        if (cur_gworld >= 0x10000u) {
            const uint8_t b_2e63 = *reinterpret_cast<const uint8_t*>(cur_gworld + 0x2E63u);
            const uintptr_t p_1828 = *reinterpret_cast<const uintptr_t*>(cur_gworld + 0x1828u);
            allow_focus = (b_2e63 == 0u) || (p_1828 == 0u);
        }
        const uint8_t is_focus = (allow_focus && (ent == focus_entity)) ? 1u : 0u;
        const float dt_eff = full_rate ? delta_t : std::min(0.10f, delta_t * static_cast<float>(stride));

        const uintptr_t vtbl_after = *reinterpret_cast<const uintptr_t*>(e_addr);
        auto vfn_upd_c50 = *reinterpret_cast<VfnUpdateEntityC50 const*>(vtbl_after + 0xC50u);
        vfn_upd_c50(ent, is_focus, dt_eff);
        ++(*io_updated);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Safely skip malformed entity
    }
}

// Pure POD + SEH execution of World::UpdateEntities (0x1413B3580) with time-slicing & bombardment burst shield.
// Returns false ONLY if pre-loop header pointers were unready (allowing clean fallback to original).
bool seh_execute_throttled_update_entities(const uint8_t* exe_base,
                                           void* world,
                                           void* focus_entity,
                                           float delta_t,
                                           uint32_t frame_idx,
                                           const SharedConfigPod* cfg,
                                           uint32_t* out_updated,
                                           uint32_t* out_throttled) noexcept {
    if (!exe_base || !world || !cfg) return false;
    __try {
        if (g_active.sound_scene == 0 || g_active.sound_gate == 0) {
            return false; // Globais de som não remapeados nesta build: deixar o nativo intacto
        }
        void* sound_scene = *reinterpret_cast<void* const*>(exe_base + g_active.sound_scene);
        const uintptr_t sound_gate = *reinterpret_cast<const uintptr_t*>(exe_base + g_active.sound_gate);
        if (!sound_scene || sound_gate == 0u) {
            return true; // Native function exits immediately when GSoundScene or gate is null
        }

        const uintptr_t w = reinterpret_cast<uintptr_t>(world);
        const uintptr_t cam_frame = *reinterpret_cast<const uintptr_t*>(w + 0xDF0u);
        if (cam_frame < 0x10000u) {
            return false; // Let native handle edge state
        }

        const Vec3* cam_up  = reinterpret_cast<const Vec3*>(cam_frame + 0x14u);
        const Vec3* cam_dir = reinterpret_cast<const Vec3*>(cam_frame + 0x20u);
        const Vec3* cam_pos = reinterpret_cast<const Vec3*>(cam_frame + 0x2Cu);
        const void* cam_vel = reinterpret_cast<const void*>(cam_frame + 0x268u);

        const uintptr_t ss_vtbl = *reinterpret_cast<const uintptr_t*>(sound_scene);
        auto vfn_listener = *reinterpret_cast<VfnSoundListener48 const*>(ss_vtbl + 0x48u);
        vfn_listener(sound_scene, cam_pos, cam_vel, cam_dir, cam_up);

        const Vec3 cam_pos_val = *cam_pos;
        const float near_r = std::max(50.0f, cfg->engine_near_full_sim_dist_m);
        const float near_sq = near_r * near_r;
        const uintptr_t gworld_global_addr = reinterpret_cast<uintptr_t>(exe_base + g_active.gworld);

        bool pause_checked = false;
        bool is_paused = false;

        uint32_t updated = 0;
        uint32_t throttled = 0;

        for (size_t a = 0; a < rv4_v222::kWorldEntityArrays.size(); ++a) {
            const auto& desc = rv4_v222::kWorldEntityArrays[a];
            if (desc.pause_gated) {
                if (!pause_checked) {
                    pause_checked = true;
                    const uint8_t flag_fd = (g_active.pause_flag != 0)
                        ? *reinterpret_cast<const uint8_t*>(exe_base + g_active.pause_flag) : 0u;
                    is_paused = (g_fn_pause_a && g_fn_pause_a()) || (g_fn_pause_b && g_fn_pause_b()) || (flag_fd != 0u);
                }
                if (is_paused) {
                    continue;
                }
            }

            const int32_t count = *reinterpret_cast<const int32_t*>(w + desc.count_offset);
            if (count <= 0) continue;

            const uint8_t stride = g_adaptive.compute_array_stride(a, count, *cfg);
            for (int32_t i = 0; i < count; ++i) {
                // Re-read data pointer each iteration just like native assembly in case callback mutates array
                void* const* arr = *reinterpret_cast<void* const* const*>(w + desc.ptr_offset);
                if (!arr) break;
                void* ent = arr[i];
                const uint32_t slot_hash = static_cast<uint32_t>(i) + frame_idx;
                seh_process_single_entity(
                    ent, focus_entity, gworld_global_addr, &cam_pos_val,
                    near_sq, stride, slot_hash, delta_t, &updated, &throttled);
            }
        }

        if (g_fn_subsys_1970) {
            if (void* sub1970 = *reinterpret_cast<void* const*>(w + 0x1970u)) {
                g_fn_subsys_1970(sub1970, delta_t, cam_pos);
            }
        }
        if (g_fn_subsys_1978) {
            if (void* sub1978 = *reinterpret_cast<void* const*>(w + 0x1978u)) {
                g_fn_subsys_1978(sub1978);
            }
        }

        *out_updated = updated;
        *out_throttled = throttled;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true; // Avoid double-running if exception happened mid-frame
    }
}

void __fastcall hooked_update_entities(void* world, void* focus_entity, float delta_t) {
    if (g_bench_bypass.load(std::memory_order_relaxed)) {
        uint32_t total = 0;
        bool burst = false;
        if (seh_inspect_world_arrays(world, &total, &burst)) {
            g_acc_entities_updated.fetch_add(total, std::memory_order_relaxed);
        }
        g_orig_update_entities(world, focus_entity, delta_t);
        return;
    }

    const SharedConfigPod cfg = read_cfg_lockfree();
    if (cfg.enabled == 0 || cfg.engine_sim_lod_enabled == 0 ||
        !std::isfinite(delta_t) || delta_t <= 0.0f || delta_t > 0.5f) {
        uint32_t total = 0;
        bool burst = false;
        if (seh_inspect_world_arrays(world, &total, &burst)) {
            g_acc_entities_updated.fetch_add(total, std::memory_order_relaxed);
        }
        g_orig_update_entities(world, focus_entity, delta_t);
        return;
    }

    uint32_t total_entities = 0;
    bool has_bombardment_burst = false;
    if (!seh_inspect_world_arrays(world, &total_entities, &has_bombardment_burst)) {
        g_orig_update_entities(world, focus_entity, delta_t);
        return;
    }

    // Fast path: when cruising at target FPS (stride == 1) without bombardment burst,
    // execute 100% native with zero wrapper overhead. Never oscillate off on visual No-Gain Rollback!
    if (g_adaptive.active_sim_stride() <= 1 && !has_bombardment_burst) {
        g_acc_entities_updated.fetch_add(total_entities, std::memory_order_relaxed);
        g_orig_update_entities(world, focus_entity, delta_t);
        return;
    }

    uint32_t updated = 0;
    uint32_t throttled = 0;
    const uint32_t fidx = g_frame_index.load(std::memory_order_relaxed);
    if (!seh_execute_throttled_update_entities(
            g_exe_base, world, focus_entity, delta_t, fidx, &cfg, &updated, &throttled)) {
        g_orig_update_entities(world, focus_entity, delta_t);
        return;
    }

    g_acc_entities_updated.fetch_add(updated, std::memory_order_relaxed);
    g_acc_entities_throttled.fetch_add(throttled, std::memory_order_relaxed);
}

// v0.9.4: Post-Simulation Entity Callback LOD Wrapper (sub_1413D5930 / +0x13D5930).
// Wraps the 16-byte PMF descriptor `{ fn_ptr, this_offset }` passed by sub_1413D08B0 so:
// - Tier 0 (+0x2370 primary vehicles/units & +0x2690 sliced background) ALWAYS runs at 100% 1/1 native rate.
// - Tiers 1..3 (+0x2438, +0x2500, +0x25C8) run 1/1 within `near_full_sim_dist_m` (200m), and stride 1/2..1/4
//   with delta-time compensation (`dt * stride`) beyond 200m when FPS < target_fps — zero array mutation!
struct PostSimTlsCtx {
    FnPostSimEntityCb orig_fn;
    int32_t this_offset;
    Vec3 cam_pos;
    float near_sq;
    uint8_t stride;
    uint32_t frame_idx;
};
thread_local PostSimTlsCtx tl_post_sim_ctx{};

bool seh_read_camera_pos(const uint8_t* exe_base, Vec3* out_cam) noexcept {
    if (!exe_base || !out_cam) return false;
    __try {
        const uintptr_t gworld = g_active.gworld ? *reinterpret_cast<const uintptr_t*>(exe_base + g_active.gworld) : 0u;
        if (gworld < 0x10000u) return false;
        const uintptr_t cam_frame = *reinterpret_cast<const uintptr_t*>(gworld + 0xDF0u);
        if (cam_frame < 0x10000u) return false;
        const Vec3 p = *reinterpret_cast<const Vec3*>(cam_frame + 0x2Cu);
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return false;
        *out_cam = p;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_is_postsim_entity_distant(const void* ent, const Vec3* cam_pos, float near_sq) noexcept {
    if (!ent || !cam_pos) return false;
    __try {
        const uintptr_t e_addr = reinterpret_cast<uintptr_t>(ent);
        const uintptr_t vtbl = *reinterpret_cast<const uintptr_t*>(e_addr);
        if (vtbl < 0x10000u) return false;
        auto vfn_get_vis = *reinterpret_cast<VfnGetVisState1A8 const*>(vtbl + 0x1A8u);
        void* vis = vfn_get_vis(const_cast<void*>(ent));
        if (!vis) return false;
        const Vec3 e_pos = *reinterpret_cast<const Vec3*>(reinterpret_cast<uintptr_t>(vis) + 0x2Cu);
        if (!std::isfinite(e_pos.x) || !std::isfinite(e_pos.y) || !std::isfinite(e_pos.z)) return false;
        const float dx = e_pos.x - cam_pos->x;
        const float dy = e_pos.y - cam_pos->y;
        const float dz = e_pos.z - cam_pos->z;
        return (dx * dx + dy * dy + dz * dz) > near_sq;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void __fastcall post_sim_entity_trampoline(void* ent_adj, float cb_dt, uint32_t tier) {
    const PostSimTlsCtx& ctx = tl_post_sim_ctx;
    if (!ctx.orig_fn) return;
    if (tier == 0u || ctx.stride <= 1u || !ent_adj) {
        ctx.orig_fn(ent_adj, cb_dt, tier);
        return;
    }
    const uint8_t* ent_raw = reinterpret_cast<const uint8_t*>(ent_adj) - ctx.this_offset;
    if (seh_is_postsim_entity_distant(ent_raw, &ctx.cam_pos, ctx.near_sq)) {
        const uint32_t h = static_cast<uint32_t>((reinterpret_cast<uintptr_t>(ent_raw) >> 5) + ctx.frame_idx);
        if ((h % ctx.stride) != 0u) {
            return; // Distant (>200m) secondary/effect entity skipped cleanly on this frame
        }
        const float comp_dt = std::min(0.10f, cb_dt * static_cast<float>(ctx.stride));
        ctx.orig_fn(ent_adj, comp_dt, tier);
        return;
    }
    ctx.orig_fn(ent_adj, cb_dt, tier);
}

void __fastcall hooked_post_sim_entities(void* world, float dt, const Rv4Pmf16* pmf) {
    if (!pmf || !pmf->fn || g_bench_bypass.load(std::memory_order_relaxed) ||
        !std::isfinite(dt) || dt <= 0.0f || dt > 0.5f) {
        g_orig_post_sim_entities(world, dt, pmf);
        return;
    }
    const SharedConfigPod cfg = read_cfg_lockfree();
    const uint8_t stride = g_adaptive.active_sim_stride();
    Vec3 cam_pos{};
    if (cfg.enabled == 0 || cfg.engine_sim_lod_enabled == 0 || stride <= 1u ||
        !seh_read_camera_pos(g_exe_base, &cam_pos)) {
        g_orig_post_sim_entities(world, dt, pmf);
        return;
    }

    const float near_d = std::clamp(cfg.engine_near_full_sim_dist_m, 80.0f, 800.0f);
    const PostSimTlsCtx prev_ctx = tl_post_sim_ctx;
    tl_post_sim_ctx.orig_fn = pmf->fn;
    tl_post_sim_ctx.this_offset = pmf->this_offset;
    tl_post_sim_ctx.cam_pos = cam_pos;
    tl_post_sim_ctx.near_sq = near_d * near_d;
    tl_post_sim_ctx.stride = stride;
    tl_post_sim_ctx.frame_idx = g_frame_index.load(std::memory_order_relaxed);

    alignas(16) Rv4Pmf16 wrapped{&post_sim_entity_trampoline, pmf->this_offset, pmf->pad};
    g_orig_post_sim_entities(world, dt, &wrapped);
    tl_post_sim_ctx = prev_ctx;
}

// v0.9.16: Native Entity::SimulateStep (0x10F89D0) distance-based step-rate LOD.
// Usa o acumulador nativo da engine (*(float*)(ent + 452)) e nunca altera entidades no raio proximo.
// Retorna true se a entidade foi adiada (acumulador atualizado); false para chamar original.
bool seh_try_defer_entity_sim_step(void* ent,
                                   float dt,
                                   const Vec3& cam_pos,
                                   float near_m,
                                   float avg_ms,
                                   float target_ms) noexcept {
    __try {
        auto* raw = reinterpret_cast<uint8_t*>(ent);
        const uint8_t flags = raw[461];
        const uint8_t frozen2 = raw[462];
        if ((flags & 0x20u) != 0u || frozen2 != 0u) {
            return true; // Ja inativa na engine (mesma guarda da linha 10 de 0x10F89D0.c)
        }
        if ((flags & 0x04u) != 0u) {
            return false; // Step obrigatorio solicitado pela engine
        }
        const uintptr_t vis_ptr = *reinterpret_cast<const uintptr_t*>(raw + 208u);
        if (vis_ptr < 0x10000u) return false;
        const auto* vis_f = reinterpret_cast<const float*>(vis_ptr);
        const float ex = vis_f[11];
        const float ey = vis_f[12];
        const float ez = vis_f[13];
        if (!std::isfinite(ex) || !std::isfinite(ey) || !std::isfinite(ez)) return false;

        const float dx = ex - cam_pos.x;
        const float dy = ey - cam_pos.y;
        const float dz = ez - cam_pos.z;
        const float dist_sq = dx * dx + dy * dy + dz * dz;

        const float min_step = compute_entity_sim_min_step_sec(dist_sq, near_m, avg_ms, target_ms);
        if (min_step <= 0.0f) return false;

        auto* accum_ptr = reinterpret_cast<float*>(raw + 452u);
        const float cur_accum = *accum_ptr;
        const float native_step = *reinterpret_cast<const float*>(raw + 444u);
        if (!std::isfinite(cur_accum) || cur_accum < 0.0f || cur_accum > 1.0f ||
            !std::isfinite(native_step) || native_step < 0.0f) {
            return false;
        }
        const float eff_step = (native_step > min_step) ? native_step : min_step;
        const float next_accum = cur_accum + dt;
        if (next_accum < eff_step) {
            *accum_ptr = next_accum;
            return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void __fastcall hooked_entity_sim_step(void* ent, float dt, uint32_t tier) {
    if (!ent || !std::isfinite(dt) || dt <= 0.0f || dt > 0.5f ||
        g_bench_bypass.load(std::memory_order_relaxed)) {
        g_orig_entity_sim_step(ent, dt, tier);
        return;
    }
    const uint32_t main_tid = g_main_tid.load(std::memory_order_relaxed);
    if (main_tid == 0u || GetCurrentThreadId() != main_tid ||
        !g_cached_cam_valid.load(std::memory_order_relaxed)) {
        g_orig_entity_sim_step(ent, dt, tier);
        return;
    }
    const SharedConfigPod cfg = read_cfg_lockfree();
    if (cfg.enabled == 0 || cfg.engine_sim_lod_enabled == 0) {
        g_orig_entity_sim_step(ent, dt, tier);
        return;
    }
    const float avg_ms = g_last_avg_frame_ms.load(std::memory_order_relaxed);
    const float target_ms = (cfg.target_fps >= 20.0f) ? (1000.0f / cfg.target_fps) : 16.67f;
    if (avg_ms <= target_ms * 1.04f) {
        g_orig_entity_sim_step(ent, dt, tier);
        return;
    }
    const float near_m = std::max(cfg.engine_near_full_sim_dist_m, 300.0f);
    if (seh_try_defer_entity_sim_step(ent, dt, g_cached_cam_pos, near_m, avg_ms, target_ms)) {
        g_acc_entsim_lod_skip.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_acc_entsim_lod_run.fetch_add(1, std::memory_order_relaxed);
    g_orig_entity_sim_step(ent, dt, tier);
}

bool call_sim_ent_tier_seh(void* ent, float dt, uint32_t tier, uint32_t* out_code, uint64_t* out_addr) noexcept {
    tl_in_entsim_12t = true;
    __try {
        if ((reinterpret_cast<const uint8_t*>(ent)[0x1CDu] & 0x20u) == 0) {
            g_fn_sim_ent_tier_item(ent, dt, tier);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        tl_in_entsim_12t = false;
        if (out_code) *out_code = static_cast<uint32_t>(_exception_code());
        if (out_addr) *out_addr = g_entsim_fault_addr.load(std::memory_order_relaxed);
        return false;
    }
    tl_in_entsim_12t = false;
    return true;
}

uint8_t __fastcall hooked_sim_ent_tier_loop(void* list_ptr, void* ctx_ptr) {
    if (!list_ptr || !ctx_ptr || !g_fn_native_parallel_for || !g_fn_sim_ent_tier_item ||
        g_entsim_tripped.load(std::memory_order_relaxed) ||
        g_bench_bypass.load(std::memory_order_relaxed)) {
        return g_orig_sim_ent_tier_loop(list_ptr, ctx_ptr);
    }
    const SharedConfigPod cfg = read_cfg_lockfree();
    if (cfg.enabled == 0) {
        return g_orig_sim_ent_tier_loop(list_ptr, ctx_ptr);
    }
    const int32_t count = *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(list_ptr) + 16u);
    void* const* raw_arr = *reinterpret_cast<void* const* const*>(reinterpret_cast<uintptr_t>(list_ptr) + 8u);
    if (count < 32 || !raw_arr) {
        return g_orig_sim_ent_tier_loop(list_ptr, ctx_ptr);
    }
    std::call_once(g_native_veh_once, []() {
        AddVectoredExceptionHandler(1, &transplant_fault_veh);
    });

    const float dt = *reinterpret_cast<const float*>(ctx_ptr);
    const uint32_t tier = *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(ctx_ptr) + 4u);

    thread_local std::vector<void*> tl_snap;
    tl_snap.assign(raw_arr, raw_arr + count);

    std::atomic<uint32_t> faults{0};
    std::atomic<uint32_t> fault_code{0};
    std::atomic<uint64_t> fault_addr{0};
    std::atomic<uint32_t> worker_mask{0};

    struct SimEntFunctor {
        const Rv4FunctorVtbl* vtbl;
        float dt;
        uint32_t tier;
        std::atomic<uint32_t>* faults;
        std::atomic<uint32_t>* fault_code;
        std::atomic<uint64_t>* fault_addr;
        std::atomic<uint32_t>* worker_mask;
    };
    static const Rv4FunctorVtbl kEntVtbl = {
        [](void* self_raw, void** elem_ptr, int32_t* worker_idx) {
            auto* s = static_cast<SimEntFunctor*>(self_raw);
            if (worker_idx) {
                s->worker_mask->fetch_or(1u << (static_cast<uint32_t>(*worker_idx) & 31u), std::memory_order_relaxed);
            }
            if (!elem_ptr || !*elem_ptr) return;
            uint32_t code = 0;
            uint64_t addr = 0;
            if (!call_sim_ent_tier_seh(*elem_ptr, s->dt, s->tier, &code, &addr)) {
                uint32_t exp = 0;
                if (s->fault_code->compare_exchange_strong(exp, code)) {
                    s->fault_addr->store(addr, std::memory_order_relaxed);
                }
                s->faults->fetch_add(1, std::memory_order_relaxed);
            }
        },
        nullptr,
        [](void*) {}
    };
    SimEntFunctor fn{ &kEntVtbl, dt, tier, &faults, &fault_code, &fault_addr, &worker_mask };
    Rv4PtrSpan span{ tl_snap.data(), static_cast<uint64_t>(tl_snap.size()) };
    g_fn_native_parallel_for(&span, &fn);

    const uint32_t nf = faults.load(std::memory_order_relaxed);
    if (nf > 0) {
        static std::atomic<uint64_t> s_total_ent_faults{0};
        const uint64_t tot = s_total_ent_faults.fetch_add(nf, std::memory_order_relaxed) + nf;
        const uint64_t fa = fault_addr.load(std::memory_order_relaxed);
        const uint64_t rva = (g_exe_base && fa >= reinterpret_cast<uint64_t>(g_exe_base))
                                 ? (fa - reinterpret_cast<uint64_t>(g_exe_base)) : fa;
        char fbuf[224];
        std::snprintf(fbuf, sizeof(fbuf),
            "SimEnt12T fault diag: tier=%u count=%d code=0x%08X addr_rva=0x%llX faults=%u total=%llu",
            tier, count, fault_code.load(std::memory_order_relaxed),
            static_cast<unsigned long long>(rva), nf, static_cast<unsigned long long>(tot));
        Logger::instance().warn("SimEnt12T", fbuf);
        if (tot >= 15 && !g_entsim_tripped.exchange(true, std::memory_order_acq_rel)) {
            Logger::instance().warn("SimEnt12T", "SimEnt12T AUTO-DESLIGADO (circuit-breaker >=15 faults) — fallback serial seguro");
        }
    }

    static std::atomic<uint64_t> s_ent_calls{0};
    static std::atomic<uint32_t> s_ent_wmask{0};
    s_ent_wmask.fetch_or(worker_mask.load(std::memory_order_relaxed), std::memory_order_relaxed);
    const uint64_t ec = s_ent_calls.fetch_add(1, std::memory_order_relaxed) + 1;
    if (ec == 1 || (ec % 80) == 0) {
        const uint32_t wm = s_ent_wmask.exchange(0, std::memory_order_relaxed);
        uint32_t wcnt = 0;
        for (uint32_t b = wm; b; b &= (b - 1)) ++wcnt;
        char ebuf[192];
        std::snprintf(ebuf, sizeof(ebuf),
            "v0.9.10 SimEnt12T (0x138A8A0->0x138C700): calls=%llu tier=%u ents=%d workers_ativos=%u (mask=0x%04X) faults=%u",
            static_cast<unsigned long long>(ec), tier, count, wcnt, wm, nf);
        Logger::instance().info("SimEnt12T", ebuf);
    }
    return 0;
}

void __fastcall hooked_vis_par_submit(void* subdiv_buf, const char* name, void* parent_sync,
                                      int32_t begin, int32_t end, void* ctx_pair) {
    const SharedConfigPod cfg = read_cfg_lockfree();
    const uint32_t main_tid = g_main_tid.load(std::memory_order_relaxed);
    const bool on_main_owner = (main_tid != 0u) && (GetCurrentThreadId() == main_tid);
    const bool is_vis_job = (name != nullptr) && (std::strcmp(name, "jobVisPar") == 0);
    const bool active = (cfg.enabled != 0) && !g_bench_bypass.load(std::memory_order_relaxed) &&
                        on_main_owner && is_vis_job && (ctx_pair != nullptr) && (g_orig_vis_par_item != nullptr);
    if (on_main_owner) {
        // SensorList::Update (0x162F70) on T0 joins parent_sync via JobManagerWait before returning,
        // so no prior T0-owned grouped batch can still be in flight when T0 submits the next batch.
        g_vis_par_state.active_chunks.store(0u, std::memory_order_relaxed);
        g_vis_par_state.bounds.store(0u, std::memory_order_release);
    }
    const auto plan = active ? VisBatch::make(begin, end) : VisBatch{};
    if (plan.bounds) {
        uint32_t expected_idle = 0u;
        const uint32_t num_chunks_u = plan.chunks();
        if (g_vis_par_state.active_chunks.compare_exchange_strong(
                expected_idle, num_chunks_u, std::memory_order_acq_rel)) {
            const auto* pair_u64 = static_cast<const uint64_t*>(ctx_pair);
            g_vis_par_state.active_owner.store(pair_u64[0], std::memory_order_relaxed);
            g_vis_par_state.active_deadline.store(pair_u64[1], std::memory_order_relaxed);
            g_vis_par_state.window.observe_submit(plan);
            g_vis_par_state.bounds.store(plan.bounds, std::memory_order_release);
            const auto count = plan.size();
            g_vis_par_state.acc_orig_items.fetch_add(static_cast<uint64_t>(count), std::memory_order_relaxed);
            g_vis_par_state.acc_chunks_sent.fetch_add(static_cast<uint64_t>(num_chunks_u), std::memory_order_relaxed);
            g_vis_par_state.acc_submits.fetch_add(1, std::memory_order_relaxed);
            g_orig_vis_par_submit(subdiv_buf, name, parent_sync, 0, static_cast<int32_t>(num_chunks_u), ctx_pair);
            return;
        }
    }

    g_orig_vis_par_submit(subdiv_buf, name, parent_sync, begin, end, ctx_pair);
}

int64_t __fastcall hooked_vis_par_item(uint64_t* ctx_pair, uint64_t worker_id, uint32_t item_idx) {
    const VisBatch plan{g_vis_par_state.bounds.load(std::memory_order_acquire)};
    if (!plan.bounds || !ctx_pair ||
        ctx_pair[0] != g_vis_par_state.active_owner.load(std::memory_order_relaxed) ||
        ctx_pair[1] != g_vis_par_state.active_deadline.load(std::memory_order_relaxed)) {
        return g_orig_vis_par_item(ctx_pair, worker_id, item_idx);
    }
    struct ChunkGuard {
        ~ChunkGuard() {
            uint32_t cur = g_vis_par_state.active_chunks.load(std::memory_order_relaxed);
            while (cur > 0u) {
                if (g_vis_par_state.active_chunks.compare_exchange_weak(
                        cur, cur - 1u, std::memory_order_acq_rel)) {
                    if (cur == 1u) {
                        g_vis_par_state.bounds.store(0u, std::memory_order_release);
                    }
                    break;
                }
            }
        }
    } chunk_guard;
    g_vis_par_state.window.observe_snapshot();
    const auto [start, stop] = plan.range(item_idx);
    if (start == stop) return 0;
    const int64_t deadline = static_cast<int64_t>(ctx_pair[1]);
    int64_t last_res = 0;
    uint64_t run_cnt = 0;
    for (uint32_t idx = start; idx < stop; ++idx) {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        if (now.QuadPart > deadline) {
            g_vis_par_state.acc_early_breaks.fetch_add(1, std::memory_order_relaxed);
            break;
        }
        last_res = g_orig_vis_par_item(ctx_pair, worker_id, static_cast<uint32_t>(idx));
        ++run_cnt;
    }
    if (run_cnt > 0) {
        g_vis_par_state.acc_items_run.fetch_add(run_cnt, std::memory_order_relaxed);
    }
    return last_res;
}

} // namespace

Rv4EngineHooks& Rv4EngineHooks::instance() {
    static Rv4EngineHooks inst;
    return inst;
}

Rv4EngineHooks::~Rv4EngineHooks() {
    uninstall();
}

uint8_t Rv4EngineHooks::install() {
    std::lock_guard<std::mutex> lk(g_hook_mutex);
    const uint8_t existing = g_installed_mask.load(std::memory_order_acquire);
    if (existing != 0) return existing;

    HMODULE hExe = GetModuleHandleW(nullptr);
    if (!hExe) return 0;

    MODULEINFO mi{};
    if (!GetModuleInformation(GetCurrentProcess(), hExe, &mi, sizeof(mi))) {
        return 0;
    }

    g_exe_base = reinterpret_cast<const uint8_t*>(mi.lpBaseOfDll);
    g_exe_size = static_cast<size_t>(mi.SizeOfImage);

    const Rv4BuildId build_id = detect_rv4_build(g_exe_base, g_exe_size);
    g_active = make_active_table(build_id);
    const Rv4SignatureReport sig = (build_id == Rv4BuildId::V222_154245)
        ? verify_rv4_v245_image(g_exe_base, g_exe_size)
        : verify_rv4_v222_image(g_exe_base, g_exe_size);
    if (!sig.prepare_render_ok && !sig.update_entities_ok && !sig.sqf_vm_ok && !sig.script_vm_sim_ok && !sig.csim_dowork_ok) {
        char bbuf[128];
        std::snprintf(bbuf, sizeof(bbuf),
            "Assinaturas RV4 nao encontradas neste executavel (build=%u) - hooks nativos desativados com seguranca.",
            static_cast<unsigned>(build_id));
        Logger::instance().warn("RV4Hooks", bbuf);
        return 0;
    }
    {
        char bbuf[128];
        std::snprintf(bbuf, sizeof(bbuf), "RV4 build detectada: %u (tabela ativa remapeada; campos 0 = hooks daquela função desligados)",
                      static_cast<unsigned>(build_id));
        Logger::instance().info("RV4Hooks", bbuf);
    }

    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    g_qpc_to_ms = (freq.QuadPart > 0) ? (1000.0 / static_cast<double>(freq.QuadPart)) : 0.0;

    const MH_STATUS mh_init = MH_Initialize();
    if (mh_init != MH_OK && mh_init != MH_ERROR_ALREADY_INITIALIZED) {
        Logger::instance().error("RV4Hooks", "Falha em MH_Initialize para hooks RV4");
        return 0;
    }

    uint8_t mask = 0;

    if (sig.prepare_render_ok) {
        void* addr = const_cast<uint8_t*>(g_exe_base + g_active.prepare_render);
        if (MH_CreateHook(addr, reinterpret_cast<void*>(&hooked_prepare_render_cell),
                          reinterpret_cast<void**>(&g_orig_prepare_render)) == MH_OK &&
            MH_EnableHook(addr) == MH_OK) {
            g_target_prepare_render = addr;
            mask |= 0x01u;
            char hbuf[160];
            std::snprintf(hbuf, sizeof(hbuf),
                "Hook Culling Visual Nativo instalado em Scene::ObjectListPrepareRender (+0x%X) [build %u]",
                g_active.prepare_render, static_cast<unsigned>(build_id));
            Logger::instance().info("RV4Hooks", hbuf);
        } else {
            char hbuf[128];
            std::snprintf(hbuf, sizeof(hbuf), "Falha ao instalar hook PrepareRenderCell (+0x%X)", g_active.prepare_render);
            Logger::instance().warn("RV4Hooks", hbuf);
        }
    }

    if (sig.update_entities_ok) {
        g_fn_pause_a     = g_active.pause_a ? reinterpret_cast<FnCheckPause>(const_cast<uint8_t*>(g_exe_base + g_active.pause_a)) : nullptr;
        g_fn_pause_b     = g_active.pause_b ? reinterpret_cast<FnCheckPause>(const_cast<uint8_t*>(g_exe_base + g_active.pause_b)) : nullptr;
        g_fn_subsys_1970 = g_active.subsys1970 ? reinterpret_cast<FnSubsys1970>(const_cast<uint8_t*>(g_exe_base + g_active.subsys1970)) : nullptr;
        g_fn_subsys_1978 = g_active.subsys1978 ? reinterpret_cast<FnSubsys1978>(const_cast<uint8_t*>(g_exe_base + g_active.subsys1978)) : nullptr;

        void* addr = const_cast<uint8_t*>(g_exe_base + g_active.update_entities);
        if (MH_CreateHook(addr, reinterpret_cast<void*>(&hooked_update_entities),
                          reinterpret_cast<void**>(&g_orig_update_entities)) == MH_OK &&
            MH_EnableHook(addr) == MH_OK) {
            g_target_update_entities = addr;
            mask |= 0x02u;
            char hbuf[192];
            std::snprintf(hbuf, sizeof(hbuf),
                "Hook LOD instalado em World::UpdateEntities (+0x%X) [build %u]%s",
                g_active.update_entities, static_cast<unsigned>(build_id),
                (g_active.sound_scene == 0 || g_active.pause_a == 0) ? " (detour delega ao nativo: som/pausa nao remapeados)" : "");
            Logger::instance().info("RV4Hooks", hbuf);
        } else {
            char hbuf[128];
            std::snprintf(hbuf, sizeof(hbuf), "Falha ao instalar hook UpdateEntities (+0x%X)", g_active.update_entities);
            Logger::instance().warn("RV4Hooks", hbuf);
        }
    }

    if (sig.sqf_vm_ok) {
        void* addr = const_cast<uint8_t*>(g_exe_base + g_active.sqf_vm);
        if (MH_CreateHook(addr, reinterpret_cast<void*>(&hooked_sqf_vm_execute),
                          reinterpret_cast<void**>(&g_orig_sqf_vm_execute)) == MH_OK &&
            MH_EnableHook(addr) == MH_OK) {
            g_target_sqf_vm_execute = addr;
            mask |= 0x04u;
            char hbuf[192];
            std::snprintf(hbuf, sizeof(hbuf),
                "Instrumentacao SQF VM instalada em GameState::Execute (+0x%X) [build %u; Sched/Unsched split]",
                g_active.sqf_vm, static_cast<unsigned>(build_id));
            Logger::instance().info("RV4Hooks", hbuf);
        } else {
            char hbuf[128];
            std::snprintf(hbuf, sizeof(hbuf), "Falha ao instalar instrumentacao SQF VM (+0x%X)", g_active.sqf_vm);
            Logger::instance().warn("RV4Hooks", hbuf);
        }
    }

    if (sig.script_vm_sim_ok) {
        void* addr = const_cast<uint8_t*>(g_exe_base + g_active.script_vm_sim);
        if (MH_CreateHook(addr, reinterpret_cast<void*>(&hooked_script_vm_simulate),
                          reinterpret_cast<void**>(&g_orig_script_vm_sim)) == MH_OK &&
            MH_EnableHook(addr) == MH_OK) {
            g_target_script_vm_sim = addr;
            mask |= 0x08u;
            char hbuf[192];
            std::snprintf(hbuf, sizeof(hbuf),
                "Limitador adaptativo do Scheduler SQF instalado em ScriptVM::Simulate (+0x%X) [build %u]",
                g_active.script_vm_sim, static_cast<unsigned>(build_id));
            Logger::instance().info("RV4Hooks", hbuf);
        } else {
            char hbuf[128];
            std::snprintf(hbuf, sizeof(hbuf), "Falha ao instalar limitador ScriptVM::Simulate (+0x%X)", g_active.script_vm_sim);
            Logger::instance().warn("RV4Hooks", hbuf);
        }
    }

    if (sig.usens_cb_ok && sig.usens_world_ok) {
        g_fn_qpc_elapsed_sec = g_active.qpc ? reinterpret_cast<FnQpcElapsedSec>(const_cast<uint8_t*>(g_exe_base + g_active.qpc)) : nullptr;
        g_fn_aibrain_update_sensors = g_active.aibrain ? reinterpret_cast<FnAiBrainUpdSens>(const_cast<uint8_t*>(g_exe_base + g_active.aibrain)) : nullptr;
        void* addr_cb = const_cast<uint8_t*>(g_exe_base + g_active.usens_cb);
        void* addr_ws = const_cast<uint8_t*>(g_exe_base + g_active.world_sens);
        if (MH_CreateHook(addr_cb, reinterpret_cast<void*>(&hooked_usens_unit_callback),
                          reinterpret_cast<void**>(&g_orig_usens_unit)) == MH_OK &&
            MH_CreateHook(addr_ws, reinterpret_cast<void*>(&hooked_world_update_sensors),
                          reinterpret_cast<void**>(&g_orig_world_update_sens)) == MH_OK &&
            MH_EnableHook(addr_cb) == MH_OK &&
            MH_EnableHook(addr_ws) == MH_OK) {
            g_target_usens_unit = addr_cb;
            g_target_world_update_sens = addr_ws;
            mask |= 0x80u;
            char hbuf[224];
            std::snprintf(hbuf, sizeof(hbuf),
                "Bridge uSens & AI Plan instalada em +0x%X & World::UpdateSensors (+0x%X) [build %u]%s",
                g_active.usens_cb, g_active.world_sens, static_cast<unsigned>(build_id),
                (g_active.qpc == 0) ? " (callback delega ao nativo: QPC nao remapeado)" : "");
            Logger::instance().info("RV4Hooks", hbuf);
        } else {
            char hbuf[160];
            std::snprintf(hbuf, sizeof(hbuf), "Falha ao instalar Bridge uSens (+0x%X / +0x%X)",
                          g_active.usens_cb, g_active.world_sens);
            Logger::instance().warn("RV4Hooks", hbuf);
        }
    }

    // EXP-1 (154245): hooks de captura (AiBrain) + serialização de inserts; submit só roda com a flag ligada.
    if (kUsensTransplantQuarantined) {
        Logger::instance().info("RV4Hooks", "EXP-1 quarantined: native sensor order");
    } else if (build_id == Rv4BuildId::V222_154245 && sig.usens_transplant_ok) {
        auto set_fn = [&](uint32_t rva) -> void* {
            return rva ? static_cast<void*>(const_cast<uint8_t*>(g_exe_base + rva)) : nullptr;
        };
        g_fn_desc_init = reinterpret_cast<FnJobDescInit>(set_fn(g_active.desc_init));
        g_fn_job_enqueue = reinterpret_cast<FnJobEnqueue>(set_fn(g_active.job_enqueue));
        g_fn_job_wake = reinterpret_cast<FnJobWake>(set_fn(g_active.job_wake));
        g_fn_slice_init = reinterpret_cast<FnSliceItemInit>(set_fn(g_active.slice_init));
        void* addr_ab = set_fn(g_active.aibrain);
        void* addr_ia = set_fn(g_active.insert_a);
        void* addr_ib = set_fn(g_active.insert_b);
        const bool hooks_ok = addr_ab && addr_ia && addr_ib &&
            MH_CreateHook(addr_ab, reinterpret_cast<void*>(&hooked_aibrain),
                          reinterpret_cast<void**>(&g_orig_aibrain_hook)) == MH_OK &&
            MH_EnableHook(addr_ab) == MH_OK &&
            MH_CreateHook(addr_ia, reinterpret_cast<void*>(&hooked_sensor_insert_a),
                          reinterpret_cast<void**>(&g_orig_insert_a)) == MH_OK &&
            MH_EnableHook(addr_ia) == MH_OK &&
            MH_CreateHook(addr_ib, reinterpret_cast<void*>(&hooked_sensor_insert_b),
                          reinterpret_cast<void**>(&g_orig_insert_b)) == MH_OK &&
            MH_EnableHook(addr_ib) == MH_OK;
        if (hooks_ok) {
            g_transplant_api_ready = true;
            Logger::instance().info("RV4Hooks",
                "EXP-1 captura pronta, ativacao requer opt-in e API nativa completa");
        } else {
            Logger::instance().warn("RV4Hooks", "EXP-1: falha ao instalar hooks de captura/insert — transplante permanece desligado");
        }
    }

    if (sig.jobmgr_unlock_ok) {
        g_fn_worker_ctx_init = g_active.worker_ctx ? reinterpret_cast<FnWorkerCtxInit>(const_cast<uint8_t*>(g_exe_base + g_active.worker_ctx)) : nullptr;
        g_fn_worker_thread_spawn = g_active.worker_spawn ? reinterpret_cast<FnWorkerThreadSpawn>(const_cast<uint8_t*>(g_exe_base + g_active.worker_spawn)) : nullptr;
        g_addr_enfworkshort_loop = g_active.enf_loop ? const_cast<uint8_t*>(g_exe_base + g_active.enf_loop) : nullptr;
        void* addr_gwc = const_cast<uint8_t*>(g_exe_base + g_active.get_worker_count);
        if (MH_CreateHook(addr_gwc, reinterpret_cast<void*>(&hooked_get_worker_count),
                          reinterpret_cast<void**>(&g_orig_get_worker_count)) == MH_OK &&
            MH_EnableHook(addr_gwc) == MH_OK) {
            g_target_get_worker_count = addr_gwc;
        }
        g_jobmgr_unlock_capable.store(true, std::memory_order_release);
        Logger::instance().info("CPUUnlock",
            "GJobManager CPU Unlocker pronto (+0x3FC900 / +0x3FEB20 / +0x3FE7B0 / +0x400150) — aguardando primeiro frame para expandir enfWorkShort");
    }

    // v0.9.16: Native EachFrame MissionEventHandler Profiler & Selective Auto-Throttle
    // (0x138C340 + 0x04D5560, nil_vtbl = 0x1DA7868 comprovados no Hex-Rays 154245)
    if (sig.trigger_mission_eh_ok && sig.eh_item_eval_ok &&
        g_active.trigger_meh != 0 && g_active.eh_item_eval != 0 && g_active.nil_vtbl != 0) {
        void* addr_tmeh = const_cast<uint8_t*>(g_exe_base + g_active.trigger_meh);
        void* addr_ehe  = const_cast<uint8_t*>(g_exe_base + g_active.eh_item_eval);
        if (MH_CreateHook(addr_ehe, reinterpret_cast<void*>(&hooked_eh_item_evaluate),
                          reinterpret_cast<void**>(&g_orig_eh_item_eval)) == MH_OK &&
            MH_CreateHook(addr_tmeh, reinterpret_cast<void*>(&hooked_trigger_mission_eh),
                          reinterpret_cast<void**>(&g_orig_trigger_mission_eh)) == MH_OK &&
            MH_EnableHook(addr_ehe) == MH_OK &&
            MH_EnableHook(addr_tmeh) == MH_OK) {
            g_target_eh_item_eval = addr_ehe;
            g_target_trigger_mission_eh = addr_tmeh;
            char efbuf[192];
            std::snprintf(efbuf, sizeof(efbuf),
                "v0.9.16 EachFrame Profiler + Auto-Throttle nativo ativo (+0x%X / +0x%X, nil_vtbl=+0x%X)",
                g_active.trigger_meh, g_active.eh_item_eval, g_active.nil_vtbl);
            Logger::instance().info("RV4Hooks", efbuf);
        } else {
            Logger::instance().warn("RV4Hooks", "v0.9.16 Falha ao instalar hooks EachFrame nativos");
        }
    }
    // v0.9.16: Native Entity::SimulateStep (0x10F89D0) distance-based step-rate LOD
    if (sig.entity_sim_step_ok && g_active.entity_sim_step != 0) {
        void* addr_ess = const_cast<uint8_t*>(g_exe_base + g_active.entity_sim_step);
        if (MH_CreateHook(addr_ess, reinterpret_cast<void*>(&hooked_entity_sim_step),
                          reinterpret_cast<void**>(&g_orig_entity_sim_step)) == MH_OK &&
            MH_EnableHook(addr_ess) == MH_OK) {
            g_target_entity_sim_step = addr_ess;
            Logger::instance().info("RV4Hooks",
                "v0.9.16 Hook Entity::SimulateStep LOD nativo instalado (+0x10F89D0): step-rate por distancia com acumulador dt nativo");
        } else {
            Logger::instance().warn("RV4Hooks", "v0.9.16 Falha ao instalar hook Entity::SimulateStep (+0x10F89D0)");
        }
    }

    uint8_t pmask = 0;
    auto install_probe = [&](bool ok, uint32_t rva, void* detour, void** orig, void*& target, uint8_t bit) {
        if (!ok || rva == 0) return;
        void* addr = const_cast<uint8_t*>(g_exe_base + rva);
        if (MH_CreateHook(addr, detour, orig) == MH_OK && MH_EnableHook(addr) == MH_OK) {
            target = addr;
            pmask |= bit;
        }
    };
    install_probe(sig.probe_sim_scripts_ok, g_active.sim_scripts,
                  reinterpret_cast<void*>(&hooked_probe_sim_scripts),
                  reinterpret_cast<void**>(&g_orig_sim_scripts), g_target_sim_scripts, 0x01u);
    install_probe(sig.probe_sim_ai_ok, g_active.sim_ai,
                  reinterpret_cast<void*>(&hooked_probe_sim_ai),
                  reinterpret_cast<void**>(&g_orig_sim_ai), g_target_sim_ai, 0x02u);
    install_probe(sig.probe_par_sim_ok, g_active.par_sim,
                  reinterpret_cast<void*>(&hooked_probe_par_sim),
                  reinterpret_cast<void**>(&g_orig_par_sim), g_target_par_sim, 0x04u);
    install_probe(sig.probe_job_wait_ok, g_active.job_wait,
                  reinterpret_cast<void*>(&hooked_probe_job_wait),
                  reinterpret_cast<void**>(&g_orig_job_wait), g_target_job_wait, 0x08u);
    install_probe(sig.probe_sensor_main_ok, g_active.sensor_list,
                  reinterpret_cast<void*>(&hooked_probe_sensor_main),
                  reinterpret_cast<void**>(&g_orig_sensor_main), g_target_sensor_main, 0x10u);
    install_probe(sig.probe_scene_draw_ok, g_active.scene_draw,
                  reinterpret_cast<void*>(&hooked_probe_scene_draw),
                  reinterpret_cast<void**>(&g_orig_scene_draw), g_target_scene_draw, 0x20u);
    if (sig.post_sim_entities_ok && g_active.post_sim != 0) {
        void* addr_ps = const_cast<uint8_t*>(g_exe_base + g_active.post_sim);
        if (MH_CreateHook(addr_ps, reinterpret_cast<void*>(&hooked_post_sim_entities),
                          reinterpret_cast<void**>(&g_orig_post_sim_entities)) == MH_OK &&
            MH_EnableHook(addr_ps) == MH_OK) {
            g_target_post_sim_entities = addr_ps;
            Logger::instance().info("RV4Hooks",
                "Hook LOD Pos-Simulacao instalado em World::PostSimEntities (+0x13D5930 @154220 / +0x13EAB70 @154245)");
        }
    }
    if (sig.job_vis_par_ok && g_active.vis_par_submit != 0 && g_active.vis_par_item != 0) {
        void* addr_vs = const_cast<uint8_t*>(g_exe_base + g_active.vis_par_submit);
        void* addr_vi = const_cast<uint8_t*>(g_exe_base + g_active.vis_par_item);
        if (MH_CreateHook(addr_vi, reinterpret_cast<void*>(&hooked_vis_par_item),
                          reinterpret_cast<void**>(&g_orig_vis_par_item)) == MH_OK &&
            MH_CreateHook(addr_vs, reinterpret_cast<void*>(&hooked_vis_par_submit),
                          reinterpret_cast<void**>(&g_orig_vis_par_submit)) == MH_OK &&
            MH_EnableHook(addr_vi) == MH_OK &&
            MH_EnableHook(addr_vs) == MH_OK) {
            g_target_vis_par_item = addr_vi;
            g_target_vis_par_submit = addr_vs;
            Logger::instance().info("RV4Hooks",
                "v0.9.7 Hook jobVisPar Chunking instalado (+0x15C5D0 / +0x15EC40): 96 chunks + early-break no deadline");
        } else {
            Logger::instance().warn("RV4Hooks", "v0.9.7 Falha ao instalar hooks jobVisPar Chunking");
        }
    }
    if (!kUsensTransplantQuarantined && sig.native_parallel_for_ok && build_id == Rv4BuildId::V222_154245) {
        if (sig.sensor_vis_query_ok) {
            void* addr_svq = const_cast<uint8_t*>(g_exe_base + rv4_v245::kRvaSensorVisQuery);
            if (MH_CreateHook(addr_svq, reinterpret_cast<void*>(&hooked_sensor_vis_query),
                              reinterpret_cast<void**>(&g_orig_sensor_vis_query)) == MH_OK &&
                MH_EnableHook(addr_svq) == MH_OK) {
                g_target_sensor_vis_query = addr_svq;
                Logger::instance().info("RV4Hooks", "v0.9.14 Guard SensorList::UpdateVisibility (+0x160050) instalado (shared_mutex fast-path / unique_lock realloc)");
            } else {
                Logger::instance().warn("RV4Hooks", "v0.9.14 Falha ao instalar guard SensorList::UpdateVisibility (+0x160050)");
            }
        }
        if (sig.ai_target_side_update_ok) {
            void* addr_atsu = const_cast<uint8_t*>(g_exe_base + rv4_v245::kRvaAiTargetSideUpdate);
            if (MH_CreateHook(addr_atsu, reinterpret_cast<void*>(&hooked_ai_target_side_update),
                              reinterpret_cast<void**>(&g_orig_ai_target_side_update)) == MH_OK &&
                MH_EnableHook(addr_atsu) == MH_OK) {
                g_target_ai_target_side_update = addr_atsu;
                Logger::instance().info("RV4Hooks", "v0.9.14 Guard AiTargetSideUpdate (+0x158FD30) instalado (64-shard recursive_mutex)");
            } else {
                Logger::instance().warn("RV4Hooks", "v0.9.14 Falha ao instalar guard AiTargetSideUpdate (+0x158FD30)");
            }
        }
        g_fn_native_parallel_for = reinterpret_cast<FnNativeParallelFor>(
            const_cast<uint8_t*>(g_exe_base + rv4_v245::kRvaNativeParallelFor));
        Logger::instance().info("RV4Hooks",
            "Primitiva nativa ParallelFor 12T disponivel");
    }
    // v0.9.10 ROLLBACK: paralelizar 0x138A8A0 -> 0x10F8390 (Entity::Simulate vtable+3000) causou deadlock
    // (locks nao-reentrantes dentro de Entity::Simulate). Mantido desligado conforme regra de gate.
    if (false && sig.sim_ent_12t_ok && build_id == Rv4BuildId::V222_154245) {
        g_fn_sim_ent_tier_item = reinterpret_cast<FnSimEntTierItem>(
            const_cast<uint8_t*>(g_exe_base + rv4_v245::kRvaSimEntTierItem));
        void* addr_se = const_cast<uint8_t*>(g_exe_base + rv4_v245::kRvaSimEntTierLoop);
        if (MH_CreateHook(addr_se, reinterpret_cast<void*>(&hooked_sim_ent_tier_loop),
                          reinterpret_cast<void**>(&g_orig_sim_ent_tier_loop)) == MH_OK &&
            MH_EnableHook(addr_se) == MH_OK) {
            g_target_sim_ent_tier_loop = addr_se;
            Logger::instance().info("RV4Hooks",
                "v0.9.10 Hook SimEnt12T instalado (+0x138A8A0 -> 0x138C700): simulacao de entidades Tiers 0-3 em 12 workers");
        }
    }
    install_sim_substep_patch(sig.sim_substep_ok, build_id, g_exe_base, g_exe_size);
    g_probe_mask.store(pmask, std::memory_order_release);
    if (pmask != 0) {
        char pbuf[160];
        std::snprintf(pbuf, sizeof(pbuf),
                      "RV4 Frame Budget Probe lock-free instalado [0x%02X] (Scripts/SimAI/ParSim/JobWait/SensorMain/SceneDraw)",
                      static_cast<unsigned>(pmask));
        Logger::instance().info("RV4Hooks", pbuf);
    }

    // v0.7.0: Install Async RPT I/O offload (WriteFile / FlushFileBuffers -> CCX1 worker thread)
    if (HMODULE hK32 = GetModuleHandleW(L"kernel32.dll")) {
        void* pWrite = reinterpret_cast<void*>(GetProcAddress(hK32, "WriteFile"));
        void* pFlush = reinterpret_cast<void*>(GetProcAddress(hK32, "FlushFileBuffers"));
        if (pWrite && pFlush &&
            MH_CreateHook(pWrite, reinterpret_cast<void*>(&hooked_write_file),
                          reinterpret_cast<void**>(&g_orig_write_file)) == MH_OK &&
            MH_CreateHook(pFlush, reinterpret_cast<void*>(&hooked_flush_file_buffers),
                          reinterpret_cast<void**>(&g_orig_flush_file_buffers)) == MH_OK) {
            g_rpt_worker_running.store(true, std::memory_order_release);
            g_rpt_worker_thread = std::thread(rpt_worker_loop);
            if (MH_EnableHook(pWrite) == MH_OK && MH_EnableHook(pFlush) == MH_OK) {
                g_target_write_file = pWrite;
                g_target_flush_file = pFlush;
                Logger::instance().info("RV4Hooks",
                    "Offload Assincrono de .rpt ativado (WriteFile/FlushFileBuffers -> CCX1)");
            }
        }
    }

    g_installed_mask.store(mask, std::memory_order_release);
    return mask;
}

void Rv4EngineHooks::uninstall() {
    std::lock_guard<std::mutex> lk(g_hook_mutex);
    if (g_installed_mask.exchange(0, std::memory_order_acq_rel) == 0) {
        return;
    }
    if (g_target_prepare_render) {
        MH_DisableHook(g_target_prepare_render);
        MH_RemoveHook(g_target_prepare_render);
        g_target_prepare_render = nullptr;
    }
    if (g_target_update_entities) {
        MH_DisableHook(g_target_update_entities);
        MH_RemoveHook(g_target_update_entities);
        g_target_update_entities = nullptr;
    }
    if (g_target_sqf_vm_execute) {
        MH_DisableHook(g_target_sqf_vm_execute);
        MH_RemoveHook(g_target_sqf_vm_execute);
        g_target_sqf_vm_execute = nullptr;
    }
    if (g_target_script_vm_sim) {
        MH_DisableHook(g_target_script_vm_sim);
        MH_RemoveHook(g_target_script_vm_sim);
        g_target_script_vm_sim = nullptr;
    }
    if (g_target_csim_dowork) {
        MH_DisableHook(g_target_csim_dowork);
        MH_RemoveHook(g_target_csim_dowork);
        g_target_csim_dowork = nullptr;
    }
    if (g_target_eh_item_eval) {
        MH_DisableHook(g_target_eh_item_eval);
        MH_RemoveHook(g_target_eh_item_eval);
        g_target_eh_item_eval = nullptr;
    }
    if (g_target_trigger_mission_eh) {
        MH_DisableHook(g_target_trigger_mission_eh);
        MH_RemoveHook(g_target_trigger_mission_eh);
        g_target_trigger_mission_eh = nullptr;
    }
    auto remove_probe = [](void*& target) {
        if (target) {
            MH_DisableHook(target);
            MH_RemoveHook(target);
            target = nullptr;
        }
    };
    remove_probe(g_target_sim_scripts);
    remove_probe(g_target_sim_ai);
    remove_probe(g_target_par_sim);
    remove_probe(g_target_job_wait);
    g_main_tid.store(0, std::memory_order_relaxed);
    g_last_probe_job_wait_ms.store(0, std::memory_order_relaxed);
    remove_probe(g_target_sensor_main);
    remove_probe(g_target_scene_draw);
    remove_probe(g_target_usens_unit);
    remove_probe(g_target_world_update_sens);
    remove_probe(g_target_get_worker_count);
    remove_probe(g_target_post_sim_entities);

    remove_probe(g_target_vis_par_submit);
    uninstall_sim_substep_patch();
    remove_probe(g_target_sim_ent_tier_loop);
    remove_probe(g_target_vis_par_item);
    remove_probe(g_target_sensor_vis_query);
    remove_probe(g_target_ai_target_side_update);
    remove_probe(g_target_entity_sim_step);
    g_cached_cam_valid.store(false, std::memory_order_relaxed);
    g_probe_mask.store(0, std::memory_order_release);
    if (g_target_write_file) {
        MH_DisableHook(g_target_write_file);
        MH_RemoveHook(g_target_write_file);
        g_target_write_file = nullptr;
    }
    if (g_target_flush_file) {
        MH_DisableHook(g_target_flush_file);
        MH_RemoveHook(g_target_flush_file);
        g_target_flush_file = nullptr;
    }
    if (g_rpt_worker_running.exchange(false, std::memory_order_acq_rel)) {
        g_rpt_cv.notify_all();
        if (g_rpt_worker_thread.joinable()) {
            g_rpt_worker_thread.join();
        }
    }
}

uint8_t Rv4EngineHooks::active_mask() const noexcept {
    return g_installed_mask.load(std::memory_order_acquire);
}

void Rv4EngineHooks::set_config(const SharedConfigPod& cfg) noexcept {
    const uint32_t s = g_cfg_seq.load(std::memory_order_relaxed);
    g_cfg_seq.store(s + 1u, std::memory_order_release);
    g_cfg_pod = cfg;
    std::atomic_thread_fence(std::memory_order_release);
    g_cfg_seq.store(s + 2u, std::memory_order_release);
}

void Rv4EngineHooks::on_present_frame(float last_frame_ms, float avg_frame_ms, uint32_t main_tid) noexcept {
    const auto previous_tid = g_main_tid.exchange(main_tid, std::memory_order_relaxed);
    const auto wait_ticks = tl_job_wait.drain();
    g_frame_index.fetch_add(1, std::memory_order_relaxed);
    {
        Vec3 cam_now{};
        if (seh_read_camera_pos(g_exe_base, &cam_now)) {
            g_cached_cam_pos = cam_now;
            g_cached_cam_valid.store(true, std::memory_order_relaxed);
        } else {
            g_cached_cam_valid.store(false, std::memory_order_relaxed);
        }
    }
    if (g_vis_par_state.acc_submits.load(std::memory_order_relaxed) >= 40) {
        const uint64_t subs = g_vis_par_state.acc_submits.exchange(0, std::memory_order_relaxed);
        const uint64_t orig = g_vis_par_state.acc_orig_items.exchange(0, std::memory_order_relaxed);
        const uint64_t chks = g_vis_par_state.acc_chunks_sent.exchange(0, std::memory_order_relaxed);
        const uint64_t runs = g_vis_par_state.acc_items_run.exchange(0, std::memory_order_relaxed);
        const uint64_t brks = g_vis_par_state.acc_early_breaks.exchange(0, std::memory_order_relaxed);
        if (g_vis_par_state.window.overlap_seen() &&
            !g_vis_par_state.overlap_reported.exchange(true, std::memory_order_relaxed)) {
            Logger::instance().warn("VisParChunk",
                "jobVisPar submission before all grouped snapshots. Batch identity unverified");
        }
        if (subs > 0) {
            char vbuf[192];
            std::snprintf(vbuf, sizeof(vbuf),
                "jobVisPar chunking (%llu submits): avg_orig=%llu -> avg_chunks=%llu | avg_run=%llu early_breaks=%llu",
                static_cast<unsigned long long>(subs),
                static_cast<unsigned long long>(orig / subs),
                static_cast<unsigned long long>(chks / subs),
                static_cast<unsigned long long>(runs / subs),
                static_cast<unsigned long long>(brks));
            Logger::instance().info("VisParChunk", vbuf);
        }
    }
    try_unlock_gjobmanager_once();
    if (std::isfinite(avg_frame_ms) && avg_frame_ms > 0.1f) {
        g_last_avg_frame_ms.store(avg_frame_ms, std::memory_order_relaxed);
    }

    // Publish and reset per-frame counters
    g_last_cells_rendered.store(g_acc_cells_rendered.exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);
    g_last_cells_culled.store(g_acc_cells_culled.exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);
    g_last_entities_updated.store(g_acc_entities_updated.exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);
    g_last_entities_throttled.store(g_acc_entities_throttled.exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);

    const uint64_t sqf_ticks = g_acc_sqf_qpc_ticks.exchange(0, std::memory_order_relaxed);
    const uint64_t sqf_sched_ticks = g_acc_sqf_sched_ticks.exchange(0, std::memory_order_relaxed);
    const uint64_t sqf_unsched_ticks = g_acc_sqf_unsched_ticks.exchange(0, std::memory_order_relaxed);
    const uint64_t sqf_peak  = g_acc_sqf_peak_ticks.exchange(0, std::memory_order_relaxed);
    g_last_sqf_calls.store(g_acc_sqf_calls.exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);
    g_last_sqf_sched_clamps.store(g_acc_sqf_sched_clamps.exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);
    g_last_sqf_ms.store(static_cast<float>(static_cast<double>(sqf_ticks) * g_qpc_to_ms), std::memory_order_relaxed);
    g_last_sqf_sched_ms.store(static_cast<float>(static_cast<double>(sqf_sched_ticks) * g_qpc_to_ms), std::memory_order_relaxed);
    g_last_sqf_unsched_ms.store(static_cast<float>(static_cast<double>(sqf_unsched_ticks) * g_qpc_to_ms), std::memory_order_relaxed);
    g_last_sqf_peak_ms.store(static_cast<float>(static_cast<double>(sqf_peak) * g_qpc_to_ms), std::memory_order_relaxed);

    g_last_vhc_parallel.store(g_acc_vhc_parallel.exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);
    g_last_vhc_def_kept.store(g_acc_vhc_def_kept.exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);
    g_last_vhc_def_throt.store(g_acc_vhc_def_throt.exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);
    g_last_rpt_async_writes.store(g_acc_rpt_async_writes.exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);

    const uint64_t ef_ticks = g_acc_eachframe_qpc_ticks.exchange(0, std::memory_order_relaxed);
    g_last_eachframe_ms.store(static_cast<float>(static_cast<double>(ef_ticks) * g_qpc_to_ms), std::memory_order_relaxed);
    g_last_eachframe_handlers.store(g_acc_eachframe_handlers.exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);
    g_last_eachframe_skipped.store(g_acc_eachframe_skipped.exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);

    auto update_ema = [](uint64_t ticks, std::atomic<float>& out) {
        const float ms = static_cast<float>(static_cast<double>(ticks) * g_qpc_to_ms);
        const float prev = out.load(std::memory_order_relaxed);
        out.store((prev <= 0.001f) ? ms : (prev * 0.85f + ms * 0.15f), std::memory_order_relaxed);
    };
    auto flush_ema = [&](std::atomic<uint64_t>& acc, std::atomic<float>& out) {
        update_ema(acc.exchange(0, std::memory_order_relaxed), out);
    };
    flush_ema(g_acc_probe_scripts, g_last_probe_scripts_ms);
    flush_ema(g_acc_probe_sim_ai, g_last_probe_sim_ai_ms);
    flush_ema(g_acc_probe_par_sim, g_last_probe_par_sim_ms);
    if (previous_tid == main_tid && main_tid) update_ema(wait_ticks, g_last_probe_job_wait_ms);
    else g_last_probe_job_wait_ms.store(0, std::memory_order_relaxed);
    flush_ema(g_acc_probe_sensor_main, g_last_probe_sensor_main_ms);
    flush_ema(g_acc_probe_scene_draw, g_last_probe_scene_draw_ms);
    flush_ema(g_acc_usens_wall_ticks, g_last_usens_wall_ms);
    g_last_usens_run.store(g_acc_usens_run.exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);
    g_last_usens_skipped.store(g_acc_usens_skipped.exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);
    g_last_ai_plan_clamps.store(g_acc_ai_plan_clamps.exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);

    const SharedConfigPod cfg = read_cfg_lockfree();

    // Advance automatic 30s A/B Benchmark state machine if requested
    g_benchmark.check_trigger(cfg.benchmark_request_id);
    g_benchmark.on_frame_ms(last_frame_ms);

    const bool bypass = g_benchmark.should_bypass_optimizations();
    g_bench_bypass.store(bypass, std::memory_order_relaxed);
    update_sim_substep_adaptive(cfg, bypass, avg_frame_ms);

    g_pub_bench_phase.store(static_cast<uint8_t>(g_benchmark.phase()), std::memory_order_relaxed);
    g_pub_bench_rem_s.store(g_benchmark.phase_remaining_sec(), std::memory_order_relaxed);
    g_pub_bench_off_fps.store(g_benchmark.off_avg_fps(), std::memory_order_relaxed);
    g_pub_bench_off_p95.store(g_benchmark.off_p95_ms(), std::memory_order_relaxed);
    g_pub_bench_on_fps.store(g_benchmark.on_avg_fps(), std::memory_order_relaxed);
    g_pub_bench_on_p95.store(g_benchmark.on_p95_ms(), std::memory_order_relaxed);

    if (g_benchmark.consume_completed_event()) {
        const float off_fps = g_benchmark.off_avg_fps();
        const float on_fps  = g_benchmark.on_avg_fps();
        const float delta_fps = on_fps - off_fps;
        const float pct = (off_fps > 0.1f) ? ((delta_fps / off_fps) * 100.0f) : 0.0f;
        char msg[256];
        std::snprintf(msg, sizeof(msg),
                      "RESULTADO BENCHMARK A/B: OFF=%.1f FPS (p95 %.2fms) -> ON=%.1f FPS (p95 %.2fms) | Ganho: %+.1f FPS (%+.1f%%)",
                      off_fps, g_benchmark.off_p95_ms(),
                      on_fps, g_benchmark.on_p95_ms(),
                      delta_fps, pct);
        Logger::instance().info("Benchmark", msg);
    }

    // Update adaptive 60 FPS visual & simulation LOD thresholds
    // v0.9.4: Auto-engage visual GridCell & shadow culling ONLY during dense cell spikes (SceneDraw > 2.65ms & FPS < target)
    const float target_ms_gate = (cfg.target_fps >= 20.0f) ? (1000.0f / cfg.target_fps) : 16.67f;
    const float sd_ema_ms = g_last_probe_scene_draw_ms.load(std::memory_order_relaxed);
    bool auto_cull = g_auto_scenedraw_cull.load(std::memory_order_relaxed);
    if (cfg.enabled == 0 || bypass) {
        auto_cull = false;
    } else if (!auto_cull && sd_ema_ms > 2.65f && avg_frame_ms > target_ms_gate * 1.12f) {
        auto_cull = true;
    } else if (auto_cull && (sd_ema_ms < 1.80f || avg_frame_ms < target_ms_gate * 0.98f)) {
        auto_cull = false;
    }
    g_auto_scenedraw_cull.store(auto_cull, std::memory_order_relaxed);

    SharedConfigPod eff_cfg = cfg;
    if (auto_cull) {
        eff_cfg.engine_culling_enabled = 1;
        eff_cfg.engine_shadow_cull_enabled = 1;
    }

    const float dt_sec = (std::isfinite(last_frame_ms) && last_frame_ms > 0.1f && last_frame_ms < 250.0f)
        ? (last_frame_ms * 0.001f)
        : 0.0166f;
    g_adaptive.update_frame_budget(dt_sec, avg_frame_ms, eff_cfg);

    // v0.9.16: Log periodico (~10s) do breakdown de JobWait por caller + stats do EntitySimStep LOD
    g_jobwait_log_timer_sec += dt_sec;
    if (g_jobwait_log_timer_sec >= 10.0f) {
        const float win_sec = g_jobwait_log_timer_sec;
        g_jobwait_log_timer_sec = 0.0f;
        uint64_t b_ticks[kJobWaitBuckets]{};
        uint64_t total_b_ticks = 0;
        for (size_t i = 0; i < kJobWaitBuckets; ++i) {
            b_ticks[i] = g_acc_jobwait_buckets[i].exchange(0, std::memory_order_relaxed);
            total_b_ticks += b_ticks[i];
        }
        const uint64_t es_run = g_acc_entsim_lod_run.exchange(0, std::memory_order_relaxed);
        const uint64_t es_skp = g_acc_entsim_lod_skip.exchange(0, std::memory_order_relaxed);
        if (total_b_ticks > 0 || (es_run + es_skp) > 0) {
            const float inv_frames = (win_sec > 0.1f && avg_frame_ms > 0.5f)
                ? (1.0f / std::max(1.0f, (win_sec * 1000.0f) / avg_frame_ms))
                : 0.01f;
            size_t order[kJobWaitBuckets] = {0, 1, 2, 3, 4, 5, 6, 7};
            std::sort(order, order + kJobWaitBuckets, [&](size_t a, size_t b) {
                return b_ticks[a] > b_ticks[b];
            });
            auto to_ms = [&](size_t idx) {
                return static_cast<float>(static_cast<double>(b_ticks[idx]) * g_qpc_to_ms) * inv_frames;
            };
            char jbuf[256];
            std::snprintf(jbuf, sizeof(jbuf),
                "JobWait Top3: %s=%.2fms | %s=%.2fms | %s=%.2fms || EntSimLOD: run=%llu skip=%llu (%.0f%%) | EF_skip=%u",
                kJobWaitBucketNames[order[0]], to_ms(order[0]),
                kJobWaitBucketNames[order[1]], to_ms(order[1]),
                kJobWaitBucketNames[order[2]], to_ms(order[2]),
                static_cast<unsigned long long>(es_run),
                static_cast<unsigned long long>(es_skp),
                (es_run + es_skp) > 0 ? (100.0 * static_cast<double>(es_skp) / static_cast<double>(es_run + es_skp)) : 0.0,
                g_last_eachframe_skipped.load(std::memory_order_relaxed));
            Logger::instance().info("JobWaitMap", jbuf);
        }
    }
    g_pub_obj_dist_m.store(g_adaptive.adaptive_obj_dist_m(), std::memory_order_relaxed);
    g_pub_shd_dist_m.store(g_adaptive.adaptive_shadow_dist_m(), std::memory_order_relaxed);
    g_pub_sim_stride.store(g_adaptive.active_sim_stride(), std::memory_order_relaxed);
    g_pub_no_gain_rollback.store(g_adaptive.is_no_gain_rollback(), std::memory_order_relaxed);

    // v0.7.1: Publish Top 5 SQF Offenders every 1.0 second
    {
        std::lock_guard<std::mutex> lk(g_sqf_offender_mutex);
        g_sqf_offender_window_sec += dt_sec;
        if (g_sqf_offender_window_sec >= 1.0f) {
            const float inv_sec = 1.0f / std::max(0.5f, g_sqf_offender_window_sec);
            SqfOffenderEntry ranked[kSqfOffenderPoolSize]{};
            size_t count = 0;
            for (size_t i = 0; i < kSqfOffenderPoolSize; ++i) {
                if (!g_sqf_offender_acc[i].used) continue;
                auto& r = ranked[count++];
                std::memcpy(r.label, g_sqf_offender_acc[i].label, sizeof(r.label));
                r.total_ms_per_sec = static_cast<float>(g_sqf_offender_acc[i].total_ms) * inv_sec;
                r.peak_ms = g_sqf_offender_acc[i].peak_ms;
                r.calls_per_sec = static_cast<uint32_t>(static_cast<float>(g_sqf_offender_acc[i].calls) * inv_sec + 0.5f);
                r.is_scheduled = g_sqf_offender_acc[i].is_scheduled;
                g_sqf_offender_acc[i] = {};
            }
            std::sort(ranked, ranked + count, [](const SqfOffenderEntry& a, const SqfOffenderEntry& b) {
                return a.total_ms_per_sec > b.total_ms_per_sec;
            });
            const size_t pub_n = std::min(count, static_cast<size_t>(kMaxSqfOffenders));
            g_pub_sqf_offender_count = static_cast<uint32_t>(pub_n);
            for (size_t i = 0; i < pub_n; ++i) {
                g_pub_sqf_offenders[i] = ranked[i];
            }
            g_sqf_offender_window_sec = 0.0f;
        }
    }

    // v0.8.0: Publish Top 8 EachFrame MissionEventHandlers every 1.0 second
    {
        std::lock_guard<std::mutex> lk(g_eachframe_mutex);
        g_eachframe_window_sec += dt_sec;
        if (g_eachframe_window_sec >= 1.0f) {
            const float inv_sec = 1.0f / std::max(0.5f, g_eachframe_window_sec);
            EachFrameEntry ranked[kEachFramePoolSize]{};
            size_t count = 0;
            for (size_t i = 0; i < kEachFramePoolSize; ++i) {
                auto& e = g_eachframe_pool[i];
                if (!e.used) continue;
                if (e.win_calls == 0 && e.win_skipped == 0) {
                    e.used = false;
                    continue;
                }
                auto& r = ranked[count++];
                r.handler_id = e.handler_id;
                r.avg_ms_per_frame = (e.win_calls > 0) ? (e.win_total_ms / static_cast<float>(e.win_calls)) : e.ema_ms;
                r.peak_ms = e.win_peak_ms;
                r.calls_per_sec = static_cast<uint32_t>(static_cast<float>(e.win_calls) * inv_sec + 0.5f);
                r.skipped_per_sec = static_cast<uint32_t>(static_cast<float>(e.win_skipped) * inv_sec + 0.5f);
                r.effective_divisor = e.last_divisor;
                r.user_override = e.last_override;
                r.whitelisted = e.whitelisted ? 1u : 0u;
                std::memcpy(r.source, e.source, sizeof(r.source));

                e.win_total_ms = 0.0f;
                e.win_peak_ms = 0.0f;
                e.win_calls = 0;
                e.win_skipped = 0;
            }
            std::sort(ranked, ranked + count, [](const EachFrameEntry& a, const EachFrameEntry& b) {
                return a.avg_ms_per_frame > b.avg_ms_per_frame;
            });
            const size_t pub_n = std::min(count, static_cast<size_t>(kMaxEachFrameHandlers));
            g_pub_eachframe_count = static_cast<uint32_t>(pub_n);
            for (size_t i = 0; i < pub_n; ++i) {
                g_pub_eachframe_top[i] = ranked[i];
            }
            g_eachframe_window_sec = 0.0f;
        }
    }

    g_pub_obj_dist_m.store(g_adaptive.adaptive_obj_dist_m(), std::memory_order_relaxed);
    g_pub_shd_dist_m.store(g_adaptive.adaptive_shadow_dist_m(), std::memory_order_relaxed);
    g_pub_sim_stride.store(g_adaptive.active_sim_stride(), std::memory_order_relaxed);
    g_pub_no_gain_rollback.store(g_adaptive.is_no_gain_rollback(), std::memory_order_relaxed);
}

Rv4HooksTelemetry Rv4EngineHooks::snapshot_telemetry() const noexcept {
    Rv4HooksTelemetry t{};
    t.hooks_active_mask = g_installed_mask.load(std::memory_order_relaxed);
    t.build_id = static_cast<uint32_t>(g_active.build);
    t.work_stealing_hook_active = (g_target_get_worker_count != nullptr);
    t.active_sim_stride = g_pub_sim_stride.load(std::memory_order_relaxed);
    t.bench_phase = static_cast<BenchmarkPhase>(g_pub_bench_phase.load(std::memory_order_relaxed));
    t.bypass_optimizations = g_bench_bypass.load(std::memory_order_relaxed);
    t.no_gain_rollback = g_pub_no_gain_rollback.load(std::memory_order_relaxed);

    t.cells_rendered = g_last_cells_rendered.load(std::memory_order_relaxed);
    t.cells_culled = g_last_cells_culled.load(std::memory_order_relaxed);
    t.entities_updated = g_last_entities_updated.load(std::memory_order_relaxed);
    t.entities_throttled = g_last_entities_throttled.load(std::memory_order_relaxed);

    t.adaptive_obj_dist_m = g_pub_obj_dist_m.load(std::memory_order_relaxed);
    t.adaptive_shadow_dist_m = g_pub_shd_dist_m.load(std::memory_order_relaxed);

    t.sqf_ms_per_frame = g_last_sqf_ms.load(std::memory_order_relaxed);
    t.sqf_sched_ms_per_frame = g_last_sqf_sched_ms.load(std::memory_order_relaxed);
    t.sqf_unsched_ms_per_frame = g_last_sqf_unsched_ms.load(std::memory_order_relaxed);
    t.sqf_peak_block_ms = g_last_sqf_peak_ms.load(std::memory_order_relaxed);
    t.sqf_calls_per_frame = g_last_sqf_calls.load(std::memory_order_relaxed);
    t.sqf_sched_clamps_per_frame = g_last_sqf_sched_clamps.load(std::memory_order_relaxed);

    t.vhc_parallel_sim = g_last_vhc_parallel.load(std::memory_order_relaxed);
    t.vhc_deferred_kept = g_last_vhc_def_kept.load(std::memory_order_relaxed);
    t.vhc_deferred_throttled = g_last_vhc_def_throt.load(std::memory_order_relaxed);
    t.rpt_async_writes = g_last_rpt_async_writes.load(std::memory_order_relaxed);

    {
        std::lock_guard<std::mutex> lk(g_sqf_offender_mutex);
        t.sqf_offender_count = g_pub_sqf_offender_count;
        for (uint32_t i = 0; i < t.sqf_offender_count && i < kMaxSqfOffenders; ++i) {
            t.sqf_offenders[i] = g_pub_sqf_offenders[i];
        }
    }

    t.eachframe_total_ms_per_frame = g_last_eachframe_ms.load(std::memory_order_relaxed);
    t.eachframe_total_handlers = g_last_eachframe_handlers.load(std::memory_order_relaxed);
    t.eachframe_skipped_per_frame = g_last_eachframe_skipped.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(g_eachframe_mutex);
        t.eachframe_top_count = g_pub_eachframe_count;
        for (uint32_t i = 0; i < t.eachframe_top_count && i < kMaxEachFrameHandlers; ++i) {
            t.eachframe_top[i] = g_pub_eachframe_top[i];
        }
    }

    t.frame_budget.scripts_ms = g_last_probe_scripts_ms.load(std::memory_order_relaxed);
    t.frame_budget.sim_ai_ms = g_last_probe_sim_ai_ms.load(std::memory_order_relaxed);
    t.frame_budget.par_sim_ms = g_last_probe_par_sim_ms.load(std::memory_order_relaxed);
    t.frame_budget.job_wait_ms = g_last_probe_job_wait_ms.load(std::memory_order_relaxed);
    t.frame_budget.sensor_main_ms = g_last_probe_sensor_main_ms.load(std::memory_order_relaxed);
    t.frame_budget.scene_draw_ms = g_last_probe_scene_draw_ms.load(std::memory_order_relaxed);
    t.frame_budget.probe_mask = g_probe_mask.load(std::memory_order_relaxed);

    t.usens_wall_ms = g_last_usens_wall_ms.load(std::memory_order_relaxed);
    t.usens_units_run = g_last_usens_run.load(std::memory_order_relaxed);
    t.usens_units_skipped = g_last_usens_skipped.load(std::memory_order_relaxed);
    t.ai_plan_clamps = g_last_ai_plan_clamps.load(std::memory_order_relaxed);

    t.jobmgr_workers_initial = g_jobmgr_workers_initial.load(std::memory_order_relaxed);
    t.jobmgr_workers_active = g_jobmgr_workers_active.load(std::memory_order_relaxed);
    t.jobmgr_workers_added = g_jobmgr_workers_added.load(std::memory_order_relaxed);
    t.jobmgr_contexts_active = g_jobmgr_contexts_active.load(std::memory_order_relaxed);

    t.bench_phase_remaining_s = g_pub_bench_rem_s.load(std::memory_order_relaxed);
    t.bench_off_avg_fps = g_pub_bench_off_fps.load(std::memory_order_relaxed);
    t.bench_off_p95_ms = g_pub_bench_off_p95.load(std::memory_order_relaxed);
    t.bench_on_avg_fps = g_pub_bench_on_fps.load(std::memory_order_relaxed);
    t.bench_on_p95_ms = g_pub_bench_on_p95.load(std::memory_order_relaxed);
    return t;
}

bool Rv4EngineHooks::is_benchmark_bypassing() const noexcept {
    return g_bench_bypass.load(std::memory_order_relaxed);
}

} // namespace a3perf
