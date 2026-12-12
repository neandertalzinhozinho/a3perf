# A3Perf — Planejamento Mestre (fonte única de verdade)

**Atualizado:** 2026-12-12 · **Base de código:** `v0.9.4-pre-alpha` (`eb28504`) · **Jogo instalado:** `2.22.0.154245` (nossa RE/testes são da `154220`)
**Hardware:** Ryzen 5 4600G (6C/12T, 2 CCX) + RTX 5060 Ti + 24 GB · **Alvo de teste:** *Atlas War Simulator* + 46 mods, 3.000–4.700 entidades

---

## 1. OBJETIVO (INEGOCIÁVEL)

> **FAZER O ARMA 3 USAR 100% DO PODER DA CPU** — remover a limitação de uso de CPU do motor RV4 e distribuir o trabalho hoje preso na Thread 0 por **todos os 12 threads**, até **60 FPS estáveis** (≤16,67 ms, p95 ≤22 ms) em qualquer missão, modo de jogo e modpack, **sem lista manual de mods**.

**Meios permitidos (decisão do usuário 12/12/2026):** engenharia reversa do `arma3_x64.exe` e qualquer mecanismo que a execute — DLL injetada, várias DLLs, launcher, patch de código em memória, ou patch do executável. Único limite: não alterar arquivos dentro de `D:\STEAM\steamapps\common\Arma 3` (o patch do exe, se feito, é em memória ou em cópia no loader).
Culling/caps de budget são apoio, **nunca** o objetivo. Proibido rebaixar o objetivo para "reduzir T0 onde o motor permitir".

Métrica de sucesso: uso total de CPU ≥ 85% em cena pesada, T0 ≤ 55% do frame, 60 FPS no cenário de referência (§8).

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

## 3. Diagnóstico: por que ainda não é 100% CPU
1. **T0 serial:** SQF (VM stateful), sensores `uSens`, IA (`SimulateAI`/plan), `PostSimEntities`, PhysX fetch — executados em sequência na T0.
2. **Workers ociosos/desbalanceados:** a T0 espera retardatários (21,7%); o scheduler do motor usa chunks estáticos.
3. **Jobs de 1 consumidor:** as partes que o motor já paraleliza (cSim, `ParallelFor`) estão saturadas; o resto nunca foi quebrado em jobs.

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
| **D1** | F-D (DynSim nativa, auto-HC) | CPU ≥ 85%, 60 FPS no §8 |
| **v1.0** | Pacote único, 60+ min estável | §8 verde |

Regras: analisar/RE → planejar → compilar **uma vez** por marco; `--clean-first` ao mudar headers; falha de gate = rollback da fase; nunca modificar `D:\STEAM\...\Arma 3`.

## 6. Ferramentas
IDA Pro 9.3 (`D:\TOOLS\IDA\idat.exe`) com banco `brain\...\scratch\arma3_re.i64` (154220); Ghidra 12.2 headless (método `-noanalysis`) usado pelo projeto paralelo; Frida/outras em `D:\TOOLS`. **Pendente:** criar banco IDA da 154245 e transpor RE por assinatura.

## 7. Docs
- `RE_EXTRACAO_TOTAL.md` = plano e estado honesto da engenharia reversa (diferencial do projeto).
- Este arquivo = única fonte de planejamento. `AUDITORIA_CRUZADA.md` = comparação dos dois projetos. `ANALISE_RE_RV4_V053/V080.md`, `ULTRAPERFARMA3/*` = histórico de RE. `README.md`, `COMO_TESTAR.md` = uso.

## 8. Cenário de referência
Missão pesada fixa (Atlas War + 46 mods) e missão VR de 240 IA do autotest; A/B ≥3 repetições; relatório avg/p95/uso por thread/`[FrameBudget]`; promoção de fase exige p95 ≥ 5% melhor ou ≥ 3 FPS, sem crash.

## 9. Status 12/12/2026
- J1-J4 FEITOS em branch `j1-merge-245`: merge 3-way (v0.9.4 + projeto paralelo), PostSimEntities 154245=0x13EAB70, parallel_for corrigido, culling OFF + piso 2000 m, autotest copiado. v0.9.6 compilada (10/10 ctest, smoke 0, Phase10 valida exe 154245 real), empacotada em `builds\v0.9.6\`. **Pendente: teste in-game na 154245.** Risco: layout de entidade do PostSimEntities assumido igual ao 154220 (SEH protege leituras).
- Proximo: RE-B (espera de retardatarios em GJobManager::Wait) no IDA da 154245.
