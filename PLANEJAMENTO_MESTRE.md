# A3Perf — Planejamento Mestre Consolidado (`v0.1.0` → `v0.9.2` → `v1.0.0`)

**Última atualização:** 09/12/2026  
**Versão estável atual:** **`v0.9.2-pre-alpha`** (`builds/v0.9.2/`, **10/10 CTests PASS**, **21 assinaturas PE verificadas**, **RV4 Native CPU Unlocker `5 → 11 enfWorkShort` + Work-Stealing 24 chunks** + UI Preto/Verde)  
**Hardware alvo:** AMD Ryzen 5 4600G (`6C/12T`, 2 CCXs: `T0..T5` e `T6..T11`) + NVIDIA GeForce RTX 5060 Ti + 24 GB RAM  
**Jogo alvo:** Arma 3 x64 (`v2.22.154220`, `ImageBase = 0x140000000`, **sem BattlEye / `-useBE=0`**)

---

## 1. Objetivo Final Indiscutível do Projeto

> **PRINCÍPIO INEGOCIÁVEL:** **REMOVER A LIMITAÇÃO DE USO DE CPU DO ARMA 3 E DISTRIBUIR O PROCESSAMENTO DA THREAD PRINCIPAL ENTRE TODOS OS NÚCLEOS/THREADS DA CPU (`6C/12T` — USAR TODO O PODER REAL DO PROCESSADOR NO JOGO).**  
> Limitar/cortar recursos (culling, caps de orçamento) é **apenas apoio secundário** — o objetivo central é **paralelização real no motor RV4 e distribuição verdadeira entre os 12 threads** para alcançar **60 FPS estáveis (`<= 16,67 ms/frame`, `p95 <= 22 ms`)** em missões pesadas com **45–60+ mods** (`100–170+ IAs`), cumprindo **4 requisitos obrigatórios**:

1. **Usar todo o poder da CPU (6 núcleos / 12 threads):** quebrar a limitação do `GJobManager` (5 workers fixos / 6 chunks estáticos gigantes) e distribuir simulação/sensores/IA pelos núcleos ociosos do Ryzen 5 4600G — seja via **Bridge Multithread Nativa no motor RV4** (expansão de workers + work-stealing + paralelização de loops sequenciais de `World::UpdateSensors`) e/ou **Multi-Core HCs automáticos no CCX1**.
2. **Universalidade total:** funcionar em **qualquer modo de jogo** (Singleplayer, Editor 3DEN, Campanha, Host LAN) e com **qualquer modpack**, sem edição manual de lista de mods nem alteração de arquivos originais do Arma 3.
3. **Estabilidade zero-crash:** toda engenharia reversa validada por assinatura de 16 bytes + proteção SEH + CTest real contra `Arma3_x64.exe`.
4. **Progresso orientado a evidência real:** cada versão medida em campo com **Benchmark A/B (`15s OFF → 15s ON`)** e sonda `[FrameBudget]`. Se uma mudança der regressão, sai fora imediatamente.

---

## 2. Evolução Empírica Validada (`v0.1.0` → `v0.7.1`)

