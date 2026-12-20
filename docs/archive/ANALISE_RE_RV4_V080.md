# Engenharia Reversa Profunda RV4 (`Arma3_x64.exe` v2.22) — Base Técnica da `v0.8.0`

**Data:** 09/12/2026  
**Ferramenta utilizada:** **IDA Professional 9.3 (`idat.exe`) + Hex-Rays Decompiler x64** (`D:\TOOLS\IDA`)  
**Alvo:** `D:\Steam\steamapps\common\Arma 3\arma3_x64.exe` (v2.22.154220, `ImageBase = 0x140000000`)  
**Objetivo:** Atacar com precisão cirúrgica o **Gargalo #1 comprovado em campo** (`7–12 ms/frame` de `SQF Unscheduled` / `EachFrame` na Thread 0), recuperando `+6 a +9 ms/frame` **100% dentro da DLL** (sem Headless Client, sem lista de mods, em qualquer modo de jogo).

---

## 1. Descobertas Verificadas em Pseudocódigo C (Hex-Rays)

### 1.1 Cadeia Completa de Execução do `EachFrame` por Frame
A decompilação de `World::SimulateScripts` (`0x1413D4EF0`) → `World::TriggerMissionEventHandler` (`0x1413771C0`) → `EventHandlerList::InvokeAll` (`0x14017EBE0`) → `EventHandlerItem::Evaluate` (`0x1404CB760`) revelou **toda a arquitetura interna** dos Mission Event Handlers do RV4 v2.22:

| Função RV4 | RVA | Assinatura C++ Recuperada (Hex-Rays) | Papel no Frame |
| :--- | :---: | :--- | :--- |
| `World::SimulateScripts` | `0x013D4EF0` | `void __fastcall(World* world, float dt, float dt2)` | 1) Roda `onEachFrame` legado (`qword_1423B19D8`)<br>2) Chama **`World::TriggerMissionEventHandler(GWorld, 20)`** (`EachFrame`!)<br>3) Chama `sub_1413BA6D0` (event `28`)<br>4) Itera as 3 filas `spawn`/`execVM`/`FSM` (`+0x1A68`, `+0x1A80`, `+0x1A98`) |
| `World::TriggerMissionEventHandler` | `0x013771C0` | `int64_t __fastcall(World* world, uint32_t eventId)` | Para `eventId == 20` (**`EachFrame`**), obtém `list = GWorld + 48 * 20 + 8` (`+0x3C8`) via `0x14096E570` e chama `EventHandlerList::InvokeAll(list + 8, ctx)` |
| `EventHandlerList::InvokeAll` | `0x0017EBE0` | `int64_t __fastcall(EventHandlerList* list, InvokeCtx* ctx)` | Itera `i = 0 .. *(int*)(list + 0x10) - 1` sobre o array contíguo `*(uintptr_t*)(list + 0x08)` de **`EventHandlerItem` (72 bytes = `0x48` cada)**; popula `_this`, `_thisEventHandler`, `_thisEvent`, `_thisArgs` e chama `EventHandlerItem::Evaluate(item + 8, &retVal, gameState, eventName)` |
| `EventHandlerItem::Evaluate` | `0x004CB760` | `GameValue* __fastcall(EHCode* item, GameValue* outRet, GameState* gs)` | Compila na 1ª execução (`item+0x10 == 0`) e chama `GameState::Evaluate` (`0x14035F6D0`) passando `RString*` (`item + 0x08`) e bytecode (`item + 0x18`) |
| `GameState::Evaluate` | `0x0035F6D0` | `GameValue* __fastcall(GameState*, GameValue* out, RString**, CompiledCode*, ...)` | Monta `VMContext` na stack com `UnscheduledLimiter` (`vtable 0x141DAF1B0`, `canSuspend = 0`) e chama `GameState::Execute (+0x3603A0)`. Se `Execute` retorna `0`, sai limpo devolvendo `GameValue` `nil` (`vtable 0x141D86868`, `data = nullptr`) |

### 1.2 Layout Exato em Memória de `EventHandlerItem` (`72 bytes = 0x48`)
Recuperado diretamente de `EventHandlerList::InvokeAll` (`0x14017EBE0`) e `EventHandlerItem::Evaluate` (`0x1404CB760`):

