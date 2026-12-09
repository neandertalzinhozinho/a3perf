# ULTRAPERFARMA3 — Engenharia Reversa do Loop de Simulação & Plano do Virtual HC Embutido na DLL

> **Status (`09/12/2026`):** **Pilar 1 (`cSim::DoWork +0x1388740`) e Pilar 2 (`Async .rpt Offload`) IMPLEMENTADOS e VALIDADOS na `v0.7.0`–`v0.7.1`** (`10+ min` em campo sem crash com `166 IAs` e `341 spawns`).  
> A telemetria empírica provou que `cSim::DoWork` já roda **`99,7%` paralelo** (`Par=800..2609` vs `Def=0..7`) e que o gargalo #1 restante na Thread 0 é **`SQF Unscheduled` (`7–12 ms/frame`) + `World::SimulateAI`**. Ver **[PLANEJAMENTO_MESTRE.md](../PLANEJAMENTO_MESTRE.md)**.

**Data:** 08/12/2026  
**Alvo:** `Arma3_x64.exe` v2.22.154220 (`ImageBase = 0x140000000`)  
**Objetivo:** 100% dentro da `a3perf_x64.dll` (zero processo extra, zero porta de rede, zero lista de mods), funcionando em **qualquer modo de jogo** (Singleplayer, Host LAN, Editor, MP) com **qualquer mod**.

---

## 1. Descoberta Principal: O Motor Paralelo Nativo (`cSim` / `GJobManager`) do RV4 v2.22

Ao disassemblar `World::Simulate` (`0x1413CE350..0x1413CF200`), localizamos o coração da simulação de entidades e o motivo exato pelo qual parte das entidades roda em paralelo e outra parte entope a Thread 0:

| Símbolo / Função | VA / RVA | Papel exato confirmado no Assembly |
| :--- | :---: | :--- |
| `GJobManager` | `RVA 0x0247B410` | Gerenciador global de jobs paralelos do RV4 |
| `GJobManager::GetWorkerCount` | `RVA 0x00400150` | Retorna número de workers (`5` no Ryzen 6C/12T) |
| `World::SimulateEntitiesParallel` | `RVA 0x013D1BD0` | Divide `GWorld + 0x1C08` (`count = +0x1C10`) em `chunk_size = count / (workers + 1)` e despacha jobs `"cSim"` (`0x158` bytes cada, construtor `0x141381CB0`) |
| `cSim::DoWork` (Worker Callback) | `RVA 0x01388740` | `vtable 0x141FB3468 [+0x10]`. Executado em paralelo pelos 5 workers Prio 15 |
| `World::SimulateAI / Centers` | `RVA 0x013C2110` | Acessa os `AICenter`s em `GWorld + 0x1828`, `+0x1830`, etc. |
| `World::SimulateScripts` | `RVA 0x013D4EF0` | Loop de scripts `spawn` (`GWorld + 0x1A78`) → `ScriptVM::Simulate` (`0x140373E20`) |
| `GLandscape::Simulate` | `RVA 0x01957320` | Chamado em `0x1413CE59F` com `GLandscape` (`0x142549100`) |
| `Scene::Draw` | `RVA 0x013B7020` | Chamado em `0x1413B5452`, logo após `World::SimulateScripts` (`0x1413B5432`) |

### Como `cSim::DoWork` (`0x141388740`) decide Thread 0 vs Workers Paralelos

```asm
0x141388770: mov  rcx, [rdi]            ; entity = chunk[i]
0x141388773: mov  rax, [rcx]            ; entity->vtable
0x141388776: call [rax + 0xAB0]         ; bool needsMainThread = entity->NeedsMainThreadSimulate()
0x14138877C: test al, al
0x14138877E: jne  defer_to_main_thread  ; TRUE  -> empilha em job->deferred[+0x38] para rodar na Thread 0!
0x141388780: mov  rcx, [rdi]
0x141388783: mov  r8d, 1
0x141388789: movss xmm1, [rsi + 0x30]   ; delta_t
0x141388791: call [rax + 0xBB0]         ; FALSE -> roda entity->Simulate(delta_t, 1) EM PARALELO NO WORKER!
```

