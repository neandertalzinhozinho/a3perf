# RE â€” ExtraÃ§Ã£o Total do `arma3_x64.exe` (plano + estado honesto)

Atualizado: 2026-12-12 Â· Parte do objetivo inegociÃ¡vel: **fazer o Arma 3 usar 100% da CPU** (ver `PLANEJAMENTO_MESTRE.md` Â§1).

## 1. Estado real (sem enfeite)
| Item | SituaÃ§Ã£o |
|---|---|
| IDA Pro 9.3 + Hex-Rays | Usado. Banco `scratch\arma3_re.i64` (261 MB, auto-anÃ¡lise completa do exe **154220**). |
| DecompilaÃ§Ã£o | **CirÃºrgica**: ~dezenas de funÃ§Ãµes (SimulateScripts, uSens, GJobManager, PhysX scratch, PostSimEntitiesâ€¦) â‰ˆ 0,5 MB de C. **Nunca foi extraÃ­do 100% do executÃ¡vel.** |
| Ghidra 12.2 | Usado sÃ³ pelo projeto paralelo (headless `-noanalysis` + callees) para ~15 funÃ§Ãµes do 154245. |
| Frida / x64dbg / ret-sync | **Nunca usados.** Toda evidÃªncia Ã© estÃ¡tica + amostragem RIP. Zero tracing dinÃ¢mico de submit/worker. |
| Diaphora / capa / yara / floss / rizin / ImHex | Instalados em `D:\TOOLS`, **nÃ£o usados**. |
| Build 154245 (instalada) | **Sem banco IDA prÃ³prio.** RVAs vieram de scan AOB/xref pontual. |
| OfuscaÃ§Ã£o/packing | **Nunca verificado formalmente** (entropia/seÃ§Ãµes/anti-debug). Assumido "sem packer" por o IDA ter analisado normalmente. |
| Nomes/estruturas | Poucos sÃ­mbolos manuais; sem RTTI recuperada, sem tipos de `World`, `Entity`, `GJobManager`, `cSim`, `AIBrain`. |

ConsequÃªncia: cada hook novo custa dias porque redescobrimos o motor funÃ§Ã£o por funÃ§Ã£o. O diferencial do projeto (RE) ainda nÃ£o foi usado em escala.

## 2. Meta da extraÃ§Ã£o total
Ter um **mapa completo e navegÃ¡vel do motor** (funÃ§Ãµes nomeadas, vtables/RTTI, structs, grafo de chamadas, loops paralelizÃ¡veis, alocadores, locks) para 154220 **e** 154245, regenerÃ¡vel por script a cada update do jogo.

### EntregÃ¡veis
1. **E1 â€” Banco IDA 154245** + auto-anÃ¡lise completa (e import dos nomes do 154220 via Diaphora).
2. **E2 â€” Dump total Hex-Rays**: todas as funÃ§Ãµes decompiladas em `re_out\<build>\*.c` (Ã­ndice JSON: RVA, tamanho, callers/callees, strings referenciadas, chamadas a APIs de sync/alloc).
3. **E3 â€” RTTI + vtables**: classes do RV4 (`World`, `Entity*`, `AIBrain`, `AISubgroup`, `GameState`, `ScriptVM`, `GJobManager`, `cSim`, `Landscape`â€¦) com layout inferido (offsets mais acessados por classe).
4. **E4 â€” Strings/xrefs**: todo texto do motor (`enfWork*`, `ParallelFor`, profiler markers, nomes de comandos SQF) â†’ mapeia cada comando SQF ao seu handler C++ (ex.: tabela de `GameState` com ~2.000 comandos).
5. **E5 â€” Mapa de concorrÃªncia**: todo uso de `CreateThread`, `WaitForSingleObject`, `Interlocked*`, `SRWLock/CRITICAL_SECTION`, TLS (`TlsGetValue`, `gs:`) com funÃ§Ãµes donas â†’ onde o motor jÃ¡ Ã© paralelo, onde hÃ¡ lock global, e qual estado Ã© por-thread (a chave do transplante).
6. **E6 â€” Mapa de alocaÃ§Ã£o**: `FastAlloc`/`tbb4malloc`/`malloc` e sua thread-safety (a causa de todas as falhas de EXP-1).
7. **E7 â€” Candidatos a paralelizaÃ§Ã£o**: loops por entidade/grupo/unidade com anÃ¡lise de escritas compartilhadas (ranking automÃ¡tico por pureza Ã— custo na T0).
8. **E8 â€” Tabela de RVAs automÃ¡tica**: gerador que, a cada build, resolve todos os RVAs dos hooks por assinatura+diff (substitui scan manual; alimenta `rv4_v2xx`).
9. **E9 â€” VerificaÃ§Ã£o de ofuscaÃ§Ã£o**: entropia por seÃ§Ã£o, imports ocultos, strings cifradas (floss), checks anti-debug, regiÃµes com cÃ³digo gerado em runtime; `capa`/`yara` no exe e nas DLLs do motor.

