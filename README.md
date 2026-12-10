# A3Perf (`@a3perf`) — Arma 3 Multi-Core CPU Unlocker & RV4 Engine Bridge

**Objetivo Indiscutível:** **Remover a limitação de uso de CPU do Arma 3 (`v2.22`, sem BattlEye) e distribuir o processamento da Thread Principal entre todos os núcleos/threads da CPU** (`C++20 / x64 / MSVC / MinHook / DX11 Dear ImGui`), extraindo **todo o poder real do processador** para alcançar **60 FPS estáveis** em batalhas massivas com **50+ mods** — **100% universal** (qualquer modo de jogo, qualquer modpack, zero edição manual de mods).

> **Status Atual:** **`v0.9.0-pre-alpha`** — empacotado em [`builds/v0.9.0/`](file:///d:/PROJETOS/ARMA3PERFORMANCE/builds/v0.9.0/) (**10/10 suítes CTest aprovadas**, **17 assinaturas PE verificadas**, **Bridge Nativa `uSens +0x139CCC0` & `World::UpdateSensors +0x13B2240`** + Sonda `RV4 Frame Budget [0x3F]` + Async `.rpt`).

---

## O que já está funcionando na `v0.8.0`

- **Topologia `Core 0` Exclusivo + 5 Núcleos Físicos (`ThreadRedistributor v7` — `0xFFC`):**
  - Mantém `Core 0` (`T0` + irmão SMT `T1` vazio) exclusivo para a Main Thread e distribui os 9 workers nativos do RV4 + driver NVIDIA 1-para-1 nos 5 núcleos físicos livres (`T2, T4, T6, T8, T10`).
  - Ganho comprovado em Benchmark A/B real: **`+5,8 FPS (+16,6%)` e `-8,32 ms (-21,3%)` no p95**.
- **7 Hooks Nativos no Motor RV4 (`Arma3_x64.exe` v2.22, `RV4 Hooks [0x7F]`):**
  1. `Scene::ObjectListPrepareRender (+0x13B9280)`: Culling visual puro de células 50×50 m e sombras distantes (100% da simulação e terreno intactos).
  2. `World::UpdateEntities (+0x13B3580)`: LOD adaptativo & escudo anti-bombardeio (com fast-path nativo em `No-Gain Rollback`).
  3. `GameState::Execute (+0x3603A0)`: Instrumentação QPC da VM SQF com split **`Scheduled` vs `Unscheduled`** e **Detector ao vivo dos Top 5 SQF Offenders**.
  4. `ScriptVM::Simulate (+0x373E20)`: Limitador adaptativo do budget de scripts `spawn` para cortar stutters/p95.
  5. `cSim::DoWork (+0x1388740)`: Virtual HC embutido nos 5 workers paralelos do `GJobManager`.
  6. `World::TriggerMissionEventHandler (+0x13771C0)` + `EventHandlerItem::Evaluate (+0x04CB760)`: **EachFrame Profiler & Rate-Limiter Seletivo** (`eventId == 20`) com skip limpo sem overhead de VM, whitelist automática (câmera/UI/input/tiro) e controle 1-clique (`Auto | 1/1 | 1/2 | 1/3 | 1/4`) por ID no F9!
- **Offload Assíncrono do `.rpt` (`WriteFile` / `FlushFileBuffers` → CCX1):**
  - Tira 100% dos stalls de escrita/flush de logs `.rpt` da Thread 0.
- **Overlay In-Game (`F9`), Benchmark A/B (`15s OFF → 15s ON`) & Modo Host LAN HC-only:**
  - Sincronizado via memória compartilhada (`Local\A3Perf_SharedState_v6`), com auto-injeção universal e captura automática da lista de mods.

---

## Documentação Oficial
- **Planejamento Mestre Consolidado (`v0.1.0` → `v0.7.1` → `v1.0.0`):** [PLANEJAMENTO_MESTRE.md](PLANEJAMENTO_MESTRE.md)
- **Guia Prático de Uso, F9 e Benchmark A/B (`v0.7.1`):** [COMO_TESTAR.md](COMO_TESTAR.md)
- **Análise de Engenharia Reversa RV4 & Virtual HC:** [ANALISE_RE_RV4_V053.md](ANALISE_RE_RV4_V053.md) | [ULTRAPERFARMA3/PLANO_VIRTUAL_HC_IA.md](ULTRAPERFARMA3/PLANO_VIRTUAL_HC_IA.md)

## Requisitos
- Windows 10/11 x64 + Arma 3 x64 (`v2.22`) **sem BattlEye** (desmarque BattlEye no Launcher oficial da Steam).