| Versão | Marco Técnico | Resultado Empírico em Campo (Missão `[AAL]` + 46 mods) | Lição Aprendida |
| :--- | :--- | :--- | :--- |
| **`v0.1.0`–`v0.4.0`** | Arquitetura C++20, IPC Shared Memory, DX11 Overlay F9, Auto-Injeção Universal, Profiler RIP, 10 CTests | Base 100% estável; provou que a GPU fica ociosa (`d3d11 < 0,4%`) e o gargalo é 100% Thread 0 | Não gastar tempo otimizando GPU |
| **`v0.5.0`–`v0.5.2`** | Primeiros 3 hooks nativos RV4 (`PrepareRender +0x13B9280`, `UpdateEntities +0x13B3580`, `GameState::Execute +0x3603A0` com ABI de 5 args), No-Gain Rollback | Benchmark `OFF 38,0 → ON 36,8 FPS (-1,2 FPS)`; 0 crashes por 9+ min | Isolar tudo em `0xFC0` (3 cores no CCX1) **estrangulou os 9 workers nativos do RV4 + driver NVIDIA** |
| **`v0.6.0`–`v0.6.1`** | Topologia **`Core 0` exclusivo (`T0+T1`) + `0xFFC` (5 cores físicos `T2..T11`)**, 4º hook **`ScriptVM::Simulate (+0x373E20)`**, split `SQF Sched/Unsched`, fast-path `ROLLBACK`, modo Host LAN HC-only | **Benchmark `OFF 34,9 → ON 40,7 FPS (+5,8 FPS / +16,6%)`**, **p95 `38,97 → 30,65 ms (-8,32 ms / -21,3%)`** | Topologia `Core 0 + 0xFFC` + limitador de `spawn` entregou o primeiro grande salto real in-process |
| **`v0.7.0`–`v0.7.1`** | 5º hook **`cSim::DoWork (+0x1388740)`** (Virtual HC embutido), **Async `.rpt` Offload (`WriteFile`/`FlushFileBuffers` → CCX1)**, **Detector Top 5 SQF Offenders** (lendo `CallStackItem` / `RStringData` do `VMContext`) | 10+ min sem crash com `166 IAs` e `341 spawns`; provou `cSim` já roda `99,7%` paralelo (`Par=1142..2609` vs `Def=2..7`) | **Descoberta decisiva:** **`10–12 ms/frame` (50% do frame inteiro!)** são comidos por **`SQF UNSCHEDULED` (`EachFrame` / `call`)**, com **um único bloco de `8–9,5 ms` rodando em todo frame** |

---

## 3. Mapa Completo de Engenharia Reversa (`Arma3_x64.exe` v2.22)

Todos os 5 hooks abaixo estão ativos simultaneamente (`RV4 Hooks [0x1F]`) e verificados em CTest real contra o PE instalado:

| # | Bit | Função / Símbolo RV4 | RVA | Papel no A3Perf |
| :-: | :-: | :--- | :---: | :--- |
| 1 | `0x01` | `Scene::ObjectListPrepareRender` | `0x013B9280` | Culling visual puro de células 50×50 m e sombras distantes (mantém 100% da simulação e terreno) |
| 2 | `0x02` | `World::UpdateEntities` | `0x013B3580` | LOD adaptativo de som/efeitos & escudo anti-bombardeio (com fast-path 100% nativo em `ROLLBACK`) |
| 3 | `0x04` | `GameState::Execute` | `0x003603A0` | ABI 5 args (`bool __fastcall(vm, gs, maxSteps, dbg, limiter)`): timer QPC, split `Sched/Unsched` e **Top 5 SQF Offenders** |
| 4 | `0x08` | `ScriptVM::Simulate` | `0x00373E20` | Limitador adaptativo de budget `xmm2` para scripts `spawn`/`execVM` (corta picos de p95) |
| 5 | `0x10` | `cSim::DoWork` | `0x01388740` | Virtual HC embutido nos 5 workers paralelos do `GJobManager` (`0x0247B410`) |
| 6 | `0x20` | `World::TriggerMissionEventHandler` | `0x013771C0` | Isola exatamente o disparo de `EachFrame` (`eventId == 20`) sem tocar outros eventos |
| 7 | `0x40` | `EventHandlerItem::Evaluate` | `0x004CB760` | Profiler por ID + **Rate-Limiter Seletivo de `EachFrame`** com skip limpo (`GameValue nil` `+0x1D86868`) |
| — | — | `kernel32!WriteFile` / `FlushFileBuffers` | IAT/MinHook | Offload assíncrono do arquivo `.rpt` para worker thread dedicada no CCX1 (`0 ms` de stall de disco na `T0`) |