## 3. Pipeline (ferramentas â†’ entregÃ¡vel)
| Etapa | Ferramenta | SaÃ­da |
|---|---|---|
| Auditoria de packer | `die`, `pe-bear`, `floss`, entropia | E9 |
| AnÃ¡lise full 154245 | `idat -A` (headless) | E1 |
| TransferÃªncia de nomes 154220â†’154245 | **Diaphora** (export SQLite dos 2 bancos + diff) | E1, E8 |
| DecompilaÃ§Ã£o massiva | IDAPython + Hex-Rays, **N processos IDA em paralelo** (cada um processa fatia de funÃ§Ãµes em cÃ³pia do `.i64`) | E2 |
| RTTI/vtables/structs | IDAPython (`??_R4` / MSVC RTTI), heurÃ­stica de offsets | E3 |
| Strings/comandos | IDAPython + floss | E4 |
| ConcorrÃªncia/alocaÃ§Ã£o | IDAPython (xrefs a APIs) + capa | E5, E6 |
| Ranking de paralelizaÃ§Ã£o | script sobre E2/E5/E6 | E7 |
| **Verdade dinÃ¢mica** | **Frida** (spawn do jogo, hook em `ParallelFor`/enqueue/wake/Wait/FastAlloc, histograma de quem submete o quÃª e em qual thread) + **x64dbg** (breakpoints condicionais) | valida E5â€“E7 |
| OrquestraÃ§Ã£o | `run_workflow` (agentes lendo E2 por mÃ³dulo) | resumo por subsistema |

### Estimativa de tempo (hardware: 12T)
- Auto-anÃ¡lise IDA 154245: ~10â€“20 min (uma vez; o 154220 jÃ¡ existe).
- Diaphora diff: ~15â€“30 min.
- DecompilaÃ§Ã£o total (~100k+ funÃ§Ãµes): serial > 3 h; **com 8â€“10 processos IDA paralelos â‰ˆ 25â€“40 min**.
- Frida tracing: ~1 h para montar scripts + sessÃµes automÃ¡ticas de 3â€“5 min (usando o autotest).
- Total atÃ© E1â€“E8: ~3â€“4 h de relÃ³gio, em grande parte automÃ¡tico.

## 4. Como isso destrava o objetivo (CPU 100%)
- **E5+E6** respondem de uma vez o que bloqueou EXP-1: qual contexto/TLS o `enfWorkShort` possui e como entrar nele legitimamente (hook do loop do worker), e quais alocaÃ§Ãµes exigem serializaÃ§Ã£o.
- **E7** escolhe com dados (nÃ£o palpite) os prÃ³ximos loops da T0 a transplantar (sensores, planning, PostSim, partes do PhysX).
- **Frida** mostra em tempo real quem espera quem (`GJobManager::Wait` 21,7% da T0) â†’ base da Frente B.
- **E8** elimina o custo de cada update do jogo (154220â†’154245 custou um projeto inteiro).

## 5. Ordem de execuÃ§Ã£o proposta (sem compilar o produto)
1. E9 (auditar packer/ofuscaÃ§Ã£o) â€” 10 min.
2. E1 (+Diaphora) â€” banco 154245 com nomes.
3. E2/E3/E4 em paralelo multiprocesso.
4. E5/E6/E7 + Frida com o autotest.
5. RelatÃ³rio `RE_RESULTADOS.md` com a lista priorizada de transplantes â†’ sÃ³ entÃ£o escrever cÃ³digo.

