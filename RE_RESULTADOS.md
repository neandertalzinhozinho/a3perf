# RE_RESULTADOS – 154245 (descompilação dirigida, Hex-Rays)

**Atualização de 13/12/2026.** A aprovação anterior do Gate 3 foi suspensa após dois pares adicionais com travamento e violação de acesso. Consulte o [diagnóstico dos dois dumps e a contenção do EXP-1](ETAPA_4_V0915.md). As aprovações abaixo são históricas.

Origem: `scratch/re_out/154245/` (405 funções: alvos + callees até profundidade 2). Índice em `index.json`.

## Achado 1 – Motor de jobs é baseado em FIBERS
- `0x402C20`: `ConvertThreadToFiber(NULL)`, o handle é guardado em `TLS+48`.
- Worker loop `0x409600(ctx)`: grava `TLS+80 = ctx` (contexto de worker), converte em fiber, e repete:
  `pop local (0x407B20)` -> `execute (0x406D10)`; fila vazia -> espera (`0x40A020`) e testa `0x406F80`.
- `0x407B20` (pop): fila local do worker (`0x4066A0`), fila global (`GJobMgr+5824`), depois **rouba** das filas dos outros workers (stride 232 B, base +1192, contagem em +6188).

## Achado 2 – Por que a Thread 0 fica parada (causa raiz dos ~21% em Wait)
`JobManagerWait 0x40A320(mgr, counter)`:
- Se `TLS+80 != 0` (é worker): enquanto o contador não chega a `0x80000000`, **executa jobs** (pop/steal) – ajuda.
- Se `TLS+80 == 0` (**Thread 0**): cai em `0x40A150` -> `0x403F40(counter, i, INFINITE)`: **bloqueia dormindo**, sem executar nada.
=> A T0 só espera enquanto 7 workers (exThreads=7) trabalham e os outros núcleos ficam ociosos.

## Implicação (Frente B, caminho legítimo)
Fazer a T0 executar jobs enquanto espera = hook em `0x40A150` (ou em `0x40A320`) que faz o mesmo laço do ramo worker (pop `0x407B20` + exec `0x406D10`) usando um contexto de worker próprio da T0.
Riscos a validar (sem compilar às cegas): (1) o contexto de worker precisa de índice/slot válido (`ctx+4` é o índice próprio; o laço de roubo pula `v3 == ctx+4`); (2) execução de job exige fiber próprio (`TLS+48`) – a T0 já pode ter fiber; (3) jobs que assumem TLS de worker.
Passo seguinte: ler `0x406D10`, `0x4066A0`, `0x403F40` e estrutura do ctx; confirmar com Frida (contagem de Waits da T0 por frame e tempo bloqueado) antes de qualquer código.

## Diff 220 x 245
Casamento automático por hash/strings cobre só ~2% (código recompilado, 77k vs 61k funções). As 9 âncoras conhecidas conferem. Decisão: extração dirigida em vez de mapa total.

## Achado 3 – Executar job e filas (leitura estática)
- `0x406D10(mgr, job)`: lê `ctx = TLS+80`, `idx = ctx+4`; marca o contador do job com `idx|0x60000000`, chama `job->fn(job, idx)` (vtable[0] em `job+0`), faz `0x40A220(mgr+24)` antes e `0x40A220(ctx)` depois (acordar/sinalizar). **Exige ctx válido em TLS+80** (senão AV em ctx+4).
- Filas = deque Chase-Lev por worker (`0x4066A0` pop do próprio lado, `0x409E80` steal do outro lado, CAS em `0x406470`); fila global MPMC por ticket (`0x406520`, base `mgr+5824`). Steal é lock-free: **a T0 pode roubar sem ter deque propria útil**, basta ctx com `ctx+4` distinto dos workers.
- Roubo itera `mgr+6188` workers, stride 232 B, deques em `mgr+1192+232*i`.
- Espera da T0 = `0x403CA0(counter, i, -1)` (INFINITE).
### Design do hook (DESCARTADO após validação dinâmica)
A hipótese de que a T0 não tinha `ctx` e bloqueava em `0x40A150` caiu na medição com Frida (ver Achado 4).

## Achado 4 – Validação dinâmica com Frida (hipótese inicial refutada)
Testes no jogo vanilla (154245, missão `a3perf_autotest.Altis`, `-enableHT -cpuCount=12 -exThreads=7 -hugePages`) via `probe_t0wait.js` / `probe_run.py`:
- **T0 já é worker (`idx = 0`, `ctx = 0x1e9dc728520`, `fiber = 0x1e9d8abf080`)**: em 60 s e 40 s, `T0Block` (`0x40A150`) teve **0 chamadas**.
- Em 40 s (`1214` frames, `frameAvg = 32,97 ms`, `p95 = 45,39 ms`), a T0 chamou `JobManagerWait` (`0x40A320`) `6089` vezes, totalizando **985,80 ms** (~2,5% do tempo) e executando `1241` jobs enquanto esperava.
- Todos os **11 workers** (`idx 1..11`) estavam ativos (~13,1k–15,0k jobs cada), mas entraram em `WorkerIdle` (`0x40A020`) entre **4534 e 4764 vezes** cada.
- Conclusão: o gargalo não é espera em `JobManagerWait`, e sim trabalho serial/esperas da própria T0 fora do pool de jobs.

## Achado 5 – Profiling por amostragem (T0 e Multi-Thread)
Amostragem externa (`t0_sampler.py` e `thr_sampler.py`, 40 s em `a3perf_autotest.Altis`):

### Thread 0 (`TID 9272` / `TID 17900`, 82% CPU; 7665 / 3306 amostras)
- **`sub_19D80F0` (31,61% excl solo / 29,16% multi-thread) + `ntdll.dll` (20,69% dentro dos 22,53% `outside`)**:
  - Cadeia inclusiva: `sub_1AB63D0` (56,9%–58,2%) → `sub_13E2F10` (`World::Simulate` / `uSens`, 47,5%–49,8%) → `sub_154AE00` (38,4%–39,3%) → `sub_19E6BB0` → `sub_1A05200` (`"endHL"`, 38,9%–39,2%) → `sub_19D6520` → `sub_19D66C0` → **`sub_19D80F0`**.
  - Descompilação de `19D80F0.c` confirma: é um **spin-wait drenando o ring buffer de comandos de renderização** (`"Internal error: Rendering command buffer to small"`), chegando a rebaixar a prioridade da T0 (`SetThreadPriority`), executar `_mm_pause()`, `SetEvent`, callback `vtable[0]` e `PeekMessageA` enquanto espera a Render Thread consumir comandos.
- **Quadtree espacial 4×4** (`sub_12DD800` 13,8%–14,7% incl → `sub_12CBD30` 11,5%–12,0% incl, `sub_12DD9B0` 9,0%–9,2% incl, `sub_12D5EB0` 4,9%–5,3% excl, `sub_619130` 3,2%–3,3% excl): travessia recursiva/bit-shifted executada serialmente na T0.
- **`sub_40BC20` (19,70%–21,87% incl)**: despachante de lotes de jobs (`0x407600` / `0x405DB0` / `0x4089F0` / `JobManagerWait 0x40A320`), com `WaitCounter` em 8,79% incl e `JobManagerWait` em 3,90% incl.
- **`sub_17EF9F0` (`"dmomt"`, 25,4%–27,6% incl)** e `tbb4malloc_bi_x64.dll` (0,91% excl).

### Render Thread (`TID 6100`, 50,8% CPU, 3307 amostras) e Workers
- **Render Thread (`TID 6100`)**: **83,40% `outside`** (**63,11% `ntdll.dll`**, `15,27% nvwgf2umx.dll`, `5,02% d3d11.dll`). No `.exe`: `sub_19E73F0` → `sub_1A21C30` → `sub_19D5BF0` (98,9% incl), `sub_19F8C00` (3,66% excl), `sub_19E6220` (3,42% excl), `sub_19F7C50` (2,45% excl).
- **Workers (`TID 20444` 2,3% CPU, `TID 22416` 2,0% CPU)**: **99,82%–99,88% em `sub_40A020` (`ntdll.dll`)**, ociosos quase o tempo todo. `TID 11356` (3,9% CPU): 95,86% `ntdll.dll`, 2,93% `nvwgf2umx.dll`.

### Próximo foco de RE
1. Descompilar a Render Thread (`19D5BF0`, `19E73F0`, `19E6220`, `19F7C50`, `19F8C00`) para descobrir por que ela passa 63,11% em `ntdll.dll` enquanto trava a T0 por ~39% no flush `endHL` (`sub_19D80F0`).
2. Mapear `sub_13E2F10`, `sub_17EF9F0` e a consulta na quadtree (`sub_12CBD30` / `sub_12DD9B0`) para paralelização nos workers hoje ociosos (~99,8% em espera).

