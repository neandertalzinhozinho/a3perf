#pragma once

#include "a3perf/config.hpp"
#include "a3perf/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace a3perf {

// Verified RVAs for Arma3_x64.exe v2.22 (PE ImageBase 0x140000000)
namespace rv4_v222 {
constexpr uint32_t kRvaPrepareRenderCell = 0x013B9280u;
constexpr uint32_t kRvaUpdateEntities    = 0x013B3580u;
constexpr uint32_t kRvaSqfVmExecute      = 0x003603A0u;
constexpr uint32_t kRvaScriptVmSimulate  = 0x00373E20u;
constexpr uint32_t kRvaCSimDoWork        = 0x01388740u;
constexpr uint32_t kRvaTriggerMissionEH  = 0x013771C0u;
constexpr uint32_t kRvaEhItemEvaluate    = 0x004CB760u;
constexpr uint32_t kRvaGameValueNilVtbl  = 0x01D86868u;
// v0.9.0-probe: 6 core RV4 frame phases for exact ms/frame profiling
constexpr uint32_t kRvaSimulateScripts   = 0x013D4EF0u;
constexpr uint32_t kRvaSimulateAI        = 0x013C2110u;
constexpr uint32_t kRvaSimEntParallel    = 0x013D1BD0u;
constexpr uint32_t kRvaJobManagerWait    = 0x003FF440u;
constexpr uint32_t kRvaMainSimSensorList = 0x013C56E0u;
constexpr uint32_t kRvaSceneDraw         = 0x013B7020u;
// v0.9.0: Native RV4 uSens & AI Subgroup Plan Budget Bridge
constexpr uint32_t kRvaUsensUnitCallback = 0x0139CCC0u;
constexpr uint32_t kRvaWorldUpdateSens   = 0x013B2240u;
constexpr uint32_t kRvaQpcElapsedSec     = 0x003D8CB0u;
constexpr uint32_t kRvaAiBrainUpdSens    = 0x0159E470u;
// v0.9.2: Native RV4 GJobManager CPU Unlocker (5 -> 11 enfWorkShort workers)
constexpr uint32_t kRvaGJobManagerPtr    = 0x0247B400u;
constexpr uint32_t kRvaWorkerCtxInit     = 0x003FC900u;
constexpr uint32_t kRvaWorkerThreadSpawn = 0x003FEB20u;
constexpr uint32_t kRvaEnfWorkShortLoop  = 0x003FE7B0u;
constexpr uint32_t kRvaGetWorkerCount    = 0x00400150u;
// v0.9.4: Post-simulation entity callback loop (+0x13D5930)
constexpr uint32_t kRvaPostSimEntities   = 0x013D5930u;
constexpr uint32_t kRvaCheckPauseA       = 0x01A914C0u;
constexpr uint32_t kRvaCheckPauseB       = 0x01A913F0u;
constexpr uint32_t kRvaSubsys1970        = 0x00B4ED40u;
constexpr uint32_t kRvaSubsys1978        = 0x00B538F0u;

constexpr uint32_t kRvaGWorld            = 0x0251EE58u;
constexpr uint32_t kRvaGSoundScene       = 0x024B1490u;
constexpr uint32_t kRvaSoundGate         = 0x025289D0u;
constexpr uint32_t kRvaPauseFlag         = 0x0255E9FDu;

// 14 entity update arrays on GWorld: {data_ptr_offset, count_i32_offset, pause_gated, primary_unthrottled}
struct EntityArrayDesc {
    uint32_t ptr_offset;
    uint32_t count_offset;
    bool pause_gated;
    bool always_full_rate;
};

inline constexpr std::array<EntityArrayDesc, 14> kWorldEntityArrays = {{
    {0x1D20u, 0x1D28u, false, true},  // primary vehicles
    {0x1DE8u, 0x1DF0u, false, true},  // fast projectiles / missiles
    {0x1EB0u, 0x1EB8u, false, false},
    {0x1F78u, 0x1F80u, false, false},
    {0x2048u, 0x2050u, true,  false},
    {0x2110u, 0x2118u, true,  false},
    {0x21D8u, 0x21E0u, true,  false},
    {0x22A0u, 0x22A8u, true,  false},
    {0x2370u, 0x2378u, false, false},
    {0x2438u, 0x2440u, false, false},
    {0x2500u, 0x2508u, false, false},
    {0x25C8u, 0x25D0u, false, false}, // heavy cloudlets / ambient / bombardment effects
    {0x2690u, 0x2698u, false, false},
    {0x1C50u, 0x1C58u, false, false},
}};
} // namespace rv4_v222

