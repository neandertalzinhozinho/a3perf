# ULTRAPERFARMA3 — Plano da Bridge Multithread Pura no Executável (`Arma3_x64.exe` v2.22)

**Criado em:** 08/12/2026 | **Atualizado em:** 09/12/2026 (`v0.7.1`)  
**Objetivo:** Transformar o máximo possível do gargalo da Thread 0 (`Main Thread`) em processamento paralelo real nos núcleos livres do Ryzen 5 4600G (`6C/12T`), **100% dentro do `Arma3_x64.exe`, sem Headless Client e sem lista de mods**, evitando `ACCESS_VIOLATION`.

---

## 1. Linha de Base já Conquistada e Validada (`v0.7.1`)

- **Build estável atual:** `builds/v0.7.1/` (commit `9f538f7`, tag `v0.7.1-pre-alpha`, **10/10 CTests PASS**).
- **Já implementado e validado em campo (`v0.6.0` → `v0.7.1`):**
  - **Topologia `Core 0` exclusivo (`T0+T1`) + `0xFFC` (5 cores físicos `T2..T11`):** ganho comprovado de **`+5,8 FPS (+16,6%)` e `-8,32 ms (-21,3%)` no p95**.
  - **Offload Assíncrono Lock-Free de `.rpt` (`WriteFile`/`FlushFileBuffers` → CCX1):** concluído na `v0.7.0`.
  - **Virtual HC embutido em `cSim::DoWork (+0x1388740)`:** concluído na `v0.7.0`; provou que `cSim` já roda **`99,7%` paralelo** (`Par=800..2609` vs `Def=0..7`).
  - **Detector ao vivo dos Top 5 SQF Offenders (`VMContext::callStack` + `RStringData`):** concluído na `v0.7.1`.
- **Próxima frente de Engenharia Reversa Pesada (`v0.8.0`, via Ghidra 12.2 + REA CLI):**
  - Decompilar o despachante nativo de **`MissionEventHandlers` (`EachFrame`/`Draw3D`)**, **`World::SimulateAI (+0x13C2110)`** e **`GLandscape::Simulate (+0x1957320)`** para atacar os `7–12 ms/frame` de `SQF Unscheduled` e a fatia restante de IA/simulação na Thread 0. Ver **[PLANEJAMENTO_MESTRE.md](../PLANEJAMENTO_MESTRE.md)**.

---

## 2. Mapa de Engenharia Reversa já Comprovado (`Arma3_x64.exe` v2.22, `ImageBase = 0x140000000`)

| Componente | RVA | Status | Função / Observação |
| :--- | :---: | :---: | :--- |
| `GWorld` | `0x0251EE58` | Hookado/Lido | Mundo global, câmera (`+0xDF0`), 14 arrays de entidades (`+0x1C50..+0x2698`), fila `spawn` (`+0x1A78`) |
| `GLandscape` | `0x02549100` | Mapeado | Terreno / geometria (alvo principal para raycasts/visibilidade read-only) |
| `GSoundScene` | `0x024B1490` | Lido | Sistema de áudio 3D |
| `Scene::ObjectListPrepareRender` | `0x013B9280` | Hook `0x01` | Culling visual nativo de células 50×50 m |
| `World::UpdateEntities` | `0x013B3580` | Hook `0x02` | LOD adaptativo & escudo anti-bombardeio (com fast-path em `ROLLBACK`) |
| `GameState::Execute` | `0x003603A0` | Hook `0x04` | ABI exata de 5 args (`bool __fastcall(vm, gs, maxSteps, dbg, limiter)`), split `Sched` vs `Unsched` |
| `ScriptVM::Simulate` | `0x00373E20` | Hook `0x08` | Limitador adaptativo de budget `xmm2` (`ScriptSuspendLimiter::IsTimeLimitExceeded` em `0x00372740`) |
| `RV4 Native ThreadWrapper` | `0x00416C20` | Disassemblado | Loop de worker em `0x00416A00` (5 workers Prio 15 + 4 workers Prio 13) |
| `Scene::Draw` | `0x013B7020` | Mapeado | Chamador de `ObjectListPrepareRender` (`0x013B7DDF`) |
| `World::UpdateSoundAndEntities` | `0x01389300` | Disassemblado | Chamador único de `World::UpdateEntities` (`0x01389356`) |
| `AISubgroup` xref | `0x00E344C6` | Localizado | Ponto de entrada para mapear simulação de IA/subgrupos |

---

## 3. Arquitetura da Bridge Multithread Pura (Contornando `ACCESS_VIOLATION`)

Para não causar *data race* / `ACCESS_VIOLATION` no estado global não-thread-safe do RV4 (`GWorld`, `missionNamespace`, `FastAlloc`), o offload paralelo segue **3 padrões seguros**:

1. **Offload Assíncrono Lock-Free de I/O (`.rpt` / `WriteFile` / `FlushFileBuffers`):**
   - Interceptar escrita síncrona de logs do `.rpt` na Main Thread (`Ref to nonnetwork object` + logs de mods) e mover para fila lock-free consumida por uma thread dedicada no CCX1 (0 ms de bloqueio de disco na Thread 0).
2. **Padrão Snapshot Read-Only + Cache Espacial em Workers (`T2..T11`):**
   - Para funções pesadas identificadas no profiling (ex.: raycasts de visibilidade/Line-of-Sight em `GLandscape`, consultas espaciais repetidas, pré-cálculo de entidades/distâncias, áudio 3D):
     - A Thread 0 publica um snapshot imutável (ou chave de consulta).
     - Os workers em `T2..T11` calculam em paralelo (100% *read-only* na memória do jogo ou sobre o snapshot) e gravam o resultado em uma tabela/cache lock-free.
     - A Thread 0 apenas lê o resultado pronto (ou usa cache com TTL curto de 50–100 ms), eliminando trabalho redundante sem jamais mutar `GWorld`/`GameState` fora da Thread 0.
3. **Expansão / Tuning do Job System Nativo do RV4 (`+0x416C20` / `+0x416A00`):**
   - Aproveitar e balancear os 9 workers nativos já existentes no motor sem contenção de SMT.

---

## 4. Como Retomar Exatamente de Onde Paramos

1. Abrir o Arma 3 normal com `builds/v0.6.1/a3perf_launcher.exe` (sem HC).
2. Entrar na missão pesada (`[AAL]` ou qualquer missão onde o FPS caia).
3. Apertar **F9 → aba Profiler → Iniciar Profiler**, jogar **35 segundos** na ação e clicar em **Parar**.
4. Ler os **Top 10 RVAs** gravados em `builds/v0.6.1/@a3perf/intercept/logs/a3perf_<PID>.log`.
5. Disassemblar cada um dos Top 10 RVAs no `Arma3_x64.exe` e implementar o offload paralelo seguro nas funções que mais consomem tempo da Thread 0.
