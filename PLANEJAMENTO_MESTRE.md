# A3Perf — Planejamento Mestre (fonte única de verdade)

**14/12/2026 · Marco `v0.9.26` (Hotfix Zero Flicker) vigente.** Pacote estável em `builds/v0.9.26/` (`a3perf_x64.dll` SHA-256 `548D3C1FA39B5FA5D6C7633FBC0DB36E35DF9F3FB87CFC66D06343C89DFF1AAE`, `a3perf_launcher.exe` SHA-256 `D3ABDB6962FA557D2508F5DFC8F51C3F70E4651B21655AC3C4D478E2DCE76E2A`). Ver [ESTADO_ATUAL.md](ESTADO_ATUAL.md) e §12 abaixo.
**Hardware:** Ryzen 5 4600G (6C/12T, 2 CCX) + RTX 5060 Ti + 24 GB · **Alvo de teste:** *Atlas War Simulator* + 46 mods, 3.000–4.700 entidades

---

## 1. Objetivo e critérios de desempenho

> **Alcançar 60 FPS estáveis** preservando a simulação e a compatibilidade com missões, modos de jogo e modpacks sem lista manual de mods. Distribuir trabalho independente pelos 6 núcleos e 12 processadores lógicos do Ryzen 5 4600G quando isso reduzir o tempo de quadro.

**Meios permitidos (decisão do usuário 12/12/2026):** engenharia reversa do `arma3_x64.exe` e qualquer mecanismo que a execute — DLL injetada, várias DLLs, launcher, patch de código em memória, ou patch do executável. Único limite: não alterar arquivos dentro de `D:\STEAM\steamapps\common\Arma 3` (o patch do exe, se feito, é em memória ou em cópia no loader).
Culling/caps de budget são apoio, **nunca** o objetivo. Proibido rebaixar o objetivo para "reduzir T0 onde o motor permitir".

No cenário de referência (§8), exigir média de pelo menos 60 FPS, tempo médio por quadro de até 16,67 ms e p95 de até 22 ms, sem travamentos, falhas ou perda de trabalho da simulação. Manter os critérios de estabilidade e cobertura dos pares A/B. Um ganho intermediário não significa que a meta final foi alcançada.

Uso total de CPU e ocupação da T0 são métricas de diagnóstico. Não há piso de ocupação da CPU nem teto percentual para a T0. Os dois processadores lógicos de cada núcleo compartilham recursos. Saturar os 12 pode aumentar a disputa por esses recursos.

Para avaliar a T0, medir por quadro o tempo de execução serial, o tempo pronto aguardando CPU, a espera por trabalhadores e a espera pela GPU. Distinguir espera de trabalho realizado pela T0 dentro de uma barreira. Não somar intervalos sobrepostos. Comparar quadros lentos e normais na mesma missão. A T0 deixa de ser o limitador dominante quando seu trabalho serial já não determina o término dos quadros e as medições identificam o fator que passou a limitar a entrega. Sem essa decomposição, registrar o diagnóstico como inconclusivo.

## 2. Estado comprovado

| Marco | Evidência |
|---|---|
| Boot 12T nativo (`-enableHT -cpuCount=12 -exThreads=7 -hugePages`, auto-sync do launcher oficial) → 11 `enfWorkShort` + 12 buffers PhysX de 337 KB desde o ms 0 | CPU 18–23% → 48–78%; FPS pesado 35 → 46–58; 27 min sem crash (v0.9.3, 154220) |
| `World::SimulateScripts` budget (`xmm2`) regula SQS + SQF spawn + FSMs de IA juntos | Scripts 11,3 → 3–4 ms |
| `uSens` com teto real de relógio (v0.9.4) e `PostSimEntities` LOD (PMF 16 B) | compilado, 10/10 ctest; **não testado em jogo** |
| Profiler: DLL custa 0,7% da T0; **21,7% da T0 = espera de retardatários em `GJobManager::Wait`**; PhysX ≈ 9% | amostragem RIP de 300 pontos |
| Pós-boot: criar workers/contextos = AV (scratch PhysX fixo no boot) | crashes 0x141A28F20 e 0x141A06D78 |

**Descobertas do projeto paralelo (`D:\GAMBIARRAS\ARMA3CPUGAMG`, ver `AUDITORIA_CRUZADA.md`):**
- Executar corpo de IA/sensores em threads nossas → crash do motor (sem FastAlloc/contexto por-thread). Só `enfWorkShort` do motor tem contexto válido.
- Fila de jobs do motor: desc de `SimEntParallel` é singleton persistente (`0x14254EA80` na 245); submit por transliteração é inseguro.
- `FastAlloc` não é atômico. `GetWorkerCount` tem consumidor que dimensiona array (não inflar).
- Culling de célula inteira faz scenery sumir → culling visual de células OFF por default + piso 2000 m.
- Build 154245: tabela `rv4_v245` completa; `PostSimEntities` = `0x13EAB70` (verificado, hit único).