// Arma 3 v2.22.154245 (hotfix 11/12/2026): remapeado por scan AOB em 11/12/2026
// (PLANEJAMENTO_MESTRE.md §3). Só entram aqui funções com padrão encontrado;
// confiança baixa (padrão genérico) fica de fora até validação por xref no Ghidra.
namespace rv4_v245 {
constexpr uint32_t kRvaPrepareRenderCell = 0x013CE410u; // média (6 hits, delta uniforme +0x15190)
constexpr uint32_t kRvaUpdateEntities    = 0x013C8710u; // alta (hit único)
constexpr uint32_t kRvaSqfVmExecute      = 0x00369830u; // média (prólogo novo, kSigSqfVmExecute245)
constexpr uint32_t kRvaScriptVmSimulate  = 0x0037E620u; // alta (hit único)
constexpr uint32_t kRvaTriggerMissionEH  = 0x0138C340u; // alta (hit único, prólogo confere)
constexpr uint32_t kRvaSimulateScripts   = 0x013EA130u; // alta (hit único)
constexpr uint32_t kRvaSimulateAI        = 0x013D72A0u; // média (8 hits, delta uniforme)
constexpr uint32_t kRvaMainSimSensorList = 0x013DA870u; // alta (hit único)
constexpr uint32_t kRvaWorldUpdateSens   = 0x013C73D0u; // alta (hit único)
constexpr uint32_t kRvaUsensUnitCallback = 0x013B1E40u; // média (4 hits; rel32 do call mudou -> match mascarado)
constexpr uint32_t kRvaAiBrainUpdSens    = 0x015B24E0u; // alta (hit único)
constexpr uint32_t kRvaEnfWorkShortLoop  = 0x00409600u; // alta (hit único)
constexpr uint32_t kRvaGetWorkerCount    = 0x0040B0C0u; // média (mov rcx,[rip] -> GJobManagerPtr)
constexpr uint32_t kRvaSubsys1970        = 0x00B58F80u; // alta (hit único)
constexpr uint32_t kRvaSubsys1978        = 0x00B5E030u; // alta (hit único)
constexpr uint32_t kRvaGJobManagerPtr    = 0x024AAB30u; // média (resolvido via RIP do GetWorkerCount)
constexpr uint32_t kRvaGWorld            = 0x0254E628u; // alta (resolvido via RIP em UpdateEntities+0xB0)
// --- RE-0c (11/12/2026): resolvidos por xref/decompilacao Ghidra a partir das ancoras acima ---
constexpr uint32_t kRvaCSimDoWork        = 0x0139D8C0u; // alta (xref: corpo do job cSim; prólogo exato; sem callers E8 = job proc)
constexpr uint32_t kRvaEhItemEvaluate    = 0x004D5560u; // alta-média (TriggerMissionEH -> 0x17D8D0 -> esta; item+8/+0x18, flag+0x10)
constexpr uint32_t kRvaPostSimEntities   = 0x013EAB70u; // alta (assinatura 16B hit unico na 154245, verificada 12/12/2026)
constexpr uint32_t kRvaSimEntParallel    = 0x013E6E10u; // alta-média (prólogo exato único na região; contém call GetWorkerCount)
constexpr uint32_t kRvaSceneDraw         = 0x013CC1B0u; // alta (prólogo exato 16B; chama PrepareRenderCell)
constexpr uint32_t kRvaJobManagerWait    = 0x0040A320u; // média-alta (loop wait/help do manager; 46 callers; assinatura (mgr, job))
constexpr uint32_t kRvaWorkerCtxInit     = 0x004076D0u; // alta (prólogo exato; chamado pelos 3 slots no init de workers)
constexpr uint32_t kRvaWorkerThreadSpawn = 0x00409970u; // alta-média (spawner genérico: loops short/long; callers no init 0x409C8D/0x409E58)
constexpr uint32_t kRvaQpcElapsedSec     = 0x003E36E0u; // alta (semântica exata: (now-start)*escala em float; uso em WorldUpdateSens)
constexpr uint32_t kRvaCheckPauseA       = 0x01AB1FB0u; // alta-média (par bool idêntico no gate do UpdateEntities; delta pareado +0x1DAF0)
constexpr uint32_t kRvaCheckPauseB       = 0x01AB1EE0u; // alta-média (idem)
constexpr uint32_t kRvaGSoundScene       = 0x024E0BF0u; // alta (ptr c/ vtable+0x48 = VfnSoundListener48 no UpdateEntities)
constexpr uint32_t kRvaSoundGate         = 0x025581A0u; // alta (segundo global != 0 no mesmo gate)
constexpr uint32_t kRvaPauseFlag         = 0x0258E1CDu; // alta (byte global no gate: FUN_A==0 && FUN_B==0 && flag==0)
// --- EXP-1 (RE-1): API de submit do GJobManager usada pelo SimEntParallel ---
constexpr uint32_t kRvaJobDescInit       = 0x00407600u; // desc init (proc por tipo; tipo3 -> FUN_1404045F0)
constexpr uint32_t kRvaJobEnqueue        = 0x00405DB0u; // enqueue do item-desc na lista do desc (heap do motor)
constexpr uint32_t kRvaJobWake           = 0x004089F0u; // distribui desc p/ workers + wake (generation protocol)
constexpr uint32_t kRvaSliceItemInit     = 0x01396E30u; // init item-slice 0x158 (range{ptr,count} + ctx)
constexpr uint32_t kRvaSliceThunk        = 0x0015BD80u; // thunk vtable+8 -> tail-call vtable+0x10(item, wid)
constexpr uint32_t kRvaSensorInsertA     = 0x007CDFA0u; // insert alvo sensor (serializar no EXP-1)
constexpr uint32_t kRvaSensorInsertB     = 0x007C74B0u; // insert/rebuild lista sensor (serializar no EXP-1)
// --- v0.9.7: jobVisPar (SensorList::Update ParallelFor chunking; elimina 181k micro-jobs/frame) ---
constexpr uint32_t kRvaJobVisParSubmit   = 0x0015C5D0u; // sub_14015C5D0(subdiv_buf, name, sync, begin, end, ctx_pair)
constexpr uint32_t kRvaJobVisParItem     = 0x0015EC40u; // sub_14015EC40(ctx_pair, worker_id, item_idx)
// --- v0.9.8: quebra da espiral de sub-passos dt > 0.025f em World::SimulateEntities (0x13E5AF0) ---
constexpr uint32_t kRvaSimSubstepPosInsn = 0x013E5E28u; // movss xmm6, [rip+0x009D02E0] (+0.025f)
constexpr uint32_t kRvaSimSubstepNegInsn = 0x013E5E45u; // movss xmm10, [rip+0x00AA055E] (-0.025f)
// --- v0.9.9: primitiva nativa ParallelFor 12-thread do motor (mtVehS -> enfWorkShort workers) ---
constexpr uint32_t kRvaNativeParallelFor = 0x0138C700u; // uint64_t(Rv4PtrSpan*, Rv4Functor*)
// --- v0.9.10: SimEnt12T (sub_14138A8A0 -> sub_1410F8390 paralelizado em 12T via 0x138C700) ---
constexpr uint32_t kRvaSimEntTierLoop    = 0x0138A8A0u; // uint8_t(void* list, void* ctx{float dt; uint32_t tier})
constexpr uint32_t kRvaSimEntTierItem    = 0x010F8390u; // void(void* ent, float dt, uint32_t tier)
// --- v0.9.14 fix: SensorList::UpdateVisibility (0x160050, [World+0x1838]) rwlock para eliminar data race em 12T ---
constexpr uint32_t kRvaSensorVisQuery    = 0x00160050u; // float(SensorList*, Entity* from, Entity* to, float)
// --- v0.9.14 fix2: AICenter/AIGroup TargetSide hash/AutoArray update (0x158FD30) striped recursive_mutex ---
constexpr uint32_t kRvaAiTargetSideUpdate = 0x0158FD30u; // void(void* owner, void* target_info)
// --- v0.9.16: Entity::SimulateStep LOD nativo + EachFrame nil_vtbl comprovados no Hex-Rays 154245 ---
constexpr uint32_t kRvaEntitySimStep      = 0x010F89D0u; // void(void* ent, float dt, uint32_t tier)
constexpr uint32_t kRvaGameValueNilVtbl   = 0x01DA7868u; // off_141DA7868 (em 0x138C340 TriggerMissionEH)
// --- v0.9.18: Ponte HC Universal (NetworkServer::Init + CreateServer loopback 127.0.0.1 comprovados na 154245) ---
constexpr uint32_t kRvaGNetworkManager    = 0x02506E38u; // qword_142506E38 (+0x50=NetworkServer*, +0x58=NetworkClient*)
constexpr uint32_t kRvaNetServerInit      = 0x00F164D0u; // char(NetworkServer*, RString** cfg)
constexpr uint32_t kRvaNetAddrSetIpv4     = 0x003AFCF0u; // void(void* addr16, uint32_t ipv4_host)
constexpr uint32_t kRvaNetServerAddHcIp   = 0x00ED46F0u; // void(void* hc_array, const void* addr16)
constexpr uint32_t kRvaNetMgrCreateServer = 0x00E03580u; // char(GNetworkManager*, name**, pass**, maxPlayers, loopback, port, isDedi, cfg**, flags)
// --- v0.9.27 Fase 1: Visual PID Governor (ObjectViewDistance & ShadowDistance) ---
constexpr uint32_t kRvaPropagateObjVd     = 0x013A4370u; // void(void* gworld) -> recomputa 0x258E4FC de GWorld+0x372C
constexpr uint32_t kRvaPropagateShdVd     = 0x008CADC0u; // void(void* vis_struct_258E4F8, float shd_vd)
constexpr uint32_t kRvaVisStructGlobal    = 0x0258E4F8u; // struct global de visibilidade (+0x04 ObjVD, +0x10 ShdVD)
// --- v0.9.27 Fase 2: Dual-Route Dedicated CCX1 (SelectMission / Done / ConnectCmdLine / GetMissionHeader) ---
constexpr uint32_t kRvaNetSelectMission   = 0x00E0B960u; // NetworkManager::SelectMission
constexpr uint32_t kRvaNetDone            = 0x00E06910u; // NetworkManager::Done
constexpr uint32_t kRvaConnectCmdLine     = 0x01679BA0u; // ConnectCmdLine(RString* ip, uint32_t port, RString* pass)
constexpr uint32_t kRvaNetGetMissionHdr   = 0x00E09150u; // NetworkManager::GetMissionHeader
constexpr uint32_t kRvaGCampaignDir       = 0x02562E40u; // GCampaignDir (RString)
} // namespace rv4_v245