**Conclusão técnica:**
- O RV4 v2.22 **já simula em paralelo nos 5 workers** toda entidade que retorna `false` em `vfn[+0xAB0]`.
- O gargalo da Thread 0 vem de **3 fontes concretas**:
  1. As entidades em `GWorld + 0x1C08` que retornam `true` em `vfn[+0xAB0]` (jogadas para a fila `deferred` da Main Thread).
  2. Os scripts SQF (`GameState::Execute +0x3603A0`, `6–15 ms/frame`).
  3. Escrita síncrona de logs `.rpt` (`WriteFile` / `FlushFileBuffers` na Thread 0).

---

## 2. Arquitetura do Virtual HC Embutido na DLL (`v0.7.0`, Zero Rede, Zero Lista de Mods)

Funciona em **qualquer modo de jogo** (SP, Host LAN, Editor, MP) e com **qualquer mod**:

### Pilar 1 — Hook em `cSim::DoWork` (`+0x1388740`) + Virtual HC Time-Slicing Nativo
- Intercepta cada chunk de `GWorld + 0x1C08` nos próprios workers paralelos (`T2, T4, T6, T8, T10`) — **ou seja, a decisão de distância/prioridade já roda 100% em paralelo nos workers, custo ZERO na Thread 0!**
- Para cada entidade que pediu `MainThread` (`vfn[+0xAB0]() == true`):
  - Lê posição via `vfn[+0x1A8]()` (`VisualState + 0x2C`, read-only) e calcula distância 3D à câmera (`GWorld + 0xDF0`).
  - **Entidade próxima (`<= 250m`), jogador, veículo tripulado ou em combate:** entra normalmente na fila `deferred` (`1/1` full-rate, zero perda de fidelidade).
  - **Entidade distante fora de combate (`> 250m`..`> 800m`):** aplica *time-slicing* adaptativo (`1/2` ou `1/4` quando FPS < 60), evitando que ela entre na fila `deferred` da Thread 0 em todos os frames!
  - **Zero `ACCESS_VIOLATION`:** nunca executamos `Simulate` de entidade `MainThread-only` em worker thread; apenas filtramos/escalonamos **nos workers** o que entra na fila `deferred` da Thread 0!
- **Telemetria ao vivo no F9:** mostra `ParallelSim: X workers | DeferredMain: Y (Throttled: Z)`.

### Pilar 2 — Offload Assíncrono do `.rpt` (`WriteFile` / `FlushFileBuffers` → Thread CCX1)
- Hook IAT/MinHook em `WriteFile` / `FlushFileBuffers` filtrado apenas para o handle do arquivo `.rpt` (identificado via `GetFinalPathNameByHandleW` uma única vez na 1ª escrita).
- Copia o buffer para uma fila lock-free (ring buffer) e retorna imediatamente (`TRUE`) na Thread 0 — uma thread dedicada no CCX1 grava no disco em lote, eliminando travadas de I/O de `Ref to nonnetwork object` e logs de mods (`[AAL]`).

### Pilar 3 — Tudo-em-Um dentro do `@a3perf` (Painel F9 Bonito & Organizado)
- Todas as opções organizadas por nível de desempenho no painel **F9** (sem precisar de launcher externo se carregado como `@a3perf`, e funcionando também via auto-injeção):
  - **Nível 1 — Core0 + 5 Cores Workers (`0xFFC`)**
  - **Nível 2 — Culling Visual + Anti-Bombardeio + Scheduler SQF (`+0x373E20`)**
  - **Nível 3 — Virtual HC Embutido (`cSim` Deferred Time-Slicing + Async `.rpt` I/O)**

---

## 3. Riscos & Salvaguardas Obrigatórias
- **Proteção contra entidades críticas:** nunca throttlar o jogador (`focus_entity`), veículos aéreos/projéteis ou entidades a `<= 250 m` da câmera.
- **No-Gain Rollback automático:** se o time-slicing de `deferred` não reduzir frame time em 5 segundos, reverte suavemente para `1/1`.
- **Assinatura verificada:** validar os 16 bytes de prólogo de `0x141388740` (`cSim::DoWork`) em `verify_rv4_v222_image()` + CTest real contra `Arma3_x64.exe` antes de permitir o hook.

---

*Status: Análise e plano concluídos. Nenhuma linha de código foi alterada nem compilada. Pronto para implementação na `v0.7.0` após aprovação.*