## 3. Diagnóstico histórico dos tempos de quadro (12/12)
1. **Bug de 181.256 micro-jobs/frame em `jobVisPar` (`0x162F70` → `0x15C5D0` → `0x15EC40`):** em combate 3D real (`a3perf_heavy.Altis`, 656 IA + 20 blindados, 4 FPS / 250 ms), a matriz de visibilidade de sensores aloca ~5,8 MB/frame e submete **181.256 jobs individuais (1 par por job)**. Após ~2 ms o *deadline* expira, mas os ~180.800 jobs restantes continuam sendo enfileirados, desenfileirados pelos 12 threads e sinalizados para não fazer nada; antes disso, `sub_14015E140` varre todos os 181k pares serialmente na T0 (~21 ms/frame).
2. **Job monolítico `"uSens"` travando a T0 por 54,4 ms/frame (`0x13E3F91` → `0x404580`):** em `World::Simulate` (`13E2F10.c`), a T0 submete **1 único job** `"uSens"` (`WorldUpdateSens 0x13C73D0`) e bloqueia em `JobManagerWait` → `sub_4063E0` (`WaitOnAddress`) por **54–82 ms/frame** esperando 1 único worker rodar todos os sensores, enquanto a T0 e os outros **10 workers dormem 94% do tempo**.
3. **Demais laços seriais na T0:** `sub_14E4070` / `sub_14F7850` (LOS terreno, ~20% incl), `sub_13E5AF0` (~21% incl), SQF (`SimulateScripts`), `PostSimEntities`. (Nota: o ping-pong de 39% em `sub_19D80F0` era artefato da tela de briefing 2D; em combate 3D real ele cai para 0%.)

## 4. Estratégia (RE-first, 4 frentes, em ordem de risco/retorno)

**F-A. Paridade 154245** (pré-requisito, risco baixo): detecção de build + `ActiveRv4Table`; todos os hooks da v0.9.4 remapeados; verificação por assinatura, RVA 0 = fallback nativo.

**F-B. Eliminar a espera da T0 (retorno alto, risco baixo/médio):** RE de `GJobManager::Wait` (`+0x3FF440`) e do scheduler de chunks (`+0x3FC900/+0x3FE7B0`): (1) a T0 deve *executar* itens da fila enquanto espera (help-while-waiting) e (2) fatiar jobs grandes em chunks menores (work-stealing real com mais slices que workers). Alvo: recuperar ~3–4 ms/frame.

**F-C. Transplante real para workers do motor (retorno máximo, risco alto):** criar uma **fila própria compatível** que use workers `enfWorkShort` *existentes* (hook do loop do worker `+0x3FE7B0`: o worker, após acabar o trabalho do motor, executa também nossos itens dentro do seu contexto/FastAlloc legítimo). Isso contorna o motivo da falha anterior (thread sem contexto) sem tocar no desc singleton. Ordem: (1) sensores `uSens` em 2 fases (avaliar POD nos workers → aplicar/inserir na T0), (2) planning de IA por grupo, (3) `PostSimEntities` por entidade. Cada alvo só entra após prova de pureza (RE-2: alocações/locks por item).

**F-D. Trabalho que sai da T0 por eliminação (retorno médio):** Dynamic Simulation nativa (congelar PhysX/cSim/UpdateEntities de entidades distantes), rotação de EachFrame pesado (opt-in), Auto-HC (processos `-client` com afinidade própria) como válvula para >4.000 entidades.

**Patch de executável:** permitido se F-C exigir (ex.: ampliar scratch/contextos PhysX no boot para N workers extras, trocar constante de chunks). Preferir patch em memória pré-`WinMain` pelo launcher (processo suspenso) a modificar o arquivo.

## 5. Roadmap com gates

| Fase | Entrega | Gate (evidência obrigatória) |
|---|---|---|
| **RE-TOTAL** | **Extração total do exe (154220+154245): packer/ofuscação, banco 154245 + Diaphora, dump Hex-Rays completo (multiprocesso), RTTI/vtables, mapa de concorrência/alocação, Frida dinâmico, ranking de paralelização.** Plano completo: `RE_EXTRACAO_TOTAL.md` | `RE_RESULTADOS.md` com lista priorizada de transplantes (pré-requisito das Frentes B/C) |
| **J1** | F-A: portar do projeto paralelo `detect_rv4_build` + `rv4_v245`; adicionar PostSimEntities `0x13EAB70` e demais RVAs v0.9.4 na 245 | `test_rv4_hooks` contra exe 154245 real: todas assinaturas OK |
| **J2** | `parallel_for` corrigido + teste de worker, versão única CMake, culling visual OFF default + piso 2000 m (e gate SceneDraw automático sem pular scenery) | 10/10 ctest, smoke |
| **J3** | Autotest autônomo (`autotest_game/standalone`, missão VR 240 IA) | roda sem usuário, relatório FrameBudget |
| **J4** | **Única compilação** J1–J3 + teste do usuário (A/B 12T) na 245 | 0 crash, v0.9.4 efeitos medidos |
| **RE-B** | RE do Wait/scheduler (IDA, sem compilar) → plano de patch | doc em `ANALISE_RE_*.md` + estimativa de ganho |
| **B1** | Implementar F-B | T0 wait ↓ ≥ 50%, p95 ↓ ≥ 3 FPS |
| **RE-C** | Hook no loop do worker + RE-2 de pureza (sensores) | lista item a item seguro/serializar/fora |
| **C1–C3** | F-C por alvo, flag + circuit-breaker, autotest 30 min | uSens T0 ↓ medido, IA idêntica ON/OFF |
| **D1** | F-D (DynSim nativa, auto-HC) | 60 FPS e p95 ≤ 22 ms no §8, preservando a simulação |
| **v1.0** | Pacote único, 60+ min estável | §8 verde |