// Arma 3 v2.22.154258 (profiling update 17/12/2026): remapeado por scan AOB + RIP-relative em 17/12/2026.
namespace rv4_v258 {
constexpr uint32_t kRvaPrepareRenderCell  = 0x013F2B50u;
constexpr uint32_t kRvaUpdateEntities     = 0x013ECE50u;
constexpr uint32_t kRvaSqfVmExecute       = 0x0036B350u;
constexpr uint32_t kRvaScriptVmSimulate   = 0x0037ED20u;
constexpr uint32_t kRvaTriggerMissionEH   = 0x013B09E0u;
constexpr uint32_t kRvaSimulateScripts    = 0x0140E850u;
constexpr uint32_t kRvaSimulateAI         = 0x013FB990u;
constexpr uint32_t kRvaMainSimSensorList  = 0x013FEF60u;
constexpr uint32_t kRvaWorldUpdateSens    = 0x013EBB10u;
constexpr uint32_t kRvaUsensUnitCallback  = 0x013D64A0u;
constexpr uint32_t kRvaAiBrainUpdSens     = 0x015D8FB0u;
constexpr uint32_t kRvaEnfWorkShortLoop   = 0x0040B810u;
constexpr uint32_t kRvaGetWorkerCount     = 0x0040D2D0u;
constexpr uint32_t kRvaSubsys1970         = 0x00B5EC90u;
constexpr uint32_t kRvaSubsys1978         = 0x00B63D40u;
constexpr uint32_t kRvaGJobManagerPtr     = 0x024E5B80u;
constexpr uint32_t kRvaGWorld             = 0x025887E0u;
constexpr uint32_t kRvaCSimDoWork         = 0x013C1EA0u;
constexpr uint32_t kRvaEhItemEvaluate     = 0x004D8420u;
constexpr uint32_t kRvaPostSimEntities    = 0x0140F290u;
constexpr uint32_t kRvaSimEntParallel     = 0x0140B530u;
constexpr uint32_t kRvaSceneDraw          = 0x013F08F0u;
constexpr uint32_t kRvaJobManagerWait     = 0x0040C530u;
constexpr uint32_t kRvaWorkerCtxInit      = 0x004098E0u;
constexpr uint32_t kRvaWorkerThreadSpawn  = 0x0040BB80u;
constexpr uint32_t kRvaQpcElapsedSec      = 0x003E55E0u;
constexpr uint32_t kRvaCheckPauseA        = 0x01AE6410u;
constexpr uint32_t kRvaCheckPauseB        = 0x01AE6340u;
constexpr uint32_t kRvaGSoundScene        = 0x0251AEB0u;
constexpr uint32_t kRvaSoundGate          = 0x025922F0u;
constexpr uint32_t kRvaPauseFlag          = 0x025C7E0Du;
constexpr uint32_t kRvaJobVisParSubmit    = 0x0015C730u;
constexpr uint32_t kRvaJobVisParItem      = 0x0015EDA0u;
constexpr uint32_t kRvaSimSubstepPosInsn  = 0x0140A548u;
constexpr uint32_t kRvaSimSubstepNegInsn  = 0x0140A565u;
constexpr uint32_t kRvaNativeParallelFor  = 0x013B0DA0u;
constexpr uint32_t kRvaSimEntTierLoop     = 0x013AEF40u;
constexpr uint32_t kRvaSimEntTierItem     = 0x0111B1A0u;
constexpr uint32_t kRvaSensorVisQuery     = 0x001601B0u;
constexpr uint32_t kRvaAiTargetSideUpdate = 0x015B67A0u;
constexpr uint32_t kRvaEntitySimStep      = 0x0111B7E0u;
constexpr uint32_t kRvaGameValueNilVtbl   = 0x01DDB628u;
constexpr uint32_t kRvaGNetworkManager    = 0x02547670u;
constexpr uint32_t kRvaNetServerInit      = 0x00F39540u;
constexpr uint32_t kRvaNetAddrSetIpv4     = 0x003B1570u; // 16-byte overload (sem port r8w; 0x3B1540 escreve 18B!)
constexpr uint32_t kRvaNetServerAddHcIp   = 0x00EF7790u;
constexpr uint32_t kRvaNetMgrCreateServer = 0x00E26BF0u;
constexpr uint32_t kRvaPropagateObjVd     = 0x013C8940u;
constexpr uint32_t kRvaPropagateShdVd     = 0x008CF840u;
constexpr uint32_t kRvaVisStructGlobal    = 0x025C8128u;
constexpr uint32_t kRvaNetSelectMission   = 0x00E2EFB0u;
constexpr uint32_t kRvaNetDone            = 0x00E29FE0u;
constexpr uint32_t kRvaConnectCmdLine     = 0x016A24F0u;
constexpr uint32_t kRvaNetGetMissionHdr   = 0x00E2C820u;
constexpr uint32_t kRvaGCampaignDir       = 0x00000000u; // opcional (classificador usa world_mode/max_players/template)
} // namespace rv4_v258