## Achado 6 – Barreira Ping-Pong T0 ↔ Render Thread (descompilação `re_out/render_and_t0/`)
Descompiladas 14 funções da Render Thread e dos hotspots restantes da T0:
- **Loop da Render Thread (`19E73F0.c`):** aguarda em `sub_140421250(&v8, 2, INFINITE)` (`WaitForMultipleObjects`, **59,06% incl** da Render Thread = causa dos 63,11% em `ntdll.dll`). Quando acordada, consome o *ring buffer* de 65.536 entradas (184 B cada, ~12 MB em `a1 + 318008`) via `1A21C30` → interpretador de 68 opcodes `19D5BF0` (onde `case 0x33` → `D89AA0` → `19F7C50` responde por **79,07% incl**, com `19E6220` mapeando vertex buffer dinâmico 2D/NDC e `1A4A850` serializando chamadas DX11 com spinlock/CS global `1425052C8`/`1425052A0`, **30% incl**).
- **Causa da trava de ~39% na T0:** ao fim do frame, `19E6BB0` → `1A05200` (`"endHL"`) → `19D6520` → `19D66C0` chama `sub_1419D80F0(a1, a2, 0x10000)`, exigindo que **todas as 65.536 entradas** do *ring buffer* sejam drenadas antes de resetar o alocador linear do buffer e liberar a T0.
- **Efeito ping-pong (0% sobreposição T0/Render):**
  - Fase 1 (~59% do frame): T0 executa simulação/preparação de cena enquanto a Render Thread **dorme** em `WaitForMultipleObjects`.
  - Fase 2 (~39–41% do frame): T0 faz **spin-wait ativo** em `sub_19D80F0` (inflando o uso aparente de CPU da T0 para 82% sem produzir trabalho útil) enquanto a Render Thread executa `19D5BF0` / DX11.
- **Hotspots seriais da T0 fora do ping-pong:**
  - `12DD800` → `12CBD30` → `12DD9B0` (~14,7%): streaming/preparação de células de terreno em quadtree 4×4 (controlado por orçamento de tempo em `qword_142576730`).
  - `15559D0` (~11,0%): varredura de arrays de objetos/proxies chamando `14F3200` e `18B9F30`.
  - `17EF9F0` (`"dmomt"`, ~27,6%): preparação de cena/terreno (já chama `40BC20` para lotes de jobs).

### Caminhos concretos abertos por este achado
1. **Quebrar o ping-pong T0 ↔ Render (`endHL` / `19D66C0` / `19D80F0`):** (Nota: ver Achado 7 — este ping-pong era artefato da tela de briefing 2D!).
2. **Autotest pesado real (3.000+ entidades em combate):** implementado em `tools/autotest_heavy/` (ver Achado 7).

## Achado 7 – Perfil REAL em combate 3D pesado (`a3perf_heavy.Altis`, 656 IA + 20 blindados)
Descoberta crítica sobre o autotest anterior: sem `briefing = 0;` em `description.ext`, `playMission` ficava **pausado na tela de briefing/mapa 2D**, explicando o perfil de 32 FPS com `sub_19D80F0` (39%), `19E6220` (2D UI) e `18162E0` (controles de mapa).

Com `briefing = 0;` e confirmação de `time > 3` (`A3PERF_HEAVY_LIVE`), o jogo rodou em **combate 3D real a 4,0 FPS (250 ms/frame)**:
- **`sub_19D80F0` (`endHL` ping-pong) sumiu (0%).**
- **Gargalo #1 na T0 (`TID 17652`, 57,4% CPU, 8.877 amostras):**
  - **`JobManagerWait` (`0x40A320`) = 43,45% incl** (~108 ms/frame!) → **`sub_4063E0` = 39,54% incl** (`WaitOnAddress` infinito após `PopJob` retornar 0) → **`WaitCounter` = 34,83% incl** → **`ntdll.dll` = 28,49% excl**.
  - **Enquanto isso, os 11 workers (`TID 23176` 10,2%, `TID 17376` 9,8%, `TID 17680` 9,0%) passam 93,7%–94,2% dormindo em `sub_40A020` (`ntdll.dll`)!**
  - Ou seja: em combate pesado, a T0 dorme ~43% do frame esperando jobs em `JobManagerWait` sem nenhum job na fila para roubar, enquanto 10 dos 11 workers também dormem — sintoma clássico de **stragglers (jobs monolíticos não fatiados)** ou **cadeias seriais de jobs curtos**.
- **Gargalos seriais restantes na T0 (~57% do frame):**
  - **`sub_15E140` = 8,51% excl** (~21 ms/frame numa única função folha!): varredura/compactação O(N²) da matriz de pares/sensores de alvos (`a3+24`, linhas de 88 B, células de 76 B, chamando `sub_14015F420`).
  - **`sub_14E4070` = 3,33% excl** (dentro de `sub_14F7850` = **19,93% incl**): raycast / linha de visada (LOS) pelas células do terreno para sensores de IA.
  - **`sub_13E5AF0` = 20,85% incl** (chamada por `sub_13E2F10`, 59,89% incl): laços de simulação de mundo/entidades.
- **Em medição (Frida `probe_heavy_wait.js`):** capturando por caller exato quem bloqueia a T0 em `JobManagerWait` e qual job (`ExecJob` vtable/fn) roda nos workers enquanto a T0 dorme em `sub_4063E0`.

## Achado 8 – Os 2 gargalos reais em combate pesado (Frida `probe_heavy_wait.js` + Hex-Rays `re_out/gold/`)
Medição dinâmica por caller de `JobManagerWait` (`0x40A320`) e `ExecJob` (`0x406D10`) em `a3perf_heavy.Altis` (combate 3D ativo, 656 IA + 20 blindados) + descompilação de `162F70.c`, `15C5D0.c`, `15EC40.c`, `15FE40.c`, `404580.c`, `13E2F10.c`:

### Gargalo #1 — Bug de 181.256 micro-jobs por frame em `jobVisPar` (`0x162F70` → `0x15C5D0` → `0x15FE40` → `0x15EC40`)
- Em 7 frames, `0x16319d` (`SensorList::Update`, `162F70.c`) submeteu **1.268.797 jobs individuais** (`0x15FE40`) = **~181.256 jobs POR FRAME**.
- Em `15C5D0.c` (`ParallelFor("jobVisPar")`):
  - Aloca `32 * N` bytes (~5,8 MB/frame para 181k pares), executa **181.256 `_InterlockedExchange`**, inicializa **181.256 jobs separados** (1 índice por job) via `0x4077A0` e submete todos ao `GJobManager`.
- Em `15EC40.c` (corpo de cada job): testa `if (QPC() <= deadline)` e faz **1 único raycast** (`0x163F50`). Quando o orçamento de tempo (~2 ms) expira após algumas centenas de pares, os outros **~180.800 jobs continuam sendo alocados, enfileirados, desenfileirados pelos 12 threads e sinalizados (`0x409800`) para não fazer NADA** — e no frame seguinte voltam todos para a fila!
- Além disso, antes de submeter `jobVisPar`, `162F70.c` linha 67 varre todos os 181k pares **serialmente na T0** em `sub_14015E140` (**8,51% exclusivo da T0 = ~21 ms/frame**).
- **Correção cirúrgica (alto impacto, baixo risco):** hook em `0x15C5D0` (ou `0x162F70`) trocando os 181k micro-jobs por **N chunks (ex.: 48–64 jobs)** no próprio `GJobManager` onde cada worker itera uma fatia de índices e dá `break` imediato ao estourar `deadline` (zero jobs mortos, alocação cai de 5,8 MB para ~2 KB, 2.800× menos overhead de scheduler).

### Gargalo #2 — Job monolítico `"uSens"` travando T0 por 54,4 ms/frame (`0x13E3F91` → `0x404580`)
- Em `13E2F10.c` linhas 899–902, a T0 submete **1 único job** (`"uSens"`, wrapper `0x404580`, que chama `World::UpdateSensors 0x13C73D0`) e imediatamente trava em `JobManagerWait` (`0x13E3F91`) por **54,41 ms/frame (máx 81,63 ms)**.
- O job `"uSens"` roda inteiro em **1 único worker** (máx **82,58 ms** em `ExecJob`), enquanto a T0 dorme em `sub_4063E0` (`SLEEP_4063E0`: ~60 ms/frame) e os outros **10 workers dormem 94% do tempo**.
- **Correção cirúrgica:** paralelizar o laço interno de `WorldUpdateSens` (`0x13C73D0`) em **fases seguras nos próprios workers `enfWorkShort`** via `GJobManager` (usando o protocolo nativo de `40BC20.c` / `15C5D0.c`, dentro do contexto/FastAlloc legítimo dos workers), eliminando o straggler de 54–82 ms e ocupando todos os 12 threads.