Regras: analisar/RE → planejar → compilar **uma vez** por marco; `--clean-first` ao mudar headers; falha de gate = rollback da fase; nunca modificar `D:\STEAM\...\Arma 3`.

## 6. Ferramentas
IDA Pro 9.3 (`D:\TOOLS\IDA\idat.exe`) com bancos `scratch\arma3_re.i64` (154220) e `scratch\re245\arma3_154245.i64` (154245, 513 MB); Ghidra 12.2 headless; Frida 17.31.1 (`scratch\fridaenv`) + sampler externo de pilhas (`t0_sampler.py` / `thr_sampler.py`).

## 7. Docs
- `RE_EXTRACAO_TOTAL.md` = plano e estado honesto da engenharia reversa (diferencial do projeto).
- Este arquivo = única fonte de planejamento. `AUDITORIA_CRUZADA.md` = comparação dos dois projetos. `ANALISE_RE_RV4_V053/V080.md`, `ULTRAPERFARMA3/*` = histórico de RE. `README.md`, `COMO_TESTAR.md` = uso.

## 8. Cenário de referência
Missão pesada fixa (Atlas War + 46 mods) e missão VR de 240 IA do autotest; A/B ≥3 repetições; relatório avg/p95/uso por thread/`[FrameBudget]`; promoção de fase exige p95 ≥ 5% melhor ou ≥ 3 FPS, sem crash.