enum class Rv4BuildId : uint32_t {
    Unknown     = 0,
    V222_154220 = 154220,
    V222_154245 = 154245,
    V222_154258 = 154258,
};

struct Rv4SignatureReport {
    bool prepare_render_ok = false;
    bool update_entities_ok = false;
    bool sqf_vm_ok = false;
    bool script_vm_sim_ok = false;
    bool csim_dowork_ok = false;
    bool trigger_mission_eh_ok = false;
    bool eh_item_eval_ok = false;
    bool probe_sim_scripts_ok = false;
    bool probe_sim_ai_ok = false;
    bool probe_par_sim_ok = false;
    bool probe_job_wait_ok = false;
    bool probe_sensor_main_ok = false;
    bool probe_scene_draw_ok = false;
    bool usens_cb_ok = false;
    bool usens_world_ok = false;
    bool usens_bridge_ok = false;
    bool usens_transplant_ok = false; // EXP-1: API completa de submit (154245)
    bool jobmgr_unlock_ok = false;
    bool get_worker_count_ok = false; // v0.9.26: read-only signature check (hook disabled to prevent shadow/terrain flicker)
    bool post_sim_entities_ok = false;
    bool job_vis_par_ok = false; // v0.9.7: jobVisPar submit + item (154245)
    bool sim_substep_ok = false; // v0.9.8: movss +/-0.025f em 13E5AF0 (154245)
    bool native_parallel_for_ok = false; // v0.9.9: sub_14138C700 ParallelFor 12T (154245)
    bool sim_ent_12t_ok = false; // v0.9.10: 0x138A8A0 + 0x10F8390 (154245)
    bool sensor_vis_query_ok = false; // v0.9.14 fix: 0x160050 SensorList::UpdateVisibility (154245)
    bool ai_target_side_update_ok = false; // v0.9.14 fix2: 0x158FD30 AICenter/AIGroup TargetSide update (154245)
    bool entity_sim_step_ok = false; // v0.9.16: 0x10F89D0 Entity::SimulateStep LOD nativo (154245)
    bool net_hc_bridge_ok = false; // v0.9.18: NetworkServer::Init + CreateServer + AddHcIp (154245)
    bool propagate_obj_vd_ok = false;   // v0.9.27 Fase 1: 0x13A4370 (154245)
    bool propagate_shd_vd_ok = false;   // v0.9.27 Fase 1: 0x08CADC0 (154245)
    bool net_select_mission_ok = false; // v0.9.27 Fase 2: 0x0E0B960 (154245)
    bool net_done_ok = false;           // v0.9.27 Fase 2: 0x0E06910 (154245)
    bool connect_cmdline_ok = false;    // v0.9.27 Fase 2: 0x1679BA0 (154245)
    bool net_get_mission_hdr_ok = false;// v0.9.27 Fase 2: 0x0E09150 (154245)
    uint32_t resolved_gworld_rva = 0;
};

