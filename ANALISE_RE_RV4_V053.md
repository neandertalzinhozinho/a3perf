# Análise de Engenharia Reversa do Motor RV4 (`Arma3_x64.exe` v2.22) e Plano Técnico (`v0.5.3` vs `v0.6.0`)

> **Status:** **Implementado e Validado (`v0.6.0` → `v0.7.1`).** Todas as descobertas deste documento já estão em produção na **`v0.7.1`** (`Core 0 + 0xFFC`, 5 hooks nativos `0x1F`, Async `.rpt`, Top 5 SQF Offenders). Ver **[PLANEJAMENTO_MESTRE.md](PLANEJAMENTO_MESTRE.md)** para a próxima fase (`v0.8.0`).

**Data:** 08/12/2026  
**Alvo analisado:** `D:\Steam\steamapps\common\Arma 3\arma3_x64.exe` (v2.22.154220, `ImageBase = 0x140000000`)  
**Hardware de referência:** AMD Ryzen 5 4600G (6C/12T, 2 CCXs: `CCX0 = T0..T5`, `CCX1 = T6..T11`) + RTX 5060 Ti + 24 GB RAM  
**Base empírica:** Auditoria ao vivo da `v0.5.2` (`PID 25428`, 9 min de missão `[AAL]` + 50 mods, 109 IAs locais, 264 scripts `spawn`).

---

## 1. O que a Engenharia Reversa descobriu no `Arma3_x64.exe`

### 1.1 Mapa de endereços e estruturas confirmadas no binário (v2.22)

| Componente RV4 | Endereço VA / RVA | Evidência no Disassembly | Papel no Frame |
| :--- | :--- | :--- | :--- |
| `GWorld` | `RVA 0x0251EE58` | Referenciado em `0x14138919D`, `0x1413893F2` | Estado global do mundo, câmera (`+0xDF0`), 14 arrays de entidades (`+0x1C50..+0x2698`) e fila de scripts (`+0x1A78`) |
| `Scene::ObjectListPrepareRender` | `RVA 0x013B9280` | Chamado por `0x1413B7DDF` dentro de `Scene::Draw` (`0x1413B7020`) | Culling/submissão de células 50×50 m de objetos |
| `World::UpdateEntities` | `RVA 0x013B3580` | Único caller em `0x141389356` (`World::Simulate`) | Atualização de som/efeitos/entidades por frame |
| `GameState::Execute` | `RVA 0x003603A0` | 5 callers: `0x140325D29`, `0x140326424`, `0x14035FBD1`, `0x14036017A`, `0x140373F1A` | Executor central de bytecode SQF (`bool __fastcall(vm, gs, maxSteps, dbg, limiter)`) |
| `ScriptVM::Simulate` | `RVA 0x00373E20` | 3 callers: `0x14138E1DF` (`budget=0.01f`), `0x1413D579F` (loop `GWorld+0x1A78`), `0x14155106E` | Runner do **Scheduler SQF** (`spawn`/`execVM`), constrói `ScriptSuspendLimiter` com `canSuspend = 1` e `budget = xmm2` |
| `ScriptSuspendLimiter::IsTimeLimitExceeded` | `RVA 0x00372740` | `vtable 0x141DBC100 [+0x08]`: compara `ElapsedSeconds([rcx+0x18]) >= float [rcx+0x10]` | Decide a cada instrução SQF se o script `spawn` estourou o orçamento de tempo e deve suspender (`yield`) |
| `UnscheduledLimiter::IsTimeLimitExceeded` | `RVA 0x001502D0` | `vtable 0x141DAF1B0 [+0x08]`: `xor al, al; ret` | Chamadas *unscheduled* (`call`, `EachFrame`, Event Handlers) **nunca** suspendem |
| `RV4 Native ThreadWrapper` | `RVA 0x00416C20` | Endereço inicial (`NtQueryInformationThread`) de 14 das 18 threads mais ativas do processo | Pool nativo de workers do motor RV4 |

---

### 1.2 Descoberta crítica #1: Por que o RV4 já é parcialmente multithread — e onde a `v0.5.2` estrangulou os workers

A auditoria direta via `NtQueryInformationThread(ThreadQuerySetWin32StartAddress)` no `PID 25428` revelou o perfil real de CPU das threads internas do `Arma3_x64.exe`:

| Grupo de Threads | Qtd | CPU Acumulada | Prioridade | Start Address | Papel |
| :--- | :---: | :---: | :---: | :--- | :--- |
| **Main Thread** (`TID 21880`) | 1 | **654,0 s** | 14 | `Arma3_x64.exe+0x2969310` | Loop principal: SQF VM + IA local (109 unidades) + Render submit |
| **RV4 Workers Pesados (Pool A)** | **5** | **103 s cada (515 s total)** | **15** | `Arma3_x64.exe+0x416C20` | Job System nativo do RV4 (animação/skinning, geometria, visibilidade, física) |
| **RV4 Worker Dedicado (Pool B)** | 1 | **73,2 s** | 14 | `Arma3_x64.exe+0x416C20` | Thread auxiliar de streaming/comandos |
| **NVIDIA DX11 Driver Thread** | 1 | **49,5 s** | 14 | `nvwgf2umx.dll+0xFD668C` | Submissão de comandos DX11 para a RTX 5060 Ti |
| **RV4 Workers Médios (Pool C)** | **4** | **30 s cada (120 s total)** | **13** | `Arma3_x64.exe+0x416C20` | Pool secundário (PhysX / pathfinding auxiliar / áudio/arquivos) |
| **XAudio2** | 1 | 10,4 s | 22 | `xaudio2_9.DLL+0x343C0` | Mixagem de áudio em tempo real |

**Problema descoberto na `v0.5.2` (`ThreadRedistributor v6`):**
- Em `src/dll/plugin_entry.cpp`, o modo `ccx1_isolate = true` confinou **todas as 68 threads secundárias** (incluindo os **5 workers Prio 15** + **4 workers Prio 13** + **driver NVIDIA** = **10 threads pesadas**) em apenas **`0xFC0` (`T6–T11`, ou seja, só 3 núcleos físicos do CCX1!)**.
- Enquanto isso, **2 núcleos físicos inteiros do CCX0 (`T2–T3` e `T4–T5`) ficaram subutilizados** (`T2` caiu para 3–19% durante o benchmark ON!).
- Como a Main Thread (`T0`) despacha jobs para os 5 workers Prio 15 e espera na barreira do frame, espremer 5 workers Prio 15 + 4 Prio 13 + driver NVIDIA em apenas 3 núcleos físicos causou **contenção de SMT no CCX1**, explicando a perda de `-1.2 FPS` no benchmark A/B da `v0.5.2`.

**Topologia correta para Ryzen 5 4600G (6C/12T):**
- **Núcleo Físico 0 (`T0` + `T1`):** `T0` exclusivo para a **Main Thread**; `T1` (irmão SMT) deixado **vazio** (zero contenção de pipeline/cache L1/L2 com a Main Thread).
- **Núcleos Físicos 1–5 (`T2..T11`, `mask = 0xFFC`):** **5 núcleos físicos inteiros** livres para os **5 workers Prio 15** (1-para-1 em `T2, T4, T6, T8, T10`) + workers Prio 13 e driver NVIDIA nos irmãos lógicos (`T3, T5, T7, T9, T11`).

---

### 1.3 Descoberta crítica #2: O que É e o que NÃO É possível paralelizar dentro do mesmo `Arma3_x64.exe`

| Subsistema da Main Thread | Dá para rodar em paralelo em múltiplas threads no mesmo `.exe`? | Motivo técnico comprovado |
| :--- | :---: | :--- |
| **SQF VM (`GameState::Execute`)** | **NÃO** | `GameState` (`0x1423B5BD0`) usa namespace global único, pilha única e alocador `FastAlloc` (`0x1423B10C0`) não-atômico para mutações de objetos. Execução paralela corrompe heap e gera `ACCESS_VIOLATION` imediato. |
| **IA Local (`localAI=109` / `Entity::Simulate`)** | **NÃO** | Cada `Entity::Simulate` lê/muta `GWorld`, dispara Event Handlers SQF (`GameState::Execute`) e altera arrays de `World` sem locks. |
| **Budget do Scheduler SQF (`ScriptVM::Simulate` `0x140373E20`)** | **SIM (Controle de p95/stutter)** | O campo `xmm2` (`budget_sec`) controla diretamente `ScriptSuspendLimiter::IsTimeLimitExceeded` (`0x140372740`). Podemos limitar o tempo máximo gasto por frame em scripts `spawn` (ex.: teto adaptativo `1.5–2.5 ms/frame` quando FPS < 60), suavizando travadas de `spawn`. **Porém:** chamadas *unscheduled* (`vtable 0x141DAF1B0`, `EachFrame`/`call`) não suspendem. |
| **Topologia dos 5+4 Workers Nativos + Driver NVIDIA** | **SIM (Ganho real imediato)** | Trocar `0xFC0` (3 cores) por `0xFFC` (5 cores físicos: `T2, T4, T6, T8, T10` com `Core 0 = T0+T1` 100% exclusivo para a Main Thread). |
| **Fast-Path do `World::UpdateEntities` em `ROLLBACK`** | **SIM (Zero overhead)** | Remover o disparo do `burst shield` quando `No-Gain Rollback` está ativo, devolvendo 100% do caminho nativo em cenas SQF/IA-bound. |
| **Telemetria SQF Scheduled vs Unscheduled** | **SIM (Diagnóstico cirúrgico)** | Ler `bool canSuspend = *(uint8_t*)(a5 + 0x08)` no hook `+0x3603A0` que já existe — custo zero, mostra exatamente quanto é `spawn` vs `call/EachFrame`. |