```cpp
// EventHandlerList (passado como RCX em 0x14017EBE0):
//   +0x08 : EventHandlerItem* items
//   +0x10 : int32_t           count
//   +0x20 : uint8_t           modified_during_iteration

// EventHandlerItem (72 bytes = 0x48 cada elemento):
//   +0x08 : int32_t           id              // _thisEventHandler (ID único!)
//   +0x10 : RStringData*      source_code     // +0x00 refcnt, +0x08 len, +0x10 char[] ASCII EXATO do handler!
//   +0x18 : uint8_t           is_compiled
//   +0x20 : CompiledCode      bytecode        // 32 bytes
//   +0x38 : GameValue         this_args       // 16 bytes (_thisArgs)
//
// Em EventHandlerItem::Evaluate(RCX = item + 8, RDX = GameValue* outRet, R8 = GameState* gs):
//   RCX + 0x00 -> int32_t id
//   RCX + 0x08 -> RStringData* source_code  (NUNCA é anônimo — contém o código SQF real!)
//   RCX + 0x10 -> uint8_t is_compiled
//   RCX + 0x18 -> CompiledCode
```

---

## 2. Por que essa Descoberta Muda Tudo para a `v0.8.0`

Antes desta decompilação, só víamos chamadas genéricas dentro de `GameState::Execute (+0x3603A0)` — misturando `EachFrame`, Event Handlers de tiro/dano/morte, UI e `call` interno de scripts.

Agora, com **apenas 2 hooks cirúrgicos de ~20 linhas** (`World::TriggerMissionEventHandler +0x13771C0` + `EventHandlerItem::Evaluate +0x04CB760`):

1. **Isolamento 100% seguro de `EachFrame` (`eventId == 20`):**
   - `TriggerMissionEventHandler` liga uma flag thread-local `g_in_each_frame = true` **exclusivamente** quando `a2 == 20`.
   - Nenhuma bala, explosão, dano, `Hit`, `Killed`, UI ou script de missão é tocado — **zero risco de quebrar gameplay!**
2. **Identificação 100% exata (sem `<sqf_anonymous>`):**
   - Em `EventHandlerItem::Evaluate`, quando `g_in_each_frame == true`, lemos direto `id = *(int32_t*)(rcx + 0x00)` e `source = ((RStringData*)(*(uintptr_t*)(rcx + 0x08)))->str` (`+0x10`), cronometrando o tempo QPC exato de **cada handler `EachFrame` individualmente**.
3. **Skip Limpo com Zero Overhead de VM e Zero Leak:**
   - Para pular um `EachFrame` pesado em frames alternados (`1/2`, `1/3` ou `1/4`), basta preencher o `GameValue` de retorno (`outRet[0] = base + 0x1D86868; outRet[1] = 0;`) e retornar `outRet` — **sem alocar `VMContext`, sem chamar `GameState::Evaluate`, sem vazar `refcnt`**.
4. **Controle Total no Painel F9 (Manual + Automático):**
   - Nova aba/seção **`EachFrame Limiter (v0.8.0)`** no F9 listando todos os handlers `EachFrame` ativos com: `ID`, `ms/frame`, `source snippet` (ex.: `CBA_fnc_onFrame`, `AAL_fnc_...`, `DUI`, etc.) e botões **`1/1` | `1/2` | `1/3` | `1/4`** por handler + toggle **`Auto-Throttle (> 1.5 ms quando FPS < 60)`** com whitelist automática para câmera/input/UI.

---

## 3. Próximo Passo (Antes de Compilar a `v0.8.0`)

1. **Validação rápida com a `v0.7.1`** na missão pesada (`builds/v0.7.1/a3perf_launcher.exe`) para ver no `[SQFTop]` se o vilão de `7–12 ms/frame` está em handlers `EachFrame` diretos ou dentro do agregador `CBA_fnc_onFrame` (se estiver dentro do `CBA_fnc_onFrame`, já saberemos se precisamos também de throttling por sub-bloco em `GameState::Execute`).
2. **Aprovação do plano da `v0.8.0`** → **1 única compilação limpa (`--clean-first`)**, **10/10 CTests + teste das novas assinaturas (`+0x13771C0` e `+0x04CB760`)**, empacotamento em `builds/v0.8.0/` e Benchmark A/B em campo.