// Verifies exact prolog bytes and RIP-relative GWorld offset before allowing any hook installation.
Rv4SignatureReport verify_rv4_v222_image(const uint8_t* image_base, size_t image_size) noexcept;

// Identifica a build pelo par (prólogo de UpdateEntities, GWorld via RIP). Unknown se nenhuma tabela casar.
Rv4BuildId detect_rv4_build(const uint8_t* image_base, size_t image_size) noexcept;

// Verificação parcial 154245: só funções de confiança alta/média de rv4_v245.
// Campos não resolvidos (csim/eh/parsim/jobwait/scenedraw/qpc/ctxinit/spawn) permanecem false de propósito.
Rv4SignatureReport verify_rv4_v245_image(const uint8_t* image_base, size_t image_size) noexcept;
Rv4SignatureReport verify_rv4_v258_image(const uint8_t* image_base, size_t image_size) noexcept;

// v0.9.16 / v0.9.27: Calcula o intervalo minimo (segundos) entre steps de Entity::SimulateStep (0x10F89D0)
// por distancia da camera e visibilidade de frustum, preservando raio proximo (<= near_m in-frustum ou
// <= 40m fora do frustum) em 60 Hz (0.0f) e usando o acumulador nativo da engine (ent+452).
float compute_entity_sim_min_step_sec(float dist_sq,
                                      float near_m,
                                      float avg_frame_ms,
                                      float target_ms,
                                      bool in_frustum = true) noexcept;