---

## 2. Comparativo Honesto de Ganho Esperado: `v0.5.3` vs `v0.6.0`

| Versão / Abordagem | O que faz | Ganho real esperado na missão `[AAL]` (109 IAs) | Chega a 60 FPS fixos com 109+ IAs? |
| :--- | :--- | :--- | :---: |
| **`v0.5.3` (In-Process / Singleplayer)** | 1) Topologia `Core 0 (T0+T1)` exclusivo Main Thread + `0xFFC` (5 cores físicos) para os 5+4 workers nativos e NVIDIA;<br>2) Controle de budget do Scheduler SQF (`0x140373E20`) para cortar picos de `spawn`;<br>3) Fix fast-path `UpdateEntities` em `ROLLBACK`;<br>4) Split de telemetria `SQF Sched` vs `Unsched`. | **+3 a +8 FPS** (eliminando o gargalo de 3 cores no CCX1 e reduzindo picos de p95/stutter). | **Não** — porque 109 IAs locais + `call/EachFrame` unscheduled ainda rodam na Thread 0 (~20–25 ms/frame). |
| **`v0.6.0` (Auto-Clone Dedicated Server + Headless Client no CCX1)** | 1) Captura automática do `-mod=...` (seus 50+ mods) direto do processo do jogo;<br>2) 1 clique sobe `arma3server_x64.exe` (`T6–T7`) + 1–2 HCs (`T8–T9`, `T10–T11`) no CCX1 e conecta seu cliente (`T0–T5`) em `127.0.0.1`;<br>3) **`localAI` cai de 109 para 0 na sua Thread 0** (IA + `[AAL]` + `SCAI` rodam nos outros núcleos físicos!). | **+20 a +35 FPS** (tira ~15–20 ms da Thread 0, levando ~35 FPS para **55–60+ FPS**). | **Sim** — é a única arquitetura que distribui IA e SQF em múltiplos núcleos físicos reais no motor RV4. |

---

## 3. Plano Proposto (para sua aprovação ANTES de compilar)

Para **parar de compilar várias vezes com pouco ganho**, temos duas opções limpas — você escolhe qual prefere:

### Opção A (Recomendada): Fazer um único salto consolidado **`v0.6.0`** (incluindo os 4 fixes da `v0.5.3` + Auto-Clone Server/HC)
- **Compilação única**, já trazendo:
  1. Topologia corrigida `Core 0 (T0+T1)` exclusivo Main Thread + `0xFFC` (5 cores físicos para os 5+4 workers RV4 + NVIDIA).
  2. Budget adaptativo do Scheduler SQF (`0x140373E20`) + telemetria `Sched vs Unsched` + fix fast-path em `ROLLBACK`.
  3. **Auto-Clone Server Local + Headless Client(s) no CCX1** (lê seus 50+ mods automaticamente do `arma3_x64.exe` via IPC, sem mexer em preset manual, e distribui as 109+ IAs nos núcleos livres).
- **Arquivos impactados:**
  - `src/dll/plugin_entry.cpp` (topologia `0xFFC` + captura de `GetCommandLineW()` via IPC)
  - `src/dll/rv4_engine_hooks.cpp` (hook `ScriptVM::Simulate +0x373E20` para budget de `spawn`, split `Sched/Unsched`, fast-path em `ROLLBACK`)
  - `src/common/include/a3perf/ipc.hpp`, `types.hpp`, `rv4_controller.hpp` (campos de budget SQF e `-mod` clonado)
  - `src/launcher/launcher_ui.cpp` + `src/launcher/hc_orchestrator.cpp` (botão 1-clique "Iniciar Sessão Multi-Core (Clonar Mods Atuais)")

### Opção B: Fazer primeiro só a **`v0.5.3`** (in-process) para validar o ganho da topologia `0xFFC` + budget do Scheduler SQF, e só depois a `v0.6.0`
- Mais rápido de implementar e testar (apenas `plugin_entry.cpp` e `rv4_engine_hooks.cpp`), porém limitado ao teto in-process (~+3 a +8 FPS e p95 mais liso, sem tirar as 109 IAs da Thread 0).

---

*Nenhum arquivo de código foi alterado nem compilado nesta etapa. Aguardando sua decisão entre **Opção A (salto único para `v0.6.0`)** ou **Opção B (`v0.5.3` primeiro)**.*