## 9. Histórico de 13/12/2026 (pausa anterior a pedido do usuário — `v0.9.12` validada A/B)
- **J1–J4 FEITOS** em branch `j1-merge-245`: merge 3-way (v0.9.4 + projeto paralelo), `PostSimEntities` 154245=`0x13EAB70`, `parallel_for` corrigido, culling OFF + piso 2000 m, autotest autônomo (`tools\autotest_v096.ps1`). v0.9.6 compilada (10/10 ctest, smoke 0, Phase10 valida exe 154245 real), empacotada em `builds\v0.9.6\` e **PASS no autotest** (0 ERR, 0 WRN, 0 crash, todos os hooks instalados; cena leve para benchmark de FPS).
- **RE-TOTAL em andamento** (ver `RE_EXTRACAO_TOTAL.md` e `RE_RESULTADOS.md`):
  - E9 concluído (SteamStub apenas em `.bind`; `.text` limpa).
  - E1 concluído (`arma3_154245.i64` gerado; Diaphora falhou, substituído por exportador próprio + extração dirigida).
  - Hex-Rays dirigido: 405 funções da cadeia de jobs/simulação + 14 hotspots da T0 + 14 funções da Render Thread/T0 descompiladas.
  - **Frida + Sampler multi-thread em combate 3D real (`a3perf_heavy.Altis`, 656 IA + 20 blindados, `briefing=0`, 4 FPS / 250 ms) concluídos (Achados 4–8):**
    - Descoberto que o autotest antigo pausava na tela de briefing 2D (causa do ping-pong `19D80F0`, que é 0% em 3D).
    - **Alvo #1 comprovado (`jobVisPar` `0x162F70`/`0x15C5D0`):** submete **181.256 micro-jobs/frame** (~5,8 MB/frame + 180.800 jobs mortos após deadline) + varredura serial `sub_14015E140` (~21 ms/frame).
    - **Alvo #2 comprovado (`"uSens"` `0x13E3F91`/`0x404580`/`0x13C73D0`):** 1 único job monolítico roda em 1 worker por **54–82 ms/frame** enquanto a T0 dorme em `JobManagerWait`/`4063E0` e os outros 10 workers dormem 94% do tempo.
- **Marco `v0.9.7` CONCLUÍDO E VALIDADO A/B (13/12/2026):**
  - Implementado hook de *chunking* em `jobVisPar` (`+0x15C5D0` / `+0x15EC40`, 96 chunks + early-break no deadline). 61/61 compilado, 10/10 CTests PASS, empacotado em `builds\v0.9.7\`.
  - Benchmark A/B automático (`tools\autotest_heavy_ab.ps1`, 434 unidades + 12 blindados em combate 3D): **0 ERR, 0 WRN, 0 crash**; reduziu 25k–43k micro-jobs/frame → 96 chunks; combate ativo subiu de **8,4 → 10,5 FPS (+25%)** e `fpsMin` de **6,4 → 8,8 (+37,5%)** (no pico de combate: **6 → 10 FPS, +67%**).
  - `[FrameBudget]` restante no frame de 99 ms: `JobWait = 33–41 ms` (`uSens = 23–30 ms`), `Other = 53–62 ms`, `CPU12T = 26,3%`.
- **Marco `v0.9.8` CONCLUÍDO E VALIDADO A/B (13/12/2026):**
  - Implementado patch RIP-relative adaptativo `SimSubstep` em `13E5AF0` (`+0x13E5E28` / `+0x13E5E45`, 0,025s/0,050s/0,075s sem slow-motion) + clamp `dt ≤ 0,10s` em `WorldUpdateSens`. 61/61 compilado, 10/10 CTests PASS, empacotado em `builds\v0.9.8\`.
  - Benchmark A/B (`a3perf_heavy.Altis`, 434 unidades + 12 blindados): **0 ERR, 0 WRN, 0 crash**; média subiu de **9,50 → 11,00 FPS (+15,8%)** e `fpsMin` de **7,38 → 8,75 (+18,6%)**.
  - **Limite alcançado na T0:** `CPU12T` continua em **23,4%** (76% da CPU ociosa), com `uSens = 45–56 ms` e `Other = 72–89 ms` no pico.
- **Marco `v0.9.9` CONCLUÍDO E VALIDADO A/B (13/12/2026 — MARCO HISTÓRICO MULTI-CORE 12T):**
  - `WorldUpdateSens` (`uSens`) plugado na primitiva nativa `sub_14138C700` (`+0x138C700`) — **12/12 workers ativos (`mask=0x0FFF`)** comprovados em log (`a3perf_14116.log`), 0 `[ERR]`, 0 crash, 10/10 CTests PASS, empacotado em `builds\v0.9.9\`.
  - Benchmark A/B (`a3perf_heavy.Altis`, 434 unidades + 12 blindados): **12,00 → 15,11 FPS (+25,9%)**, `fpsMin` **10,40 → 13,00 (+25,0%)**, **`CPU12T` saltou de 27,6% → 43,6% (+58% mais CPU usada!)**, `uSens` caiu pela metade (`45–56 ms → 21–25 ms`).
- **Marco `v0.9.10` ROLLBACK (13/12/2026):** tentativa de paralelizar `sub_14138A8A0` (`Entity::Simulate` vtable+3000) via `0x138C700` deu **deadlock** no autotest (locks globais não-reentrantes dentro de `Entity::Simulate`). Hook desligado conforme regra de gate; **`builds\v0.9.9\`** segue como build validada atual.
- **Marco `v0.9.11` CONCLUÍDO E TESTADO A/B (13/12/2026):** 64-shard striped mutex (`alignas(64) std::mutex[64]`) + split `serial_plan` vs `par12t`, 61/61 compilado, 10/10 CTests PASS, empacotado em `builds\v0.9.11\`.
  - **Estabilidade:** **0 `[ERR]`, 0 `[WRN]`, 0 crash, `faults=0` em 1.320 chamadas**, `workers=12 (mask=0x0FFF)` em 100% dos frames.
  - **CPU:** `CPU12T` saltou de **`26,9%` → `44,7%` (+66%)** (pico sistema `77,6%`).
  - **FPS & Causa Raiz descoberta pelo split:** A `13,22` vs B `12,30 FPS` (`-7%`) porque `serial_plan = 0,35–0,61 ms` (quase zero), mas **`par12t = 25–27 ms`** — o functor paralelo está processando **100% das 84 unidades sem deadline** (~300 thread-ms/frame), enquanto o Vanilla corta aos `7,0 ms` em 1 thread! Sobram ainda `~18,5 ms` de `JobWait` fora de `uSens` e `55,9 ms` de `Other`.

- **Marco `v0.9.12` CONCLUÍDO E VALIDADO A/B (13/12/2026 — 0 FAULTS, +19,5% FPS, 12/12 WORKERS):**
  - Adicionado **deadline de parede (`3,5 ms`) + rotação round-robin justa** em `UsensNativeFunctor::invoke`, 61/61 compilado, 10/10 CTests PASS, empacotado em `builds\v0.9.12\`.
  - Benchmark A/B (`a3perf_heavy.Altis`, log `a3perf_16864.log`): **0 `[ERR]`, 0 `[WRN]`, 0 crash, `faults=0` em 1.280 chamadas**, `workers=12 (mask=0x0FFF)` em 100% dos frames.
  - **Ganhos A/B:** **`10,38 → 12,40 FPS (+19,5%)`**, `fpsMin` **`8,38 → 10,40 (+24,1%)`**, **`CPU12T 24,9% → 37,0% (+48,6%)`**; `uSens` caiu de `28,2 ms → 14,0–17,5 ms` e `JobWait` de `46,5 ms → 27–30 ms`.
  - **Descobertas pós-`v0.9.12` (`re_out/v0913/`):** `enfWorkLong` (`40C230.c` / `40B490.c`) é assíncrono em background e não trava a T0. O frame restante (`86,6 ms`) agora é: **`Other = 48,5–60,4 ms` (60–65% na T0)**, **`uSens = 14,6–17,5 ms`** (1–3 unidades stragglers de 10–13 ms), e **`JobWait` fora de `uSens` = `12,5–15,8 ms`**.

---

## 10. Ponto de Parada & Retomada — snapshot anterior (13/12/2026)

Este snapshot foi escrito antes da retomada atual. A RE da etapa 1 já foi feita, e a candidata v0.9.14 falhou no primeiro teste em jogo. Consulte a seção 11 para o estado e as próximas ações vigentes. A build recomendada continua sendo `builds\\v0.9.12\\`.

### Build recomendada para uso/teste agora
- **`builds\v0.9.12\`** (validada A/B: **0 `[ERR]`, 0 `[WRN]`, 0 crash, `0 faults` em 1.280 frames**, 64-shard striped mutex, deadline `3,5 ms` + round-robin 12T, `12/12 workers` `mask=0x0FFF`, **`+19,5% FPS`**, **`+24,1% fpsMin`**, **`CPU12T 24,9% → 37,0% (+48,6%)`**).
- *Estado do código-fonte (`j1-merge-245`, sem commit ainda desde `v0.9.6`):* `v0.9.13` foi revertida em `src/dll/rv4_engine_hooks.cpp` (mantendo a telemetria `max_u` para a próxima compilação); `CMakeLists.txt` está em `0.9.13` (subir para `0.9.14` ao retomar). Nenhum processo nosso ativo.

### Etapas ordenadas ao retomar
1. **RE direcionada no IDA (sem compilar, ~30s) — base do Marco `v0.9.14`:**
   - Descompilar **`sub_14153CD80`** (`0x15250F0` → **2.181 micro-jobs/frame `0x404510` = `36,7 ms/frame`** em `JobManagerWait`, 10 barreiras/frame) para avaliar *chunking* (como em `jobVisPar`).
   - Descompilar o **`g_active.aibrain` real** (`AiBrain::UpdateSensors`, não `0x13B1E40`) para identificar por que 1 unidade chega a `39 ms` e onde está o loop interno.
2. **`v0.9.14` (implementar 1× `--clean-first` + 10/10 CTests + A/B automático):**
   - Atacar `0x15250F0` / `sub_14153CD80` (*chunking* / redução das 10 barreiras/frame) e/ou LPT real em `uSens` com `max_u` medido.
3. **`v0.9.15+` (redução do tempo de quadro rumo a 60 FPS):**
   - Atacar `Other` na T0 (`sub_15E140` `3,34% excl` + `sub_14F7850` LOS `22,6% incl`), validar no cenário real (*Atlas War Simulator* + 46 mods), commit e merge da branch `j1-merge-245` no `main`.

## Retomada e checagem exploratória (13/12/2026)
- Build isolada das fontes pós-reversão, ainda rotulada `0.9.13`: **61/61 etapas de build** e **8/8 CTests selecionados** passaram, com `CMAKE_TRY_COMPILE_CONFIGURATION=Release`. A seleção excluiu 3 testes de launcher/DX11 e 8 testes que exigem injeção externa. Isso confirma apenas a compilação/testes selecionados; não constitui validação A/B nem versão lançada.
- Releitura offline dos ticks do RPT da v0.9.12 usando a janela exploratória de tempo de missão `25 <= (tick.time - LIVE.time) < 85 s`: A/Vanilla teve 6 ticks, média **8,50 FPS** e **7,00 fpsMin**; B teve 6 ticks, **11,17 FPS** e **9,33 fpsMin**. Diferença exploratória: **+2,67 FPS (+31,4%)** e **+2,33 fpsMin (+33,3%)**. Os ticks registram FPS arredondado a inteiros; a amostra é curta e não deve ser divulgada como novo ganho.
- A janela aproxima o aquecimento de 25 s + medição de 60 s na rodada A. Na rodada B, o script injeta a DLL após detectar `LIVE`, espera mais 4 s e então aquece por 25 s; portanto a medição começa aproximadamente 29 s após `LIVE`. O filtro 25–85 s em B antecipa e encerra a janela cerca de 4 s antes. `time=` nos marcadores é tempo de missão, não relógio de parede; os RPTs não bastam para confirmar a duração exata da medição. Os resumos do autotest incluíram também ticks de aquecimento.
- RPTs A/B v0.9.12 em `%LOCALAPPDATA%\Arma 3\`: `arma3_x64_2026-12-13_13-08-34.rpt` (A) e `arma3_x64_2026-12-13_13-11-00.rpt` (B). O registro da rodada B fica em `builds\v0.9.12\@a3perf\intercept\logs\a3perf_16864.log`.
- Tentativa v0.9.13: RPTs A/B em `%LOCALAPPDATA%\Arma 3\arma3_x64_2026-12-13_13-30-31.rpt` e `...\arma3_x64_2026-12-13_13-33-05.rpt`; log de falha `builds\v0.9.13\@a3perf\intercept\logs\a3perf_11856.log` registra AV `0xC0000005` em RVA `0x15B251B`, 84 faults e desligamento automático do EXP-1. A rodada não crashou, mas a falha invalida a estratégia dessa tentativa.
- **Meta ao retomar:** repetir a comparação A/B com janela controlada pelo relógio real e cenário idêntico, validar estabilidade, rodar a suíte completa aplicável e documentar os artefatos antes de declarar qualquer ganho ou versão.

## 11. Acompanhamento das próximas etapas

| Etapa | Estado | Critério de conclusão |
|---|---|---|
| **1. RE dos dois alvos** — `sub_14153CD80` (`0x15250F0`) e `g_active.aibrain` (`AiBrain::UpdateSensors`) | **Análise estática concluída com ressalvas** — ver conclusão em `RE_RESULTADOS.md`. | Pseudocódigos exportados no IDA sem compilar. A atribuição dos 2.181 micro-jobs e 36,7 ms a `sub_14153CD80`, bem como dos 39 ms a um laço específico de sensores, permanece não comprovada. Não agrupar esse laço nem remover barreiras sem captura que relacione submissões, dependências e esperas. O endereço ativo não comprova o contrato do argumento usado na tentativa revertida. |
| **2. Implementação da `v0.9.14` e testes** | Implementação e pacote concluídos; a candidata foi reprovada no primeiro teste em jogo. Não retomar nem promover o pacote sem corrigir e revalidar. | Release isolada com `--clean-first`, **62/62 etapas de build**. Passaram **9 dos 10 CTests históricos**. `Phase8_External_Injector` ficou fora por exigir injeção externa. |
| **3. A/B e estabilidade (`v0.9.15`)** | **Concluído e aprovado (3/3)** | `builds/v0.9.15/` aprovada em 3/3 pares A/B consecutivos com janela visível (`12,34 → 17,44 FPS`, `+5,11 FPS / +41,4%`, `p95` médio `111,00 → 90,33 ms / -18,62%`, `PresentCpu` `64,26%`, `0 crash`, `0 [ERR]`, `0 [WRN]`). |
| **4. Validação em modpack completo e próximos ganhos rumo a 60 FPS** | Pronto para validação em gameplay real | Validar `builds/v0.9.15/` no cenário de referência Atlas War Simulator + 46 mods e prosseguir na redução de `Other` na T0 rumo às metas da seção 1. |
| **5. Documentação, consolidação e integração** | Pendente da etapa 4. | Atualizar a documentação com resultados e artefatos reproduzíveis, consolidar as alterações da branch `j1-merge-245` e então fazer commit e merge em `main`. |

### Evidências da candidata `v0.9.14`

- O escalonador preserva o deadline do despacho nativo de `uSens`. Usa até seis posições de prioridade para atender primeiro unidades com espera de pelo menos quatro despachos e depois unidades com custo alto e previsível. O round-robin continua ativo quando a cobertura do histórico ou a diferença de custo é insuficiente. O log `UsensSchedule` registra atendimento, previsibilidade, intervalos entre atendimentos, maior espera em curso e distribuição dos tempos individuais.
- `Phase10_RV4_Engine_Hooks` verifica ordem, preservação das unidades da fila, justiça sob deadline simulado, telemetria e fallback. As verificações retornam falha por condicionais e código de saída, portanto executam mesmo com `NDEBUG` na build Release.
- A suíte local foi executada com `tools/cmake/bin/ctest.exe --test-dir <build-isolada> -C Release -E '^Phase8_' --output-on-failure` e passou em 3,49 s. O harness da fase 3 carregou a DLL no próprio processo e abriu o launcher no modo de teste local. Nenhuma fase executada iniciou o Arma 3.
- O launcher e a DLL empacotados têm versão `0.9.14` e hashes SHA-256 iguais aos da compilação isolada. A configuração, o carregador, os PBOs e os presets correspondem aos arquivos da `v0.9.12`.

### Histórico dos três pares iniciais de 13/12/2026 — aprovação suspensa

- **Forense + Correções consolidadas (`v0.9.14-fix`, DLL SHA-256 `74CFECEB1251FA2EA7D653B6C2792B112ED39F286C07104844F4C8AED1E72304`):**
  1. **`0x160050` (`SensorList::UpdateVisibility`, Achado 14):** `std::shared_mutex` (`shared_lock` no fast-path 12T, `unique_lock` nos slow-paths de realocação) + guarda atômica `g_usens_in_flight`.
  2. **`0x158FD30` (`AiTargetSideUpdate`, Achado 15):** identificado via `FROZEN11.mdmp` (`tbb4malloc+0xA315` ciclo na freelist após `0xC0000005` em `0x158FDA7`). Blindado com `64-shard recursive_mutex` por `owner` (`[owner+0x228]/[owner+0x240]`).
  3. **Runner `tools/autotest_heavy_local_mod_ab.ps1`:** corrigida espera de término de processo (`Wait-Arma3Exit` no `finally`) e compatibilidade PS 5.1.
- **Build & CTest:** Release limpa (`build_v0914_fix`, `--clean-first`, 62/62 alvos OK), **9/9 CTests PASS (100%, 4,00 s)** validando `0x160050` e `0x158FD30` contra `arma3_x64.exe` real.
- **Gate 3 APROVADO — 3/3 pares A/B consecutivos limpos (0 crash, 0 `[ERR]`, 0 `[WRN]`, `faults=0`):**
  - Par #1 (`local_mod_ab_20261213_165758_786_29120`): A `11,67 FPS` (`p95 119 ms`, `CPU 28,0%`) → B **`18,17 FPS` (`p95 83 ms`, `CPU 42,3%`)**
  - Par #2 (`local_mod_ab_20261213_170302_414_25200`): A `11,33 FPS` (`p95 130 ms`, `CPU 27,6%`) → B **`15,33 FPS` (`p95 92 ms`, `CPU 41,6%`)**
  - Par #3 (`local_mod_ab_20261213_170800_334_21152`): A `14,17 FPS` (`p95 113 ms`, `CPU 28,0%`) → B **`18,00 FPS` (`p95 102 ms`, `CPU 41,4%`)**
  - **Média 3 pares:** **`AvgFps 12,39 → 17,17 (+4,78 FPS / +38,6%)`**, **`MinFps 10,94 → 13,89 (+26,9%)`**, **`p95 120,7 → 92,3 ms (-28,3 ms / -23,5%)`**, **`CPU 27,9% → 41,8% (+49,9%)`**.
- **Pacote histórico suspenso** · `builds/v0.9.14-fix/`. Não repetir o teste.
- **Pausa solicitada pelo usuário (13/12/2026) — Diretriz obrigatória para a retomada (Etapa 4, `v0.9.15+`):**
  - **Alvo:** investigar `Other` na T0 (compactação de pares de sensores, visibilidade de terreno e simulação de entidades) e reduzir o tempo do caminho crítico sem perder trabalho.
  - **Regra inegociável na retomada (sem tentativa e erro):** fazer **descompilação profunda (IDA 154245 / Hex-Rays) e análise completa de concorrência, contratos de memória, locks e invariantes ANTES de escrever ou compilar qualquer código**; só compilar 1× `--clean-first` quando o design estiver 100% comprovado estaticamente.
  - O smoke test offline é obrigatório. Não iniciar o jogo sem nova autorização.

### Etapa 4 — Build estável `v0.9.15` entregue e validada em 13/12/2026

- **Correções cirúrgicas consolidadas na `v0.9.15`:**
  1. **ABI real de `AiBrain::UpdateSensors` (`0x15B24E0`):** corrigida assinatura `char(__fastcall*)(void* ai_brain, float budget_sec)` passando o orçamento restante limitado (`XMM1`, `[0,25 ms .. budget_sec]`), restaurando a histerese interna `(2 * dt + rem * 200 > 1.0)` de varredura completa de alvos sem concorrência ilegal.
  2. **Contenção definitiva do `EXP-1` (`kUsensTransplantQuarantined = true` com `if constexpr`):** elimina 100% das corridas de memória em `AICenter`, quadtree de terreno e `tbb4malloc_bi_x64.dll`.
  3. **Isolamento de `jobVisPar`, `GetWorkerCount` e fila de aplicação:** `jobVisPar` vinculado a `{owner, deadline, active_chunks}` na `main_tid`; removida inflação `23` em `GetWorkerCount`; limpeza de `g_apply_queue` e restauração de `CullingRuntime`/`DynSimRuntime` antes de `drain()` em bypass/desativação.
- **Resultado oficial `Get-HeavyAbAggregate` (3/3 pares consecutivos, `-WindowStyle Normal`, `-SensorMode SafeNative`):**
  - Par #1 (`local_mod_ab_20261213_195453_220_18028`): A `12,17 FPS` (`p95 115 ms`) → B **`18,33 FPS` (`p95 87 ms`, `PresentCpu 64,67%`)**
  - Par #2 (`local_mod_ab_20261213_195955_680_1700`): A `12,17 FPS` (`p95 110 ms`) → B **`16,67 FPS` (`p95 96 ms`, `PresentCpu 63,94%`)**
  - Par #3 (`local_mod_ab_20261213_200450_564_26844`): A `12,67 FPS` (`p95 108 ms`) → B **`17,33 FPS` (`p95 88 ms`, `PresentCpu 64,16%`)**
  - **Agregado 3/3:** **`12,34 → 17,44 FPS (+5,11 FPS / +41,4%)`**, **`p95` médio `111,00 → 90,33 ms (-18,62%)`**, **`0 crash`, `0 [ERR]`, `0 [WRN]`**.
- **Build recomendada vigente (histórico 13/12/2026):** **`builds/v0.9.15/`** (`a3perf_x64.dll` SHA-256 `B182CB47D9BFA7506758449ED29289CE799B52EAB2B72D8E7D3911D3560BE295`, `a3perf_launcher.exe` SHA-256 `F4849AFC9F482CD6C0139EFB26F18E1C73174556E60A8CDC61740B365DACBF2C`).

---

## 12. Roadmap RE Embarcado Universal 60 FPS (Fases 1 a 3)

### Contexto e princípio arquitetural (`22,5 ms → <= 16,6 ms`)

No Ryzen 5 4600G (2× CCX de 3C/6T, 4 MB L3 por CCX), o déficit restante de `~6,0 ms` em linha de frente decorre de: **(1)** tráfego L3 inter-CCX em `JobManager::Wait (0x40A320)` e **(2)** carga serial na main thread (`Other 9,6–13,2 ms` + `Scripts 2,4–5,0 ms`) executando `NetworkServer`, PhysX autoritativo e loops `isServer` (47 mods) junto ao renderizador.

- **Trade-off SP vs. Dedicated:** forçar SP puro em `arma3server_x64.exe` via shim de `isMultiplayer`/`player` falha porque `player == objNull` no servidor dedicado, quebrando `waitUntil`, câmeras de cutscene e `SaveGame` nativo.
- **Roteamento Dual Transparente via inspeção de `QFBank` (PBO em RAM):**
  - **MP / Coop / Workshop dinâmico (~85% dos cenários pesados):** sobe automaticamente em **Dedicated Oculto (CCX1, `~1,2 GB` RAM) + Cliente Puro (CCX0)**.
  - **SP estrito / campanha / `SaveGame` (`maxPlayers == 1` ou save SP):** permanece em **Host Local + `NativeHC`**, atingindo `<= 16,6 ms` pelas otimizações in-process das Fases 1 e 3.

### Fase 1 — Clamp CCX0 Pré-Boot, Governador Visual & Scheduler SQF (`-2,2 a -3,5 ms` · risco baixo)

- **RE no `.i64`:** descompilar `JobManager::Init` (alocação inicial dos arrays por worker lidos por `GetWorkerCount 0x0040B0C0`), `ScriptVM::Simulate (0x373E20)` e os ponteiros de `ObjectViewDistance`/`ShadowDistance` independentes de `TerrainViewDistance`.
- **DLL / Launcher:** hook early-boot em `JobManager::Init` (`CREATE_SUSPENDED`) dimensionando nativamente **3–4 workers presos à CCX0** (elimina contenção inter-CCX sem causar flicker). Governador PID (`alvo 16,0 ms`) na DLL modulando `ObjectViewDistance`/`ShadowDistance` (preservando o horizonte de terreno) e teto cooperativo de `ScriptVM::Simulate` em `1,8 ms` sob pressão.
- **Ganho estimado:** `-2,2 a -3,5 ms` (encolhe `JobWait` em `0x13E4037`/`0x1525135` e corta picos `SQF sch`).
- **Validação:** `0` flicker em 30 min; `Scripts <= 2,0 ms` e `JobWait < 4,5 ms` com 47 mods.

### Fase 2 — Ponte Dedicated Transparente com Classificador SP/MP (`-4,0 a -6,0 ms` · risco médio)

- **RE no `.i64`:** descompilar `StartMission`/`LoadMission` → `NetworkManager::CreateServer (0x0E03580)`, `NetworkServer::Init (0x0F164D0)`, `CreateClient` e leitura de `QFBank` (PBO em memória).
- **DLL / Launcher:** hook na transição de missão/criação de servidor inspeciona `mission.sqm`/`description.ext` no `QFBank`.
  - Se MP-capable (`maxPlayers > 1` / slots `playable`), cancela `CreateServer`, aciona o Launcher via IPC para subir `arma3server_x64.exe` oculto na **CCX1** (`-autoInit -maxMem=2048` + WS Trim `~1,2 GB`, `server.cfg` efêmero em loopback; `NativeHC` opcional se necessário) e redireciona o cliente para `CreateClient (127.0.0.1)` (`isServer == false` no cliente).
  - Se SP estrito ou save SP, mantém Host Local + `NativeHC` automaticamente.
- **Ganho estimado:** `-4,0 a -6,0 ms` no cliente (zera `NetworkServer::OnSimulate`, PhysX autoritativo de servidor e scripts/EHs `isServer`).
- **Validação:** abrir cenário Workshop pelo menu padrão com `isServer == false` no cliente, `~1,2 GB` RAM no servidor CCX1, `0 [ERR]` e `SaveGame` funcional em campanha SP.

### Fase 3 — Cirurgia em `Other` & Jobs (`0x13E4037`, `0x13E3BE5`, `0x1525135`) (`-1,8 a -3,0 ms` · risco médio-alto)

- **RE no `.i64`:** descompilar a dupla contígua `0x13E3BE5`/`0x13E4037` (culling espacial / matrizes de cena), `0x1525135` (`GEngine` DX11 draw-prep) e `World::Simulate` → `Entity::SimulateStep (0x10F89D0)` / `EventHandlerItem::Evaluate (0x04D5560)` + `AnimLOD`/esqueletos.
- **DLL / Launcher:** decimação adaptativa (`1:2` ou `1:4` frames) de `AnimLOD`/esqueletos e `SimulateStep` não-crítico para entidades fora do frustum ou `> 400 m`, reduzindo também a entrada de `0x13E4037`/`0x1525135` (assegura 60 FPS inclusive no fallback SP).
- **Ganho estimado:** `-1,8 a -3,0 ms` em `Other` + `JobWait`.
- **Validação:** `p95 <= 16,6 ms` (`60 FPS` fixo) em frente de combate nos dois modos, sem artefatos visuais no frustum.