// v0.9.27 Fase 1: Visual PID Governor (ObjectViewDistance / ShadowDistance alvo 16.0ms; NUNCA altera TerrainVD).
struct VisualPidOutput {
    float obj_vd_m = 0.0f;
    float shd_vd_m = 0.0f;
    bool changed = false;
};

VisualPidOutput compute_visual_pid(float avg_ms,
                                   float target_ms,
                                   float cur_obj_vd,
                                   float cur_shd_vd,
                                   float min_obj_vd = 1100.0f,
                                   float max_obj_vd = 2200.0f,
                                   float min_shd_vd = 75.0f,
                                   float max_shd_vd = 150.0f) noexcept;

// v0.9.28 Fase 3: Teste puro de esfera contra os 6 planos do frustum da camera
// seguindo 100% a convencao provada em Arma3_x64.exe 154245 (0x0FAE450.c -> 0x0FAF560.c):
//   Camera+0x1E8 (planes[ 0.. 3], a1[122..125]): Right  (bit 0x08)
//   Camera+0x1F8 (planes[ 4.. 7], a1[126..129]): Left   (bit 0x04)
//   Camera+0x208 (planes[ 8..11], a1[130..133]): Bottom (bit 0x20)
//   Camera+0x218 (planes[12..15], a1[134..137]): Top    (bit 0x10)
//   Camera+0x228 (planes[16..19], a1[138..141]): Near   (bit 0x01)
//   Camera+0x238 (planes[20..23], a1[142..145]): Far    (bit 0x02)
// Normais apontam PARA DENTRO; esfera fora do plano iff (dot(pos, n) + d) <= -radius.
uint32_t compute_frustum_clip_mask(const float planes[24],
                                   float x,
                                   float y,
                                   float z,
                                   float radius) noexcept;