**Estruturas globais mapeadas:** `GWorld` (`0x0251EE58`), `GLandscape` (`0x02549100`), `GSoundScene` (`0x024B1490`), `GJobManager` (`0x0247B410`), `World::camFrame` (`GWorld + 0xDF0`), `RStringData` (`+0x00 refcnt`, `+0x08 len`, `+0x10 ASCII`), `VMContext::callStack` (`+0x08 ptr`, `+0x10 count`).

---

## 4. Análise de Orçamento de Frame — Onde Estamos vs. Meta de 60 FPS

Para cravar **60 FPS**, o frame inteiro na Thread 0 precisa caber em **`16,67 ms`**. Hoje, em combate pesado com 46 mods e 166 IAs (`~41 FPS = 24,0 ms/frame`), o orçamento real medido está assim:

| Fatia da Thread 0 (`T0`) | Tempo Atual Medido | Status | O que ainda pode ser ganho |
| :--- | :---: | :--- | :--- |
| **`SQF Unscheduled` (`EachFrame` / `call`)** | **`10,0 – 12,1 ms`** (**~50% do frame!**) | **Gargalo #1** | **`-6 a -9 ms`** (identificar culpados na `v0.7.1` e aplicar throttling cirúrgico de `EachFrame` na `v0.8.0`) |
| **`SQF Scheduled` (`spawn` / `execVM`)** | **`2,0 – 3,1 ms`** | Controlado (`+0x373E20`) | Já limitado adaptativamente para `1,5–2,0 ms` |
| **Motor base + Render + IA MainThread** | **`9,0 – 11,0 ms`** | Otimizado (`Core0+0xFFC`, Culling, Async `.rpt`) | **`-2 a -4 ms`** adicionais (ou `-8 ms` se usar HC opcional em batalhas 200+ IAs) |
| **TOTAL** | **`~24,0 ms` (`41 FPS`)** | — | **Meta `v0.8.0`: `~15–17 ms` (`58–65 FPS`) sem HC!** |

---

## 5. Roadmap Consistente até o Objetivo Final (`v0.7.1` → `v1.0.0`)

### Etapa 1 — `v0.7.1` (ATUAL — Diagnóstico Cirúrgico dos Vilões SQF)
- **Ação:** Testar `builds/v0.7.1/a3perf_launcher.exe` na missão pesada (`[AAL]` + 46 mods) e coletar no F9 / log (`[SQFTop]`) os **nomes exatos dos Top 5 arquivos `.sqf` / expressões** que consomem os `10–12 ms/frame` de `SQF Unscheduled`.
- **Critério de conclusão:** Lista real com os nomes exatos dos scripts/mods culpados e seus `ms/s` na Thread 0.

### Etapa 2 — `v0.8.0` (O Grande Salto In-Process: Engenharia Reversa Profunda + Throttling Cirúrgico de `SQF Unscheduled` & `EachFrame`)
- **Toolchain de Engenharia Reversa disponível na máquina:** **Ghidra 12.2 (`D:\TOOLS\ghidra_12.2_PUBLIC` com decompilador x64 nativo + JDK 25)** via **REA CLI (`rea.cmd` v6.10.1)**, além de IDA Pro / Frida se necessário.
- **Alvos de decompilação profunda em `Arma3_x64.exe` v2.22 (antes de compilar a `v0.8.0`):**
  1. **Despachante nativo de `MissionEventHandlers` (`EachFrame` / `Draw3D`)** e `GameState::Execute (+0x3603A0)` — mapear a estrutura exata do array de handlers `EachFrame` (ID, código compilado `GameDataCode`, ponteiro de string/nome) para throttlar handlers pesados **antes** mesmo de inicializar o `VMContext` (zero overhead de setup da VM!).
  2. **`World::SimulateAI (+0x13C2110)` & `AICenter` (`GWorld + 0x1828/+0x1830`)** — entender quanto da Thread 0 é gasto em `AICenter::Simulate` / `AISubgroup` / `AIBrain` e se é possível aplicar LOD temporal nativo de pensamento de IA distante (> 500 m fora de combate) sem alterar comportamento próximo.
  3. **`GLandscape::Simulate (+0x1957320)` & Raycasts / Visibilidade** — verificar se há trabalho síncrono redundante na Thread 0 passível de cache ou fatiamento seguro.