## 6. Resultado E9 — auditoria de packer/ofuscação (12/12/2026, build 154245)
- DIE: MSVC 14.43 / VS2022, assinado (Authenticode), **proteção: SteamStub x64**.
- Seções (entropia): `.text` 6,46 (código normal, **não cifrado em disco**), `.rdata` 6,09, `.data` 5,21, `.pdata` 6,96, `.rsrc` 6,76, `.reloc` 5,46, **`.bind` 232 KB entropia 7,96 = stub SteamStub (cifrado)**, overlay 12 KB (7,66 = assinatura).
- Conclusão: **o código do motor (.text) é analisável direto do arquivo**; SteamStub só protege o entry point (.bind). Não há ofuscação de lógica nem virtualização no RV4. Cuidado apenas para (a) não confundir o stub `.bind` com código do motor e (b) usar dump da memória (Frida/x64dbg após o entry) se alguma região mudar em runtime. Para análise estática, o .exe de disco basta.

## 7. Progresso RE-TOTAL (12/12/2026 — build 154245)
- **E1 (Banco IDA 154245):** concluído (`scratch\re245\arma3_154245.i64`, 513 MB, 77.326 funções). Diaphora travou na exportação; exportador próprio validou as 9 âncoras principais, mas casamento automático por hash cobriu só ~2,1% devido à recompilação. Decisão: extração dirigida por evidência dinâmica.
- **E2 dirigido (Hex-Rays):** 405 funções (cadeia do JobManager, worker loop, simulação, SQF, SceneDraw) em `scratch\re_out\154245\` + 14 funções quentes da T0 em `scratch\re_out\hot\`.
- **Verdade dinâmica (Frida 17.31.1 + Sampler externo):**
  - `probe_t0wait.js`: **refutou** a hipótese de T0 bloqueada em `0x40A150` (`0` chamadas). T0 já é worker (`idx=0`, `TLS+80 != 0`) e gasta só ~2,5% em `JobManagerWait`.
  - `t0_sampler.py` e `thr_sampler.py` (40 s em `a3perf_autotest.Altis`): revelaram que **~39% da T0** vai em *spin-wait* em `sub_19D80F0` (`endHL` drenando buffer de comandos de renderização), a **Render Thread** passa **63,11% em `ntdll.dll`** + 20,3% DX11/NVIDIA, e os **11 workers** ficam **99,8% ociosos em `sub_40A020`**. Outros hotspots seriais da T0: quadtree espacial 4×4 (`sub_12DD800` / `sub_12CBD30`), `sub_13E2F10` (`World::Simulate`), `sub_17EF9F0` (`dmomt`) e `sub_40BC20`.
- **RE de Combate 3D Pesado (`a3perf_heavy.Altis` com `briefing=0`, 656 IA + 20 blindados, 4 FPS / 250 ms — Achados 7–8):**
  - Corrigido o autotest (sem `briefing=0` o jogo ficava na tela de briefing 2D; em 3D real `sub_19D80F0` cai para 0%).
  - Descompiladas `162F70.c`, `15C5D0.c`, `15EC40.c`, `15FE40.c`, `404580.c`, `13E2F10.c`, `4063E0.c`, `15E140.c`, `14E4070.c` (`re_out\heavy_combat\` e `re_out\gold\`).
  - **2 alvos definitivos fechados com prova dinâmica (Frida `probe_heavy_wait.js`):**
    1. `jobVisPar` (`0x162F70` → `0x15C5D0` → `0x15EC40`): bug de **181.256 micro-jobs/frame** (~5,8 MB/frame alocados + ~180.800 jobs que acordam só para testar QPC > deadline e sair) + varredura serial `0x15E140` (~21 ms/frame na T0).
    2. `"uSens"` (`0x13E3F91` → `0x404580` → `0x13C73D0`): **1 único job monolítico** que bloqueia a T0 em `JobManagerWait`/`4063E0` por **54,4 ms/frame (máx 81,6 ms)** enquanto 10 dos 11 workers dormem 94% do tempo.
- **Marco `v0.9.7` concluído e validado A/B (13/12/2026):** hook `jobVisPar` chunking (`+0x15C5D0` / `+0x15EC40`) reduziu 25k–43k micro-jobs/frame → 96 chunks em combate 3D ativo (`a3perf_heavy.Altis`), elevando combate ativo de **8,4 → 10,5 FPS (+25%)** e `fpsMin` de **6,4 → 8,8 (+37,5%)** (pico: 6 → 10 FPS, +67%), com 0 ERR / 0 crash.
- **Marco `v0.9.8` concluído e validado A/B (13/12/2026):** patch RIP-relative adaptativo `SimSubstep` (`+0x13E5E28` / `+0x13E5E45`, `0,025s/0,050s/0,075s` sem slow-motion) + clamp `dt ≤ 0,10s` em `WorldUpdateSens`; A/B em `a3perf_heavy.Altis` subiu de **9,50 → 11,00 FPS (+15,8%)** e `fpsMin` de **7,38 → 8,75 (+18,6%)**, com 0 ERR / 0 crash. `CPU12T` permanece em **23,4%**.
- **Achado 11 (RE `v0.9.9` concluída):** `4039E0.c` provou que `WorldUpdateSens` roda os 434 `AiBrain::UpdateSensors` em um laço **100% single-threaded de `SwitchToFiber`** (45–56 ms num único worker). Em `138C700.c` (`"mtVehS"`), mapeamos a **primitiva nativa `ParallelFor` 12-thread do motor** (`0x0138C700`), que roda em todos os `enfWorkShort` workers nativos com TLS/`FastAlloc` legítimos.
- **Marco `v0.9.9` concluído e validado A/B (13/12/2026 — 12/12 THREADS REAIS):** `WorldUpdateSens` plugado na primitiva nativa `0x138C700`, comprovado com `workers_ativos=12 (mask=0x0FFF)` em 640+ frames consecutivos, 0 ERR / 0 crash. A/B em `a3perf_heavy.Altis`: **12,00 → 15,11 FPS (+25,9%)**, `fpsMin` **10,40 → 13,00 (+25,0%)**, **`CPU12T` saltou de 27,6% → 43,6% (+58%)**, `uSens` caiu de `45–56 ms → 21–25 ms`.
- **Marco `v0.9.10` (ROLLBACK, 13/12/2026):** `SimEnt12T` (`0x138A8A0` → `Entity::Simulate` vtable+3000 via `0x138C700`) deu deadlock no autotest (locks globais não-reentrantes em `Entity::Simulate`). Desligado; **`v0.9.9`** segue como build validada (`+25,9% FPS`, `CPU12T 27,6% → 43,6%`, `12/12 workers ativos`).
- **Marco `v0.9.11` concluído e testado A/B (13/12/2026):** 64-shard striped mutex (`alignas(64)`) + split `serial_plan` vs `par12t`. Resultado (`a3perf_13600.log`): **0 `[ERR]`, 0 `[WRN]`, 0 crash, `faults=0` em 1.320 chamadas**, `workers=12 (mask=0x0FFF)`, **`CPU12T` saltou de `26,9%` → `44,7%` (+66%)**. O split revelou a causa exata do `-7% FPS` (`13,22 → 12,30`): `serial_plan = 0,35–0,61 ms`, mas **`par12t = 25–27 ms`** porque processa todas as 84 unidades sem deadline (~300 thread-ms/frame vs teto de 7 ms single-thread do Vanilla).
- **Marco `v0.9.12` concluído e validado A/B (13/12/2026):** deadline de parede (`3,5 ms`) + round-robin justo no functor 12T (`a3perf_16864.log`). **0 `[ERR]`, 0 `[WRN]`, 0 crash, `faults=0` em 1.280 chamadas**, `workers=12 (mask=0x0FFF)`, **`10,38 → 12,40 FPS (+19,5%)`**, `fpsMin` **`8,38 → 10,40 (+24,1%)`**, **`CPU12T 24,9% → 37,0% (+48,6%)`**, `uSens` caiu para `14,0–17,5 ms` e `JobWait` para `27–30 ms`. RE de `re_out/v0913/` (`40C230.c`, `40B490.c`, `1654BB0.c`) confirmou que `enfWorkLong` é assíncrono e não trava a T0.
- **Marco `v0.9.13` (ROLLBACK, 13/12/2026):** `g_orig_aibrain_hook` está em `AiBrain::UpdateSensors` (não em `0x13B1E40`), então chamar `0x15B24E0(*(unit+8), budget)` disparou SEH AV em `+0x15B251B` (0 crash, circuit-breaker desligou EXP-1). Revertido imediatamente; **`builds\v0.9.12\`** segue como build validada atual. Próximo: descompilar `sub_14153CD80` (`0x15250F0`, `36,7 ms/frame` em 2.181 micro-jobs/frame `0x404510`) e o `AiBrain::UpdateSensors` real antes de compilar a `v0.9.14`.