bool is_sphere_outside_frustum(const float planes[24],
                               float x,
                               float y,
                               float z,
                               float radius) noexcept;

// Valida em runtime que os 6 planos copiados de Camera+0x1E8..0x244 sao normais validas
// alinhadas com cam_pos (+0x2C) e cam_dir (+0x20) (ponto +25m a frente dentro, -25m atras fora).
bool validate_frustum_planes(const float planes[24],
                             const Vec3& cam_pos,
                             const Vec3& cam_dir) noexcept;

// v0.9.28 Fase 2: Classificador puro SP/MP para decidir rota DedicatedCCX1 vs fallback Host+HC.
// Aceita world_mode == 0 (MP) ou 1 (Intro/Menu ativo no fundo do Lobby MP) e max_players == 0 (header
// ainda nao parseado) ou > 1. Rejeita apenas world_mode == 2 (SP estrito), max_players == 1 (ou < 0),
// campaign_dir nao-vazio, mission_template vazio ou contendo __cur_sp / tempMissionSP.
bool classify_mission_for_dedicated(int32_t world_mode,
                                    const char* campaign_dir,
                                    const char* mission_template,
                                    int32_t max_players) noexcept;

// v0.9.26 hotfix: P0 GetWorkerCount cap disabled — always preserves native orig_workers
// so shadow/terrain parallel chunks never mismatch GJobManager's real worker pool.
uint32_t compute_effective_jobmgr_workers(uint32_t orig_workers, bool ccx0_isolated) noexcept;

// v0.9.25 P1: Adaptive SQF Scheduled budget ceiling (>20.0ms -> 1.2ms, >16.5ms -> 1.5ms).
float clamp_sqf_sched_budget_ms(float cfg_budget_ms, float avg_frame_ms) noexcept;

// v0.9.25 P2: Selective EachFrame decimation (1/4) for orphan babe_ai_em_fnc_noclipmain when AI runs on HC.
// Never decimates emr_main_fnc_updateWalkableSurface or cba_common_fnc_onFrame.
uint8_t compute_eachframe_hc_decimation(const char* source_snippet,
                                        uint32_t hc_groups_transferred) noexcept;

// v0.9.25 P3: Wrapper RVA ranges for GJobManager::Wait (154245) and +1 frame unwind selector.
bool is_jobwait_wrapper_rva_245(uintptr_t rva) noexcept;
uint32_t select_jobwait_unwound_rva_245(uint32_t direct_rva,
                                        void* const* frames,
                                        size_t frame_count,
                                        uintptr_t exe_base,
                                        size_t exe_size) noexcept;

// Smooth, slew-rate-limited adaptive visual culling & entity update LOD controller targeting 60 FPS.
class AdaptiveRv4Controller {
public:
    static constexpr size_t kHysteresisSlots = 4096;
    static constexpr float kHysteresisBandM = 18.0f;