- **O que construir na `v0.8.0` (100% dentro da DLL, zero HC, zero lista de mods, qualquer modo de jogo):**
  1. **Rate-Limiter Seletivo de `EachFrame` / `SQF Unscheduled` Pesados:**
     - Permite definir no painel **F9** (ou automático sob carga `< 60 FPS`) um divisor de frequência (`1/2`, `1/3`, `1/4`) **apenas para os blocos `EachFrame` pesados** identificados (ex.: `> 2 ms/frame` que não sejam câmera/input/tiro/balística), mantendo 100% dos outros scripts em `1/1`.
     - Lista branca de segurança + toggle individual por offender direto no painel **F9** (1 clique para throttlar um mod pesado sem precisar desinstalar o mod!).
  2. **Refinamento do `No-Gain Rollback`:** considerar também o ganho de SQF/VHC separadamente do ganho de Culling Visual.
- **Meta mensurável da `v0.8.0`:** sair de `~35–41 FPS (24–28 ms)` para **`55–62+ FPS (16–18 ms)`** no Benchmark A/B em combate pesado **sem precisar de Headless Client**.

### Etapa 3 — `v0.9.0` (Tudo-em-Um dentro do `@a3perf` — Sem Launcher Externo Obrigatório)
- **O que construir:**
  1. **Modo `@a3perf` Plug-and-Play:** carregar direto como mod no Launcher oficial do Arma 3 (com interface F9 completa e organizada por abas: *Resumo & Benchmark*, *Top SQF Offenders & Limiter*, *Hooks RV4*, *CPU 12 Threads*, *Super Performance HCs*).
  2. **HCs sob demanda dentro do F9 (para batalhas extremas de 200–300+ IAs em Host LAN):** botão opcional que usa a captura automática de `-mod=...` + `Windows Job Object` direto da DLL, sem deixar processos zumbis ao fechar o jogo.

### Etapa 4 — `v1.0.0` (Release Pessoal Definitiva)
- Validação de estabilidade em sessão contínua de **60+ minutos** sem crashes.
- Limpeza final de presets (`Max FPS`, `Balanceado`, `Fidelidade`, `Super Performance`), documentação enxuta e tag `v1.0.0`.

---

## 6. Índice da Documentação do Repositório
- **Este documento (Fonte Oficial de Verdade):** [PLANEJAMENTO_MESTRE.md](PLANEJAMENTO_MESTRE.md)
- **Engenharia Reversa Profunda `v0.8.0` (IDA Pro 9.3 Hex-Rays — `EachFrame` / `EventHandlerItem`):** [ANALISE_RE_RV4_V080.md](ANALISE_RE_RV4_V080.md)
- **Guia Prático de Uso e Testes (`v0.7.1`):** [COMO_TESTAR.md](COMO_TESTAR.md)
- **Análise Técnica de Engenharia Reversa (`v0.5.3` / `v0.6.0`):** [ANALISE_RE_RV4_V053.md](ANALISE_RE_RV4_V053.md)
- **Pesquisa Virtual HC & `cSim::DoWork`:** [ULTRAPERFARMA3/PLANO_VIRTUAL_HC_IA.md](ULTRAPERFARMA3/PLANO_VIRTUAL_HC_IA.md)
- **Histórico Empírico `v0.5.0` e Fases 1–10:** [REPORT_V050.md](REPORT_V050.md) | [PLANEJAMENTO_MOD.md](PLANEJAMENTO_MOD.md)