## Resultado Marco `v0.9.7` (13/12/2026) — Hook `jobVisPar` Chunking (`+0x15C5D0` / `+0x15EC40`)
- **Build:** 61/61 alvos compilados sem erro (`--clean-first`), **10/10 CTests PASS**, empacotada em `builds\v0.9.7\`.
- **Benchmark A/B automático (`tools\autotest_heavy_ab.ps1`, `a3perf_heavy.Altis`, 434 unidades + 12 blindados em combate 3D ativo com `-noPause` e `briefing=0`):**
  - **Estabilidade:** 0 `[ERR]`, 0 `[WRN]`, 0 crash.
  - **`VisParChunk` comprovado no log (`a3perf_25068.log`):** reduziu picos de **43.759 / 25.517 micro-jobs por frame → 96 chunks**, executando ~900–2.165 pares/frame com ~3.800 early-breaks no deadline.
  - **FPS em combate ativo (`t ≥ 43s`, choque dos exércitos):**
    - Vanilla (A): **8,4 FPS** médio (`fpsMin` médio **6,4**; queda até **6 FPS / min 5** no pico).
    - `v0.9.7` (B): **10,5 FPS** médio (**+25,0% FPS**), `fpsMin` médio **8,8** (**+37,5%**; manteve **10–11 FPS / min 9–10** no pico, **+67% FPS / +80% fpsMin** no pior ponto).
  - **O que sobrou no frame de ~99 ms em `v0.9.7` (`[FrameBudget]`):**
    - `JobWait = 33–41 ms` (dos quais **`uSens = 23–30 ms`** — alvo do Marco `v0.9.8`!).
    - `Other = 53–62 ms` (laços seriais na T0: `13E5AF0`, `14F7850`/`14E4070` LOS, `15E140`, `UpdateEntities`).
    - `Scripts = 1,0 ms`, `SceneDraw = 2,6–3,6 ms`, `CPU12T = 26,3%` (ainda há ~74% da CPU livre nos 11 workers!).

## Achado 9 – Breakdown exato em ms/frame da `v0.9.7` em pico de combate (`probe_v098_plan.js`, 223 frames, 112,1 ms/frame)
Com `v0.9.7` injetada (`jobVisPar` já reduzido para **4,07 ms** e `15E140` para **0,56 ms**!), os **111,62 ms** dentro de `World::Simulate` (`0x13E2F10`) se dividem assim:
1. **`sub_1413E5AF0` (`World::SimulateEntities`):** **`48,39 ms/frame` (máx `129,06 ms` — 43,2% do frame inteiro!)**, 100% serial na T0.
   - Em `13E5AF0.c` linhas 227–466: quando o FPS cai abaixo de 40 (`dt > 0,025 s`), entra em **espiral da morte** executando o laço serial das **8 listas de entidades** (`sub_1410F89D0` + `sub_1413E8A60`) em sub-passos de 25 ms (a 9 FPS = **4× por frame**), além de `sub_1413EBCF0` (linhas 477–518) e `"mtVehS"` (linha 214).
2. **`WorldUpdateSens` (`0x13C73D0`):** **`25,47 ms/frame` (máx `56,54 ms` — 22,7% do frame)**.
   - Descompilação de `4038A0.c` / `402EF0.c` confirma que `WorldUpdateSens` já usa `FiberJobGroup` (`0x4038A0`, `22,18 ms/frame` em 3.645 chamadas globais) para disparar `AiBrain::UpdateSensors`, mas sofre da mesma espiral `v84 = round(dt * 5.0)` e de contenção/barreira.
3. **Demais blocos medidos:** `T0_LOS_14F7850` = **4,95 ms** (1.793 raycasts/frame), `T0_VisList_162F70` = **4,07 ms** (já otimizado pela `v0.9.7`), `T0_VisCompact_15E140` = **0,56 ms**, `PostSimEntities` = **0,37 ms**, `SimAI` = **0,04 ms**.

### Próximo passo (pré-requisito da `v0.9.8`)
Fazer o breakdown fino de `sub_1413E5AF0` (`48,39 ms/frame` → medir `"mtVehS"` vs laço `dt > 0,025` `sub_1410F89D0` vs `sub_1413EBCF0` vs `sub_1413E8A60`) e confirmar se os laços de entidades podem ser paralelizados nos 11 workers `enfWorkShort` nativos + limitar a espiral de sub-passos `dt > 0,025`.

## Achado 10 – Breakdown fino de `sub_1413E5AF0` (`probe_13e5af0.js`, 267 frames, 93,6 ms/frame) + RE de `13EBE20.c`
- **`TOTAL_13E5AF0` = `36,34 ms/frame` (máx `94,00 ms`):**
  - **`sub_1413EBE20` (`World::SimulateEntities` tiers 0–3) = `22,08 ms/frame` (61% de `13E5AF0`), chamada `4,1×/frame`!**
  - **`sub_1413E8A60` = `3,15 ms/frame` (`5,1×/frame`)**, **`sub_1413EBCF0` = `2,80 ms/frame` (`3,0×/frame`)**, **`sub_1410F89D0` (8 listas) ≈ `7,5 ms/frame` (`3,1×/frame`)**, `"mtVehS"` = `0,65 ms`, `SimEntParallel` = `0,94 ms`, `SceneDraw` = `2,82 ms`.
- **Causa raiz comprovada em `13EBE20.c` + `13E5AF0.c`:**
  1. **Espiral da morte de sub-passos `dt > 0,025 s` (40 Hz):** quando o FPS cai abaixo de 40, `13E5AF0` repete `13EBE20` + 8 listas `1410F89D0` + `13E8A60` em sub-passos de 25 ms (`4,1×/frame` a 10 FPS; até `10×/frame` a 4 FPS), multiplicando o custo serial na T0.
  2. **Simulação serial dos 4 tiers (`13EBE20.c`):** chama `sub_14138A8A0` serialmente na T0 para os 4 arrays (`a1+7448`, `7648`, `7848`, `8048`) enquanto os 11 workers dormem.

### Plano proposto para `v0.9.8` e `v0.9.9`
- **Marco `v0.9.8` (quebra da espiral da morte + controle de sub-passos, baixo risco, ganho imediato de ~18–25 ms/frame):**
  - Hook em `sub_1413E5AF0` (`+0x13E5AF0`, 154245) e `WorldUpdateSens` (`+0x13C73D0`): quando `avg_frame_ms > 25 ms` (FPS < 40), limitar o `dt` efetivo de sub-stepping para **no máximo 1–2 sub-passos por frame** (em vez de 4–10×) e impedir que `WorldUpdateSens` rode `v84 >= 2` vezes no mesmo frame — quebrando a espiral positiva que derruba o FPS em combate pesado.
- **Marco `v0.9.9` (escala multi-core real para 100% CPU):**
  - Descompilar `sub_14138A8A0` e `sub_1410F8420` (corpo de `13EBE20`) para paralelizar os 4 tiers de simulação de entidades nos **11 workers `enfWorkShort` nativos** via `GJobManager`.

## Resultado Marco `v0.9.8` (13/12/2026) — Patch `SimSubstep` Adaptativo (`+0x13E5E28` / `+0x13E5E45`) + Clamp `dt` em `WorldUpdateSens`
- **Build:** 61/61 alvos compilados sem erro (`--clean-first`, 56s), **10/10 CTests PASS**, empacotada em `builds\v0.9.8\`.
- **Benchmark A/B automático (`tools\autotest_heavy_ab.ps1`, `a3perf_heavy.Altis`, 434 unidades + 12 blindados em combate 3D):**
  - **Estabilidade:** 0 `[ERR]`, 0 `[WRN]`, 0 crash; `SimSubstep` alternou dinamicamente `0,025s → 0,050s → 0,075s` sem slow-motion.
  - **FPS geral (8 ticks, `t=14..89s`):**
    - A (Vanilla): **`9,50 FPS`** médio (`fpsMin` **`7,38`**), `CPU12T = 23,5%`.
    - B (`v0.9.8`): **`11,00 FPS`** médio (**`+1,50 FPS` / `+15,8%`**), `fpsMin` **`8,75`** (**`+18,6%`**), `CPU12T = 23,4%`.
    - Destaque em `t=14..56s`: `10→19`, `8→12`, `9→12`, `9→10` FPS.
  - **Diagnóstico honesto (por que ainda não é 100% CPU):** no pico extremo (`t=77–89s`), `Total=136–159 ms` com `JobWait=59–72 ms (uSens=45–56 ms)` e `Other=72–89 ms`, e **`CPU12T` segue em `23,4%`** (76% da CPU ociosa). Reduzir overhead na T0 não basta para chegar a 60 FPS / 100% CPU — o próximo salto exige **paralelizar de verdade os laços pesados (`13EBE20` / `sub_14138A8A0` e `uSens`) nos 11 workers `enfWorkShort` nativos** (`v0.9.9`).

## Achado 11 – A "Chave de Ouro" do Multi-Core (`re_out/v099/`: `4039E0.c` + `138C700.c`)
Duas descobertas decisivas na descompilação da `v0.9.9`:

1. **Por que `uSens` leva 45–56 ms e a CPU trava em 23% (`4039E0.c`):**
   - `qword_14254EA58` (`sub_140402570` / `0x4038A0` / `0x402EF0` → `sub_1404039E0`) **NÃO é multi-thread**: é um laço **100% single-threaded de fibers cooperativos (`SwitchToFiber(*v5)`)** que executa todas as 434 unidades de `AiBrain::UpdateSensors` uma por uma **no único worker que pegou o job `"uSens"`**, enquanto a T0 dorme em `JobManagerWait` e os outros 10 workers dormem 94% do tempo.
2. **Primitiva nativa de `ParallelFor` 12-thread do próprio motor (`sub_14138C700`, `138C700.c`):**
   - Usada pelo próprio motor em `"mtVehS"` (`13E5AF0.c` linha 220):
     `uint64_t __fastcall sub_14138C700(Rv4PtrSpan* span, Rv4Functor* functor)` (RVA `0x0138C700`, assinatura 16 B: `48 89 54 24 10 55 53 56 57 41 54 41 55 41 56 41`).
   - Divide qualquer array `void**` em `4 × GetWorkerCount()` (48 chunks) e executa `functor->vtbl->invoke(functor, &elem, &worker_idx)` em **todos os 12 `enfWorkShort` workers nativos** (com TLS, Fibers e `FastAlloc` 100% legítimos!), aguardando na barreira `JobManagerWait` antes de retornar.
   - Contorna definitivamente todas as causas de crash do antigo `EXP-1` (sem threads customizadas, sem structs manuais do `GJobManager`, sem tocar no singleton `0x14254EA80`).

### Arquitetura Marco `v0.9.9`
- **Alvo #1 (`uSens` → 12 threads nativos via `0x138C700`):** substituir o laço single-threaded de `SwitchToFiber` em `WorldUpdateSens` (`45–56 ms` em 1 thread) por despacho direto da fila capturada de `AiBrain*` em `sub_14138C700`, com `g_sensor_insert_mu` nos inserts `0x7CDFA0` / `0x7C74B0` + *circuit-breaker* SEH + respeitando `bench_bypass` para A/B limpo.
- **Alvo #2 (seguinte, `v0.9.10`):** aplicar a mesma primitiva `sub_14138C700` em `sub_14138A8A0` (`13EBE20`, simulação dos 4 tiers de entidades, `22 ms/frame` na T0).

## Resultado Marco `v0.9.9` (13/12/2026) — MARCO HISTÓRICO: `uSens` em 12 Threads Nativos (`0x138C700`)
- **Build:** 61/61 alvos compilados sem erro (`--clean-first`), **10/10 CTests PASS**, empacotada em `builds\v0.9.9\`.
- **Benchmark A/B automático (`tools\autotest_heavy_ab.ps1`, `a3perf_heavy.Altis`, 434 unidades + 12 blindados em combate 3D):**
  - **Estabilidade:** **0 `[ERR]`, 0 crash** (apenas 1 `[WRN]` de fault isolado em `+0x163A471` absorvido pelo SEH em ~1.200 frames).
  - **Prova de 12/12 threads reais no log (`a3perf_14116.log`):**
    `[UsensNative12T] v0.9.9 uSens Native 12T (0x138C700): calls=1..640+ units=84 workers_ativos=12 (mask=0x0FFF) faults=0`
  - **Comparativo A/B:**
    - A (Vanilla): **`12,00 FPS`** médio (`fpsMin 10,40`), **`CPU12T = 27,6%`**.
    - B (`v0.9.9`): **`15,11 FPS`** médio (**`+3,11 FPS` / `+25,9%`**), `fpsMin` **`13,00`** (**`+25,0%`**), **`CPU12T = 43,6%` (+58% mais poder de CPU usado de verdade!)**.
  - **`[FrameBudget]` no pico:** `uSens` caiu pela metade (`45–56 ms` → **`21–25 ms`** processando todas as unidades em 12T) e `Other` caiu para **`35–50 ms`**.
- **Próximo (`v0.9.10`):** aplicar a mesma primitiva nativa `sub_14138C700` (12T) em `sub_14138A8A0` (`13EBE20`, simulação dos 4 tiers de entidades na T0) para empurrar `CPU12T` de **43,6% → 65–85%+**.

## Resultado Marco `v0.9.10` (13/12/2026) — ROLLBACK (`SimEnt12T` em `0x138A8A0` deu deadlock)
- `hooked_sim_ent_tier_loop` (`0x138A8A0` → `0x10F8390` `Entity::Simulate` vtable+3000 via `0x138C700`) compilou e passou 10/10 CTests, mas **travou em deadlock** no primeiro despacho paralelo no autotest A/B (`FrameBudget` congelou em `52,25ms`, `ticks=0`, `CPU12T=8%`, sem crash).
- Causa: `Entity::Simulate` (`vtable+3000`) adquire locks globais não-reentrantes (PhysX/cena/som) incompatíveis com execução concorrente direta em 12 workers.
- **Ação (regra de gate):** `SimEnt12T` desligado (rollback); **`v0.9.9` (`builds\v0.9.9\`)** permanece como a build validada de maior ganho (`+25,9% FPS`, `+25,0% fpsMin`, `CPU12T 27,6% → 43,6%`, `12/12 workers ativos`, 0 crash, 0 `[ERR]`).

## Achado 12 – Perfil Multi-Thread da `v0.9.9` em pico de combate + RE de `7CDFA0.c` / `7C74B0.c`
Amostragem externa sobre `v0.9.9` (`thr_auto_v099.ps1`, 89,3 ms/frame):
- **Thread 0 (`80,1% CPU`):** `JobManagerWait` = **60,30% incl** (`4063E0` = 50,93%, `ntdll.dll` = 45,00% excl), `13E5AF0` caiu para **18,10% incl**, `a3perf_x64.dll` custa apenas **0,09%**.
- **4 threads `enfWorkLong` (`sub_40C230`, pathfinding IA `1654BB0`/`1650030`):** já escalaram para **32–35% CPU cada** (antes eram 2–10%).
- **Contenção encontrada em `uSens` (`21–25 ms`):** `7CDFA0.c` (`SensorInsertA`) e `7C74B0.c` (`SensorInsertB`) operam **apenas sobre `a1` (`TargetList` por unidade/grupo)**, sem escrita em singleton global. Nosso `g_sensor_insert_mu` era **1 único mutex global** serializando os 12 workers!
- **Plano Marco `v0.9.11`:**
  1. Trocar `g_sensor_insert_mu` por **64 shards alinhados em cache-line (`alignas(64) std::mutex[64]`, indexados por `(a1 >> 6) & 63`)** — elimina contenção entre os 12 workers em `uSens` com risco zero.
  2. Adicionar split de telemetria (`serial_plan_ms` vs `parallel_12t_ms`) em `UsensNative12T` para medir exatamente quanto dos `21–25 ms` é sensores 12T vs planning serial na `WorldUpdateSens`.

## Resultado Marco `v0.9.11` (13/12/2026) — 64-Shard Striped Mutex + Split `serial_plan` vs `par12t`
- **Build:** 61/61 alvos compilados sem erro (`--clean-first`), **10/10 CTests PASS**, empacotada em `builds\v0.9.11\`.
- **Benchmark A/B automático (`tools\autotest_heavy_ab.ps1`, `a3perf_heavy.Altis`, 434 unidades + 12 blindados em combate 3D; log `a3perf_13600.log`):**
  - **Estabilidade impecável:** **0 `[ERR]`, 0 `[WRN]`, 0 crash, `faults=0` em TODAS as 1.320 chamadas** (o 64-shard zerou até o 1 fault isolado da `v0.9.9`!).
  - **Uso real de 12/12 threads:** `workers=12 (mask=0x0FFF)` em 100% dos 1.320 frames; **`CPU12T` do processo saltou de `26,9%` → `44,7%` (+66% mais poder de CPU usado!)**, com pico de sistema `CPU=77,6% (T0=91% T2=91% T6=66% T8=77%)`.
  - **FPS A/B:** A (Vanilla) **`13,22 FPS`** (`fpsMin 11,33`) vs B (`v0.9.11`) **`12,30 FPS`** (`fpsMin 10,70`) = **`-0,92 FPS (-7,0%)`**.
- **Descoberta crítica do split `serial_plan` vs `par12t` (causa raiz exata):**
  - `serial_plan = 0,35–0,61 ms` (praticamente zero!).
  - **`par12t = 14–27 ms`** (subindo de `4,53 ms` no início para **`25,4–27,0 ms`** no pico de combate!).
  - **Por que perdeu 0,92 FPS mesmo usando +66% CPU em 12 threads:** o motor Vanilla corta `0x13B1E40` com teto de **`7,0 ms`** em 1 thread (pulando a maioria das 84 unidades no pico). Já a `v0.9.11` removeu o teto para capturar todas as 84 unidades e **não colocou deadline dentro de `UsensNativeFunctor::invoke`**, executando **~300 thread-ms de sensores/raycasts por frame** (40× mais trabalho de IA que o Vanilla = 26 ms de parede em 12T!).
  - Além disso, no pico (`Total=107,61 ms`), `JobWait=46,45 ms` com `uSens=27,99 ms` revela **`~18,46 ms` de `JobWait` fora de `uSens`**, mais **`Other=55,90 ms`** na T0.

## Resultado Marco `v0.9.12` (13/12/2026) — Deadline de Parede 12T + Rotação Round-Robin em `uSens`
- **Build:** 61/61 alvos compilados sem erro (`--clean-first`, 1m07s), **10/10 CTests PASS (100%)**, empacotada em `builds\v0.9.12\`.
- **Benchmark A/B automático (`tools\autotest_heavy_ab.ps1`, `a3perf_heavy.Altis`, 434 unidades + 12 blindados em combate 3D; log `a3perf_16864.log`):**
  - **Estabilidade impecável:** **0 `[ERR]`, 0 `[WRN]`, 0 crash, `faults=0` em TODAS as 1.280 chamadas**, `workers=12 (mask=0x0FFF)` em 100% dos frames.
  - **Comparativo A/B:**
    - A (Vanilla): **`10,38 FPS`** médio (`fpsMin 8,38`), **`CPU12T = 24,9%`**.
    - B (`v0.9.12`): **`12,40 FPS`** médio (**`+2,02 FPS` / `+19,5%`**), `fpsMin` **`10,40`** (**`+24,1%`**), **`CPU12T = 37,0%` (`+48,6%` CPU usada)**.
  - **Efeito do deadline (`3,5 ms`) + round-robin em `[UsensNative12T]`:**
    - `uSens` caiu de **`28,19 ms` (`v0.9.11`) → `13,97–17,50 ms`**; `JobWait` total caiu de **`46,45 ms` → `27,10–30,27 ms`**.
    - Em cada frame, `ran = 40–49/84`, `skip = 35–43` (100% das 84 unidades cobertas a cada ~2 frames via round-robin justo), `serial_plan = 0,39–0,54 ms`.
  - **Nova descoberta (stragglers em `uSens`):** mesmo com `deadline = 3,5 ms`, `par12t` ainda dá `13,8–17,4 ms` porque **1–3 unidades pesadíssimas** iniciadas antes de `t = 3,5 ms` levam **10–13 ms sozinhas**! Agendar por **LPT (Longest-Processing-Time-First)** iniciando as unidades mais caras em `t = 0,0 ms` em paralelo reduzirá esse tail latency.
- **RE de `enfWorkLong` (`re_out/v0913/`: `40C230.c`, `40B490.c`, `1654BB0.c`, `10F89D0.c`):**
  - `sub_14040C230` (criada por `sub_14040B490`, `"Job#%d"`) é um pool de background assíncrono com `CRITICAL_SECTION` para pathfinding A* incremental (`sub_141654BB0`) — **não bloqueia a Thread 0**.
  - **Onde está o tempo de frame agora na `v0.9.12` (`Total = 86,57 ms`):**
    1. **`Other = 48,5–60,4 ms` (~60–65% do frame na T0!)**
    2. **`uSens = 14,6–17,5 ms`** (stragglers de 10–13 ms dentro de 1–3 unidades)
    3. **`JobWait` fora de `uSens` = `12,5–15,8 ms`**
## Achado 13 – Profiling da `v0.9.12` (`thr_sampler_heavy.py` + `probe_heavy_wait.py`) + RE de `15250F0.c` e `13B1E40.c`
Medição sobre `v0.9.12` injetada em combate 3D ativo (`a3perf_heavy.Altis`, `a3perf_x64.dll = 0,06%` da T0):
1. **Causa raiz exata dos stragglers de 15–39 ms em `uSens` (`13B1E40.c`, 9 linhas!):**
   - `sub_1413B1E40(a1)` apenas calcula `budget = 0.007f - (1.0f - *(float*)(a1+24)) * elapsed(*(a1+16))` e chama **`sub_1415B24E0(*(void**)(a1+8), budget)`** (`+0x15B24E0`).
   - Como no nosso `UsensNativeFunctor` chamávamos `0x13B1E40` no início do frame (`elapsed ≈ 0`), **cada unidade recebia `7,0 ms` inteiros** (estourando até **`39,29 ms`** no pior straggler `0x13B0400`, que dominava `5.562,7 ms` de `STRAGGLERS` enquanto a T0 dormia!).
   - **Solução cirúrgica (`v0.9.13`):** chamar **`sub_1415B24E0(*(void**)(a1+8), remaining_sec)`** diretamente com o tempo real restante até o `deadline_qpc` (`clamp` `0,5–2,0 ms` por unidade) + **LPT (*Longest-Processing-Time-First*)** para iniciar as unidades mais pesadas em `t = 0,0 ms`. Expectativa: matar o straggler de 39 ms e derrubar `uSens` de **`14–25 ms` → `~4–5 ms`** (recuperando **~10–15 ms/frame**).
2. **Novo gargalo #1 em `JobManagerWait` revelado (`0x1525135` → `15250F0.c`):**
   - **`0x1525135`: `36,7 ms/frame`** (`10×/frame`, `3.706,5 ms` em 101 frames) — despacha **2.181 micro-jobs/frame (`0x404510`, `37,96 s` de CPU em 15s = ~2,5 cores ativos)** e espera em `JobManagerWait(v3 + 24672)`. A T0 participa executando ~10% desses jobs (`17.662` chamadas), mas paga 10 barreiras/frame e 220k alocações/releases de job (`0x404A70`). Alvo futuro (`v0.9.14`).
   - Outros callers de `JobManagerWait`: `0x7B0284` (`8,7 ms/frame`), `0x40A0B6` (`6,8 ms/frame`), `0x138CD4F` (`4,3 ms/frame`), `0x16319D` (`3,7 ms/frame`), `0x191A89D` (`3,1 ms/frame`).
3. **Hotspots de `Other` na T0 (`FPS = 18,2`, `54,9 ms`, 7.725 amostras):**
   - `sub_15E140` = **`3,34% excl`** (função folha #1 da T0: varredura serial O(N²) da matriz de sensores).
   - `sub_14DA270` (`22,68% incl`) / `sub_14F7850` (`22,63% incl`) / `sub_14E4070` (`1,54% excl`): raycasts/LOS de terreno.
   - `sub_13E5AF0` = `19,29% incl` (simulação de entidades).

## Resultado Marco `v0.9.13` (13/12/2026) — ROLLBACK (`0x15B24E0` era função errada para `g_active.aibrain`)
- **Causa:** `g_orig_aibrain_hook` está em `g_active.aibrain` (`AiBrain::UpdateSensors(void* brain)`), **não** no wrapper `0x13B1E40`. Ao ler `*(unit + 8)` e chamar `0x15B24E0`, o SEH absorveu AV em `+0x15B251B` nas 84 unidades (`ERR=1`, `WRN=1`, **0 crash**), e o circuit-breaker desligou o EXP-1 voltando para sequencial (ainda assim A/B deu `11,33 → 13,44 FPS` só com `v0.9.7`+`v0.9.8`, mas `CPU12T` ficou em `26,2%`!).
- **Ação (regra de gate):** **rollback imediato** da chamada `0x15B24E0` em `src/dll/rv4_engine_hooks.cpp`. **`builds\v0.9.12\`** permanece como a build validada atual (`+19,5% FPS`, `+24,1% fpsMin`, `CPU12T 24,9% → 37,0%`, `0 ERR`, `0 WRN`, `0 crash`, `0 faults`).
- **Próximo passo (RE antes de compilar `v0.9.14`):**
  1. Descompilar `sub_14153CD80` (chamada por `0x15250F0`, geradora dos **2.181 micro-jobs/frame `0x404510` = `36,7 ms/frame`** em `JobManagerWait`!) para verificar se podemos aplicar *chunking* como em `jobVisPar`.
  2. Descompilar o `g_active.aibrain` real (`rv4_v245::kRvaAiBrainUpdateSensors`) para ver por que 1 unidade leva até `39 ms` e se tem budget/loop interno seguro.

---
**Estado ao pausar (13/12/2026):** desenvolvimento pausado a pedido do usuário. Build validada atual: **`builds\v0.9.12\`** (`+19,5% FPS`, `+24,1% fpsMin`, `CPU12T 24,9% → 37,0%`, `12/12 workers`, `0 faults` em 1.280 frames, 0 crash, 0 `[ERR]`, 0 `[WRN]`). Ao retomar: iniciar direto pela descompilação IDA de `sub_14153CD80` e `g_active.aibrain` para o **Marco `v0.9.14`**.

## Etapa 1 da retomada — IDA, build 154245 (13/12/2026)

O IDA 9.3 com Hex-Rays exportou os dois alvos e seu contexto a partir de uma cópia da base `scratch/re245/arma3_154245.i64`. Os pseudocódigos desta consulta estão em `%TEMP%/arma3-analysis-acf59f60-8adc-4e35-8530-e39658e766ee/`, nos arquivos `0x15250f0.txt`, `0x153cd80.txt` e `0x15b24e0.txt`. A análise foi estática, sem compilação ou execução do jogo.

- **Agrupamento de jobs.** O chamador `0x15250F0` usa uma flag para executar a sequência uma vez por objeto e depois segue para outra função. Em `0x153CD80`, o laço explícito percorre ponteiros, zera cada entrada e faz chamadas virtuais antes de limpar a coleção. A função também entrega duas coleções a auxiliares em fases distintas e reinicia um contador por operação atômica. O corpo não evidencia um despacho independente por iteração do laço. Os 2.181 jobs e 36,7 ms do registro histórico não podem ser atribuídos diretamente a ele pela descompilação. Agrupar o laço ou remover barreiras exige primeiro associar submissões, dependências e esperas às mesmas fases em uma captura.
- **Sensores.** Na tabela 154245, `rv4_v245::kRvaAiBrainUpdSens` vale `0x15B24E0` e alimenta `g_active.aibrain`. A tentativa v0.9.13 passou um argumento derivado e registrou falha. O endereço por si só não estabelece que esse argumento obedece ao contrato. O corpo tem várias passagens condicionais por coleções de tamanho variável, incluindo percursos de referências e registros de 56 bytes, com chamadas indiretas e alterações de estado. Não se identificou ponto de interrupção com retomada comprovada. A duração de 39 ms permanece uma observação histórica sem atribuição a um laço específico.
- **Decisão.** Manter o comportamento da build validada. Para avaliar LPT, medir a distribuição de duração por unidade, a estabilidade dessa duração entre frames, as unidades atendidas e o intervalo entre atendimentos sob o mesmo orçamento. O máximo agregado não mede previsibilidade individual. Esta etapa não produziu medição de FPS, custo exclusivo ou ganho de versão.

## Validação de telemetria e primeiro par local da candidata (13/12/2026)

Sem modificar a instalação do jogo ou perfis existentes, o script `tools/test_heavy_vanilla.ps1` carregou a missão sintética instalada com addon local de telemetria e perfil isolado. Na janela real `14:58:50.3237241–14:59:50.3355978 -03:00`, coletou 670 frames, p95 118 ms, cobertura 98,12%, seis ticks e 434 unidades constantes; nenhum crash. Artefato: `builds/validation/vanilla_20261213_145750_833/result.json`. A missão instrumentada por caminho absoluto e depois por pasta Missions de mod não carregou (timeout sem LIVE); os diretórios originais foram preservados. O addon contorna a necessidade de substituir a missão instalada. PresentMon foi inviável neste token por acesso negado à sessão ETW.

O primeiro par via `tools/autotest_heavy_local_mod_ab.ps1` usou CBA e o mesmo addon de telemetria em ambos os lados, perfis isolados e a candidata copiada para staging apenas em B. Artefatos preservados em `builds/validation/local_mod_ab_20261213_150020_714_27372/`:

- A/controle PID 7944 completou a janela de 60 s, com p95 116 ms, cobertura 98,67% e 60 threads com leitura de CPU; sem crash.
- B/v0.9.14 PID 6064 carregou por Intercept e produziu `UsensNative12T` (workers 12, mask `0x0FFF`, primeira chamada faults 0). Às **15:03:15**, antes de LIVE e da janela, encerrou com **`0xC0000005 ACCESS_VIOLATION`**, exit `-1073741819`. O RPT aponta `tbb4malloc_bi_x64.dll`, endereço `8000BE6C`, seção/offset `01:0000AE6C`; bytes da instrução: `49 8B 49 08 48 8B C1 48 C1 E8 20 41 84 C2 74 15`. O módulo da falha não demonstra por si só a origem da corrupção.
- `pair.json` tem `DllLog=null` porque o runner só vincula o log após readiness completa. O log existe em `candidate/@a3perf/intercept/logs/a3perf_6064.log` e comprova a carga inicial. DLL SHA256 `5CD37C3DB759431E1C57D4E2956C4A90AA0D06A0282FE0A364CA75E6B7C685E2`.
- Hash SHA256 do `init.sqf` instalado permaneceu `450679D8D9B4C74710480E992C4E4733FCDE0CE70F39FA65A3F89712F98DBB0A` antes e depois.

**Decisão:** gate reprovado, sem ganho A/B calculável e sem promoção da candidata. Não repetir v0.9.14. Um controle v0.9.12 no mesmo modo `-mod`, com CBA e telemetria em perfil isolado, foi iniciado para distinguir efeito de versão e modo de carga. O diretório contém logs parciais, mas não tem RPT, `pair.json` ou janela de medição verificável, portanto não conta como controle concluído. Nenhuma causa específica deve ser atribuída a LPT, ao allocator ou ao BattlEye sem evidência adicional.

### Atualização da pausa — hipótese sobre BattlEye e controle (13/12/2026)

O usuário levantou a hipótese de que BattlEye não teria sido desativado. O RPT da rodada B registra a linha de comando com `-useBE=0`, então o argumento esperado pelo projeto estava presente. Isso afasta uma simples omissão do parâmetro, mas não prova por si só qual estado do BattlEye estava ativo no processo. A busca no RPT não encontrou mensagem de inicialização do BattlEye. A falha continuou registrada em `tbb4malloc_bi_x64.dll`; esse módulo pode ser o ponto em que a corrupção apareceu, sem provar quem a causou. Portanto, BattlEye é hipótese a verificar, não causa confirmada.

Um diretório de controle v0.9.12 no mesmo modo local contém logs da DLL até 15:06:38, incluindo `UsensNative12T` com `faults=0`, mas não contém `pair.json`, resultado JSON ou RPT com janela verificável. No último levantamento não havia processo `arma3_x64.exe` ativo. Esse registro não conta como controle A/B concluído.

**Estado ao pausar:** não repetir a v0.9.14 inalterada. A v0.9.12 permanece a build recomendada. Ao retomar, verificar explicitamente o carregamento/estado do BattlEye, recuperar ou repetir o controle v0.9.12 com artefatos completos, então investigar a inicialização precoce do hook e possíveis acessos concorrentes à fila/histórico do escalonador. Preservar os artefatos existentes. Não começar as etapas 4–5 antes da etapa 3 passar seus gates.

## Achado 14 — Forense do minidump da `v0.9.14` (PID 6064, 13/12/2026) e causa raiz real do AV em `tbb4malloc_bi_x64.dll`

Análise direta de `builds/validation/local_mod_ab_20261213_150020_714_27372/B_CANDIDATE/profiles/arma3_x64_2026-12-13_15-02-44.mdmp` + controle `v0.9.12`:

1. **Controle `v0.9.12` localizado e completo:** o diretório `builds/validation/vanilla_20261213_150417_403/result.json` (PID `18512`) executou com `-mod="...;control_v0912_20261213_150417_258\@a3perf"` via Intercept + `-useBE=0` e **concluiu sem crash** (`Passed=true`, `Crash=false`, 1.236 frames, `p95=75.0 ms`, `AvgFps=21.67`, `Coverage=98.25%`, `a3perf_18512.log` com 2.280 chamadas `UsensNative12T` e `faults=0`). Isso descarta BattlEye e o carregamento via Intercept como causa do crash.
2. **Causa raiz comprovada no `.mdmp` (Data Race em estrutura global `[World+0x1838]` durante `UsensNative12T`):**
   - `tbb4malloc_bi_x64.dll+0xBE6C` (`isLargeObject`, chamado por `scalable_msize`/`MemSize` `+0xB199`) deu AV lendo `[r9+8]` com `rcx=0x0007FC000007FC00` (ponteiro não-canônico/corrompido) na thread **`enfWorkShort 5` (`TID=20316`)**.
   - **Três threads simultâneas** bateram na mesma função **`arma3_x64.exe+0x160050`** (chamada via **`0x13F17D6`** passando **`[r15+0x1838]`**):
     - `enfWorkShort 5` (`TID=20316`): `0x401DB9 → 0x402831 → 0x7CD3FB → 0x7CE9F8 → 0x7CE6B1 → 0x7CE40D → 0x7C98F6 → 0x7C9A4C → 0x7B85E0 → 0x7BED1D → 0x7AE8D8 → 0x13F17D6 → 0x160050 (+0x160187) → 0x1603F6 → 0x1612BA → 0x1699E3 → MemSize → isLargeObject` (**AV**).
     - `enfWorkShort 3` (`TID=29520`): mesma call chain, **também deu AV em `tbb4malloc_bi_x64.dll+0xBE6C`**.
     - `rvMain` (`TID=26816`): **também deu exceção em `arma3_x64.exe+0x160103`** dentro da mesma `0x160050` (via `0x13F17D6`).
     - `enfWorkShort 10` (`TID=5068`): executando `a3perf_x64.dll` + `NativeParallelFor` (`0x138CD4F`).
   - **Conclusão:** nossos 64-shard mutexes protegiam apenas `SensorInsertA/B` (`0x7CDFA0`/`0x7C74B0`), deixando desprotegida a mutação/realocação concorrente em `[World+0x1838]` via `0x13F17D6 → 0x160050` (bug latente em qualquer execução paralela 12T de `AiBrain::UpdateSensors`, também compatível com o fault isolado `+0x163A471` visto na `v0.9.9`).

## Resultado `v0.9.14-fix` (13/12/2026) — RWLock em `SensorList::UpdateVisibility` (`0x160050`) + Par #1 A/B (`+45,8% FPS`)

- **Disassembly de `0x160050` (`SensorList::UpdateVisibility`) e `0x13F1730`:**
  - `0x160050` possui dois slow-paths não thread-safe: `[from+0xC40] < 0` (realoca array `SensorList::rows` em `[sensor_list+0x18]`, stride `0x58`) e `[to+0x670] < 0` (chama `0x14015EEB0` para expandir colunas em todas as linhas).
  - No fast-path (`rowId >= 0 && colId >= 0`), apenas indexa `rows[rowId].cols[colId]` (stride `0x4C`).
- **Correção aplicada (`src/common/include/a3perf/rv4_controller.hpp`, `src/common/src/rv4_controller.cpp`, `src/dll/rv4_engine_hooks.cpp`, `tests/test_rv4_hooks.cpp`):**
  - Hook em `kRvaSensorVisQuery = 0x00160050u` (assinatura 16 B `48 8B C4 48 89 58 18 48 89 70 20 55 57 41 54 41` verificada em `verify_rv4_v245_image`): passthrough fora de `g_transplant_active`, `std::shared_lock<std::shared_mutex>` no fast-path (paralelismo 12T preservado) e `std::unique_lock` nos slow-paths de realocação (checagem protegida por SEH em `sensor_vis_needs_write_seh`).
  - Guarda atômica de reentrância `g_usens_in_flight` em `hooked_world_update_sensors`.
  - Compatibilidade PowerShell 5.1 corrigida em `tools/autotest_heavy_metrics.ps1`.
- **Build & CTest:** Release isolada (`build_v0914_fix`, `--clean-first`, 62/62 alvos OK), **9/9 CTests PASS (100%, 3,96 s)**, empacotada em `builds\v0.9.14-fix\` (DLL SHA-256 `3E5AD31F17C960D71CD7C9CDB897E930D6941FC332513D7FD88625D1BDEB48C5`).
- **Par #1 A/B — PASS (`builds/validation/local_mod_ab_20261213_162358_157_6564/pair.json`):**
  - **A_BASELINE (`PID 3952`):** `AvgFps = 12,00`, `AvgMinFps = 10,83`, `P95Ms = 127,0`, `Frames = 679`, `CpuPct = 26,7%`, `Coverage = 98,68%`, `Crash = False`.
  - **B_CANDIDATE (`v0.9.14-fix`, `PID 25804`):** **`AvgFps = 17,50` (`+5,50 FPS` / `+45,8%`)**, `AvgMinFps = 15,17`, **`P95Ms = 79,0` (`-48,0 ms` / `-37,8%`)**, `Frames = 1075`, **`CpuPct = 43,5%` (`+62,9%`)**, `Coverage = 98,47%`, `Crash = False`, `Err = 0`, `Wrn = 0`, `FaultLines = 0`, `UsensNative = 58` (2.280 chamadas, `workers=12 mask=0x0FFF`), `PrioritySubmits = 20`, `MaxUnitMs = 29,32`.
- **Par #2 (`builds/validation/local_mod_ab_20261213_163021_197_2564/`) — Falha de boot em ambos os lados:**
  - `A_BASELINE` (100% vanilla) crashou no boot (`16:30:50`, `0xC0000005` em `arma3_x64.exe+0x165420A`, pathfinding A* / `enfWorkLong`).
  - `B_CANDIDATE` (`PID 23048`) passou `calls=1` e crashou 2 s depois (`16:31:32`) em `enfWorkShort 3` (`TID 27416`) em `tbb4malloc_bi_x64.dll+0xB0A3` dentro da fiber `0x404580 → 0x13B1D30 → 0xB79D94 → ... → 0x16A3F6`, sem nenhuma thread dentro da `a3perf_x64.dll`. Monitorar recorrência nos próximos pares; se repetir, investigar `0x13B1D30`/`0x16A3F6`.
  - Retry (`local_mod_ab_20261213_163318_411_16436`) abortou por `Arma 3 ja esta em execucao` (runner não aguardou a escrita do `.mdmp` da rodada A antes de lançar B).
- **Status Gate 3:** **1/3 pares válidos concluídos**. Faltam corrigir a espera de processo em `tools/autotest_heavy_local_mod_ab.ps1` e completar os Pares #2 e #3.

## Achado 15 + Gate 3 APROVADO (`v0.9.14-fix` final, 13/12/2026) — Guard em `0x158FD30` (`AiTargetSideUpdate`)

- **Forense do freeze `FROZEN11.mdmp` (`local_mod_ab_20261213_164608_339_25876`, `PID 19000`):**
  - 1 s antes do freeze, `a3perf_19000.log` registrou `EXP-1 fault diag: code=0xC0000005 addr_rva=0x158FDA7 faults=1`.
  - No `FROZEN11.mdmp`, `rvMain` (`TID 25040`) estava presa em loop infinito na `freeList` corrompida em `tbb4malloc_bi_x64.dll+0xA315` (double-free).
  - Disassembly de **`0x158FD30`** (`void __fastcall (void* owner, void* target_info)`, prólogo `40 55 53 56 57 41 56 41 57 48 8D 6C 24 D1 48 81`, tail-call em `0x1588FF3`): atualiza a hash table `[owner+0x240]` e `AutoArray` `[owner+0x228]` de `AICenter`/`AIGroup` (chamando `Realloc` em `0x1401A5C70`). Dois workers do mesmo grupo/lado entrando simultaneamente corrompiam a `freeList` da `tbb4malloc`.
- **Correção aplicada:** `kRvaAiTargetSideUpdate = 0x0158FD30u` verificado em `verify_rv4_v245_image` e `test_rv4_hooks.cpp`, blindado em `hooked_ai_target_side_update` com `alignas(64) std::recursive_mutex g_ai_target_side_shards[64]` por `(owner >> 6) & 63` durante `g_transplant_active`. Build limpa (`--clean-first`, 62/62 OK), **9/9 CTests PASS (4,00 s)**, DLL SHA-256 `74CFECEB1251FA2EA7D653B6C2792B112ED39F286C07104844F4C8AED1E72304`.
- **Gate 3 APROVADO — 3/3 pares A/B consecutivos limpos (0 crash, 0 `[ERR]`, 0 `[WRN]`, `faults=0`):**
  - Par #1 (`local_mod_ab_20261213_165758_786_29120/pair.json`): A `11,67 FPS` (`min 10,5`, `p95 119 ms`, `CPU 28,0%`) → B **`18,17 FPS` (`min 15,0`, `p95 83 ms`, `CPU 42,3%`)**
  - Par #2 (`local_mod_ab_20261213_170302_414_25200/pair.json`): A `11,33 FPS` (`min 10,0`, `p95 130 ms`, `CPU 27,6%`) → B **`15,33 FPS` (`min 11,83`, `p95 92 ms`, `CPU 41,6%`)**
  - Par #3 (`local_mod_ab_20261213_170800_334_21152/pair.json`): A `14,17 FPS` (`min 12,33`, `p95 113 ms`, `CPU 28,0%`) → B **`18,00 FPS` (`min 14,83`, `p95 102 ms`, `CPU 41,4%`)**
  - **Média 3 pares:** **`AvgFps 12,39 → 17,17 (+4,78 FPS / +38,6%)`**, **`MinFps 10,94 → 13,89 (+26,9%)`**, **`p95 120,7 → 92,3 ms (-28,3 ms / -23,5%)`**, **`CPU 27,9% → 41,8% (+49,9%)`**.

---
**Estado ao pausar (13/12/2026):** Gate 3 fechado e aprovado (3/3 pares limpos). Build validada atual: **`builds\v0.9.14-fix\`** (DLL SHA-256 `74CFECEB1251FA2EA7D653B6C2792B112ED39F286C07104844F4C8AED1E72304`). Próxima missão (Etapa 4, `v0.9.15+`): **descompilação profunda e análise completa (zero tentativa e erro)** dos hotspots de `Other` na T0 (`sub_15E140`, `sub_14F7850`/`sub_14E4070`, `sub_13E5AF0`) antes de qualquer alteração ou compilação.

## Achado 16 — Consolidação de RE e telemetria `v0.9.24`–`v0.9.26` (14/12/2026)

- **Callers reais de `JobWait` (`[JobWaitMap]` com `+1 frame unwind`, `v0.9.24`–`v0.9.25`):**
  - `0x040A070`: `JobWaitHandle::WaitAndRelease` (wrapper imediato de espera/liberação).
  - `0x040BC20`: `JobManager::RunParallelBatchAndWait` (despachante/barreira de lotes paralelos).
  - `0x15250F0` / `0x1525135`: `GEngine` DX11 prep (`1,0–1,1 ms/frame`).
  - `0x13E4037` (`1,2–1,4 ms/frame`) e `0x13E3BE5` (`0,5–0,6 ms/frame`): dupla contígua de hotspots de `JobWait` revelada pelo unwind — alvos prioritários de descompilação na **Fase 3** do Roadmap RE Universal.
- **Descarte de gargalo GPU (`v0.9.24`):** `PresentWait = 0,27 ms` em frente de combate real com 84–86 grupos de IA confirma gargalo estritamente de CPU/main thread.
- **Invariante comprovado (`v0.9.25` → revertido na `v0.9.26`):** **NÃO alterar `0x0040B0C0` (`GetWorkerCount`) após o boot.** Capar o retorno em runtime provoca flicker de sombras/terreno e piora de `uSens` por divergência com os arrays já dimensionados na inicialização; qualquer redução de workers para CCX0 deve ocorrer pré-boot em `JobManager::Init` (Fase 1).

## Achado 17 — Validação binária `154245` da `v0.9.27` (Visual PID, Ponte Dedicated Transparente e Frustum 6-Planos, 14/12/2026)

- **6 novos RVAs validados por prólogo de 16 bytes contra `Arma3_x64.exe` (`v2.22.154245`) em `verify_rv4_v245_image` e `Phase10_RV4_Engine_Hooks`:**
  1. `kRvaPropagateObjVd = 0x013A4370` (`void(void* gworld)`): recomputa `*(float*)(0x258E4FC)` a partir de `GWorld+0x372C` (`ObjectViewDistance`), sem tocar `TerrainViewDistance` (`GWorld+0x3724` / `0x258E4F8`).
  2. `kRvaPropagateShdVd = 0x008CADC0` (`void(void* vis_struct_258E4F8, float shd_vd)`): propaga `ShadowDistance` (`GWorld+0x3730` → `0x258E4F8+0x10`).
  3. `kRvaNetSelectMission = 0x00E0B960` (`NetworkManager::SelectMission`): intercepta a seleção de missão para classificação SP/MP e roteamento `DedicatedCCX1` vs fallback `Host+HC`.
  4. `kRvaNetDone = 0x00E06910` (`NetworkManager::Done`): encerra sessão local de rede antes do redirect para o Dedicated local.
  5. `kRvaConnectCmdLine = 0x01679BA0` (`ConnectCmdLine(RString* ip, uint32_t port, RString* pass)`): conecta o cliente ao Dedicated local em `127.0.0.1` na Main Thread.
  6. `kRvaNetGetMissionHdr = 0x00E09150` (`NetworkManager::GetMissionHeader`): lê metadados do cabeçalho da missão (`MissionHeader+0x20` para `max_players`), combinado com `GWorld+0x1BE8` (`world_mode`) e `GCampaignDir` (`0x02562E40`).
- **Contrato ABI *callee-destroys* em `SelectMission` (`0x0E0B960`) e `ConnectCmdLine` (`0x1679BA0`):**
  - Ambas as rotinas recebem argumentos `RString` por valor/ponteiro e decrementam o `ref_count` dos parâmetros antes de retornar (*callee-destroys*).
  - Em `SelectMission`, os ponteiros `*a3+0x10` e `*a6+0x10` devem ser lidos sob SEH **antes** de chamar a função original (após o retorno podem já ter sido liberados).
  - Em `ConnectCmdLine`, o IP `"127.0.0.1"` é passado via `NativeStaticRString` imortal (`ref_count = 0x1000000`) com `null_pass = nullptr` para impedir liberação indevida de buffer estático pela engine.
- **6 planos de frustum da câmera (`Camera+0x1E8..0x244`):**
  - Layout contíguo de 6 planos (`6 × 4 floats = 24 floats`, 96 bytes) a partir de `Camera+0x1E8`, copiados sob SEH na Main Thread (`on_present_frame`) e validados com `std::isfinite`.
  - Aplicados por entidade em `Entity::SimulateStep` (`0x10F89D0`) com esfera de raio `8,0 m` e bolha de segurança `<= 40 m` em 60 Hz fora do frustum, sem filtrar o batch `0x13B1E90` (`uVSs`), sem hook em `0x0040B0C0` e mantendo `EXP-1` quarentenado.

## Achado 18 — Verificação exata dos globais Visual PID (`0x258E4FC`/`0x258E508`) e da convenção 6-planos de `0x0FAF560.c` / `0x0FAE450.c` (`v0.9.28`, 15/12/2026)

- **Causa raiz de `PID(Obj=0m Shd=0m)` em `a3perf_4452.log` (`0x13A4370.c:22-28` + `0x08CADC0.c:11-15`):**
  - Em `sub_1413A4370(GWorld)`, o campo `*(float*)(GWorld + 0x372C)` (`objectViewDistanceHard`) permanece **`0.0f`** até que um script chame `setObjectViewDistance`; quando `<= 0.0f`, o motor usa `sub_14153E780(GScene)` e grava o valor ativo real em **`dword_14258E4FC`** (`0x258E4F8 + 0x04`).
  - Em `sub_1408CADC0(float* vis_258E4F8, float shd_vd)`, o motor grava `clamp(shd_vd, 1.0, 2000.0)` em **`vis_258E4F8[4]` = `0x258E508`** (`+0x10`), `max(shd_vd, 100.0)` em `0x258E50C` (`+0x14`) e `min(shd_vd, 70.0)` em `0x258E510` (`+0x18`), deixando `TerrainViewDistance` (`0x258E4F8` / `GWorld+0x3724`) intocado.
  - **Correção (`v0.9.28`):** `seh_tick_visual_pid` lê primeiro `*(float*)(exe_base + 0x258E4FC)` e `*(float*)(exe_base + 0x258E508)` (fallback `GWorld+0x372C`/`+0x3730` se `<= 0`) e publica sempre os metros reais no `[Telemetry]`, mesmo dentro da deadband (`changed == false`).
- **Convenção exata dos 6 planos de frustum em `Arma3_x64.exe 154245` (`0x0FAE450.c:242-291`, `0x0FAF560.c:27-73`, `0x0FAF790.c:47-118`, `0x13A7E50.c:275-314`):**
  - `Camera*` em `*(GWorld + 0xDF0)` (`+3568` = `*(GScene + 0x198)`): `cam_dir` em `+0x20` (`float[8..10]`), `cam_pos` em `+0x2C` (`float[11..13]`), e 6 planos contíguos em espaço mundo (`float[4] = {nx, ny, nz, d}` com normais unitárias apontando **para dentro** do frustum, `d = -dot(n, p0)`) a partir de `Camera + 0x1E8` (`a1[122..145]`):
    - `Camera+0x1E8` (`a1[122..125]`, `planes[ 0.. 3]`): **Right**  (`bit 0x08`)
    - `Camera+0x1F8` (`a1[126..129]`, `planes[ 4.. 7]`): **Left**   (`bit 0x04`)
    - `Camera+0x208` (`a1[130..133]`, `planes[ 8..11]`): **Bottom** (`bit 0x20`)
    - `Camera+0x218` (`a1[134..137]`, `planes[12..15]`): **Top**    (`bit 0x10`)
    - `Camera+0x228` (`a1[138..141]`, `planes[16..19]`): **Near**   (`bit 0x01`, `n = +dir`, `p0 = cam_pos + cNear*dir`)
    - `Camera+0x238` (`a1[142..145]`, `planes[20..23]`): **Far**    (`bit 0x02`, `n = -dir`, `p0 = cam_pos + cFar*dir`)
  - Fórmula de `sub_140FAF560(cam, world_pos, radius, out_straddle)`: `val = world_pos.y * ny + world_pos.x * nx + world_pos.z * nz + d`; a esfera está **fora** do plano iff `-radius >= val` (ou seja, `dot(pos, n) + d <= -radius`), marcando o bit correspondente na máscara retornada (`mask != 0` ⇒ fora do frustum).
  - **Autovalidação em runtime (`validate_frustum_planes`):** `seh_read_camera_pos` agora verifica normais unitárias (`0.25 <= len_sq <= 4.0`) e confirma que `cam_pos + 25*cam_dir` está **dentro** (`mask == 0`) e `cam_pos - 25*cam_dir` está **fora** (`mask != 0`), impedindo que planos zerados/desatualizados em telas de menu/loading/mapa causem falso `FrustCull=100%`.