    AdaptiveRv4Controller() noexcept;

    void reset(const SharedConfigPod& cfg) noexcept;

    // Called once per rendered frame (or telemetry tick) with elapsed dt_sec and smoothed avg_frame_ms.
    void update_frame_budget(float dt_sec, float avg_frame_ms, const SharedConfigPod& cfg) noexcept;

    // Evaluates whether a 50m x 50m ObjectList GridCell should be submitted to the renderer.
    // Returning false skips draw-call submission while leaving simulation/AI 100% untouched.
    bool should_render_cell(uintptr_t cell_ptr,
                            uint8_t pass_type,
                            float edge_dist_m,
                            const SharedConfigPod& cfg) noexcept;

    // Computes time-slicing stride (1, 2, or 4) for an entity array in World::UpdateEntities,
    // including instant frame-0 bombardment burst protection when effect counts spike.
    uint8_t compute_array_stride(size_t array_idx,
                                 int32_t array_count,
                                 const SharedConfigPod& cfg) const noexcept;

    float adaptive_obj_dist_m() const noexcept { return adaptive_obj_dist_m_; }
    float adaptive_shadow_dist_m() const noexcept { return adaptive_shadow_dist_m_; }
    uint8_t active_sim_stride() const noexcept { return active_sim_stride_; }
    bool is_no_gain_rollback() const noexcept { return no_gain_rollback_; }

private:
    struct CellCacheSlot {
        uintptr_t tag = 0;
        bool culled = false;
    };

    float adaptive_obj_dist_m_ = 1400.0f;
    float adaptive_shadow_dist_m_ = 180.0f;
    uint8_t active_sim_stride_ = 1;

    // v0.5.1: No-Gain Rollback (restores visual quality when bottleneck is SQF/AI, not render)
    bool cut_eval_active_ = false;
    bool no_gain_rollback_ = false;
    float cut_eval_timer_sec_ = 0.0f;
    float cut_baseline_ms_ = 0.0f;
    float rollback_cooldown_sec_ = 0.0f;

    std::array<CellCacheSlot, kHysteresisSlots> cell_cache_{};
};

// Automatic 30-second A/B Benchmark state machine:
//   Phase 1 (15s): Baseline OFF (all A3Perf hooks & redistributor bypassed; 1s settle + 14s measure)
//   Phase 2 (15s): Active ON   (all A3Perf optimizations active; 1s settle + 14s measure)
class AbBenchmarkController {
public:
    static constexpr float kPhaseDurationSec = 15.0f;
    static constexpr float kWarmupDiscardSec = 1.0f;

    void check_trigger(uint32_t request_id) noexcept;
    void start_now() noexcept;
    void on_frame_ms(float frame_ms) noexcept;

    bool is_running() const noexcept {
        return phase_ == BenchmarkPhase::BaselineOff || phase_ == BenchmarkPhase::ActiveOn;
    }
    bool should_bypass_optimizations() const noexcept {
        return phase_ == BenchmarkPhase::BaselineOff;
    }

    BenchmarkPhase phase() const noexcept { return phase_; }
    float phase_remaining_sec() const noexcept;

    float off_avg_fps() const noexcept { return off_avg_fps_; }
    float off_p95_ms() const noexcept { return off_p95_ms_; }
    float on_avg_fps() const noexcept { return on_avg_fps_; }
    float on_p95_ms() const noexcept { return on_p95_ms_; }

    // Returns true once right after transitioning to Completed so caller can log the report.
    bool consume_completed_event() noexcept;

private:
    static void compute_stats(std::vector<float>& samples_ms, float& out_fps, float& out_p95_ms) noexcept;

    uint32_t last_request_id_ = 0;
    BenchmarkPhase phase_ = BenchmarkPhase::Idle;
    float phase_elapsed_sec_ = 0.0f;
    bool completed_event_pending_ = false;

    std::vector<float> current_samples_ms_;
    float off_avg_fps_ = 0.0f;
    float off_p95_ms_ = 0.0f;
    float on_avg_fps_ = 0.0f;
    float on_p95_ms_ = 0.0f;
};

} // namespace a3perf
