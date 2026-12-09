# Mod de Performance Multi-Core — Arma 3 (`@a3perf`)

> **Status:** **Documento Histórico (Fases Iniciais `v0.1.0`–`v0.4.0`).**  
> Para o estado atual (**`v0.7.1-pre-alpha`**), mapa completo de engenharia reversa e roadmap oficial até a `v1.0.0`, consulte **[PLANEJAMENTO_MESTRE.md](PLANEJAMENTO_MESTRE.md)**.

---

## 1. Objetivo
Reduzir o gargalo da thread principal do Arma 3 e distribuir o processamento entre **todos os núcleos/threads** da CPU (**Ryzen 5 4600G — 6 núcleos / 12 threads, 2 CCXs**), com **experiência 100% automática**, sem etapas manuais, com **menu de configurações e presets**, funcionando em **Singleplayer, Editor, Host LAN / Sessão Local** (e no cliente em servidores sem BattlEye).

Medição base atual (Altis, servidor BRZ):
- Thread principal: **~82%** de um núcleo (gargalo).
- Outras threads: 15–25% cada.
- GPU: **~16%**, ociosa esperando a CPU.

---

## 2. Ambiente Verificado na Máquina
- **Workspace do projeto:** `d:\PROJETOS\ARMA3PERFORMANCE`
- **Compilador:** Visual Studio 18 Community (`C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat`, MSVC x64, C++20)
- **Git:** `C:\Program Files\Git\cmd\git.exe`
- **Arma 3:** `D:\Steam\steamapps\common\Arma 3` (`arma3_x64.exe` e `arma3server_x64.exe` presentes)
- **Pendentes de setup inicial (Fase 1):** CMake (+ Ninja se necessário) e Intercept SDK / `@Intercept Minimal`.

---

## 3. Arquitetura Híbrida (Zero Complicação)

Durante o desenvolvimento a DLL roda solta na estrutura de teste `@a3perf` (sem precisar reempacotar `.pbo` a cada compilação). Na etapa final, tudo fica pronto e empacotado em `@a3perf` para uso **sem BattlEye**.

### Componentes
1. **DLL Nativa (`a3perf_x64.dll`, C++20 / x64 / MSVC / CMake)** — carregada no processo do Arma 3 via **Intercept** (`-mod=@a3perf`):
   - **Detecção automática de contexto:** identifica sozinha se o processo é *Cliente SP*, *Editor*, *Host LAN / Sessão Local*, *Servidor Dedicado Local* ou *Headless Client* e ativa apenas os módulos pertinentes.
   - **Overlay in-game (Dear ImGui via hook DX11 `Present`):** aberto por tecla (`F9`), com seleção de presets, toggles em tempo real, telemetria de frame time (ms), FPS e gráfico dos 12 threads da CPU.
   - **Configuração persistente em JSON (`a3perf_config.json`)** sincronizada em tempo real com o App Externo via IPC (memória compartilhada + eventos/versão atômica).
2. **App Externo Leve (`a3perf_launcher.exe`, C++20 / Win32 / DX11 + Dear ImGui):**
   - Painel de controle com presets, gráficos em tempo real dos 12 threads, status da DLL/HCs e logs.
   - **Lançador 1-clique Multi-Core Local:** sobe `arma3server_x64.exe` + 1–2 Headless Clients (`-client -connect=127.0.0.1`) + `arma3_x64.exe` conectando automaticamente na sessão local.
   - Aplica **afinidade de CPU por CCX** e prioridade via Win32 API (`SetProcessAffinityMask`, `SetPriorityClass`) e usa **Windows Job Objects** (`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`) para encerrar servidor e HCs automaticamente caso o jogo feche ou dê crash.

---

## 4. Regra Central de Threading (Dentro da DLL)
O motor RV4 só aceita chamadas da thread principal. A DLL opera em **3 estágios assíncronos**:
1. **Snapshot (Main Thread, baixo custo):** copia apenas os dados necessários (posições, grupos, estados, câmera) para buffers *double-buffered*.
2. **Processamento (Pool de Workers — núcleos livres):** cálculos de oclusão, distâncias, simulação dinâmica, balanceamento de HC e offloading de lógica rodam em paralelo fora da thread principal.
3. **Aplicação (Main Thread com budget rígido por frame, padrão `0,5 ms`):** consome a fila de comandos e aplica apenas o *diff* entre o frame anterior e o atual.

---

## 5. Modos de Operação Automáticos e Presets

| Situação detectada | Módulos ativos automaticamente |
| :--- | :--- |
| **Sessão Local Multi-Core / LAN (1-clique via App)** | Orquestrador de HCs (divide IA nativa entre núcleos) + Workers no Cliente (Culling, Simulação Dinâmica, Auto View Distance) + Afinidade CCX. |
| **Singleplayer Puro / Editor Direto** | Workers no Cliente (Culling/Oclusão, Simulação Dinâmica, Auto View Distance, Offload de Scripts) + Afinidade/Prioridade CCX. |
| **Servidor Online (sem BattlEye)** | Workers no Cliente (Culling local, Auto View Distance) — Orquestrador de HC fica inativo automaticamente (IA pertence ao servidor remoto). |

### Presets Prontos
- **Máximo FPS (Competitivo):** Culling agressivo, Auto View/Object Distance mirando FPS alvo, simulação dinâmica agressiva, budget `0,4 ms`.
- **Balanceado (Padrão):** Culling com histerese anti *pop-in*, simulação dinâmica equilibrada, Auto View Distance suave, budget `0,5 ms`.
- **Fidelidade Visual:** Culling apenas para unidades distantes/totalmente ocluídas, sem corte agressivo de distância de visão.
- **Multi-Core HC (Solo/LAN):** 2 HCs locais + balanceamento contínuo de grupos por carga/FPS + perfil balanceado no cliente.
- **Custom:** Sliders/toggles individuais persistidos em `a3perf_config.json`.

---

## 6. Módulos Técnicos

### Módulo 1 — Orquestrador de Headless Client Local
- Sobe `arma3server_x64.exe` + 1 ou 2 HCs (`-client -connect=127.0.0.1`) automaticamente pelo `a3perf_launcher.exe`.
- **Afinidade no Ryzen 5 4600G (2 CCXs: `0–5` e `6–11`):**
  - Cliente (`arma3_x64.exe`): CCX0 (`0–5`) ou livre (configurável), `HIGH_PRIORITY_CLASS`.
  - Servidor local: threads `6–7` (CCX1).
  - HC1: threads `8–9` (CCX1).
  - HC2: threads `10–11` (CCX1).
- **Balanceamento (servidor na DLL):** distribui grupos de IA via `setGroupOwner` considerando contagem de unidades, distância do jogador e carga/FPS de cada HC, com rebalanceamento contínuo e cooldown anti-oscilação.

### Módulo 2 — Culling, Oclusão e LOD Local (Workers no Cliente)
- Cache incremental de heightmap do terreno + AABBs simples de prédios próximos.
- Raycast de oclusão em paralelo nos workers; aplicação de `hideObject` local (apenas diff) com histerese temporal/espacial e raio mínimo de segurança contra inimigos invisíveis em combate próximo.

### Módulo 3 — Simulação Dinâmica & Auto View Distance
- Workers avaliam distância, visibilidade e atividade de combate de grupos/veículos e alternam `enableSimulation` / `enableDynamicSimulation` em lote no budget.
- Controlador suave ajusta `setViewDistance` / `setObjectViewDistance` quando o frame time da main thread excede o alvo do preset.

### Módulo 4 — Offload de Scripts SQF (Framework Nativo)
- Ponte nativa via Intercept expondo funções C++ de alta performance executadas nos workers (busca espacial, filtragem de grupos/unidades, cálculo de visibilidade/distância em lote) para substituir loops SQF pesados (`while {true}`, `forEach`), pronta para expandir após profiling das missões do usuário com *ArmaScriptProfiler*.

### Módulo 5 — Interface Híbrida, Telemetria e Empacotamento
- Overlay ImGui (`F9`) na DLL via hook DX11 `Present` + App Externo (`a3perf_launcher.exe`) sincronizados via IPC.
- Telemetria em tempo real: tempo da main thread (ms), FPS (cliente, servidor, HCs), uso individual dos 12 threads (`NtQuerySystemInformation`) e uso de GPU.
- Empacotamento final da primeira build testável em `@a3perf/` + guia `COMO_TESTAR.md`.

---

## 7. Fases de Desenvolvimento e Critérios de Validação

### Fase 1 — Base, Toolchain, Intercept e Telemetria
- [x] Garantir CMake/Ninja e MSVC x64 funcionando em linha de comando.
- [x] Estruturar repositório (`src/dll`, `src/launcher`, `src/common`, `tests`, `mod/@a3perf`).
- [x] Integrar **Intercept SDK** + plugin mínimo (`a3perf_x64.dll`) com `on_frame`, detecção de papel (Cliente/Servidor/HC) e logger em arquivo.
- [x] Implementar coletor de telemetria (frame time em ms + uso por núcleo/thread via `NtQuerySystemInformation`).
- **Validação obrigatória:** compilar em Release x64 sem erros, validar exports da DLL (`dumpbin /exports`), rodar teste automatizado da telemetria de CPU (12 threads) e verificar estrutura mínima do `@a3perf`.

### Fase 2 — Job System, Presets JSON e Canal IPC
- [x] Implementar pool de worker threads (C++20, shutdown limpo, afinidade configurável).
- [x] Implementar buffers *double-buffered* de snapshot e fila de aplicação com budget rígido (`0,5 ms`).
- [x] Implementar serialização de presets (`a3perf_config.json`) e memória compartilhada IPC (`a3perf_ipc`) entre DLL e App Externo.
- **Validação obrigatória:** suíte de testes automatizados (CTest / executável de teste) validando: paralelismo real nos workers, respeito ao budget de tempo da fila, carga/salvamento de todos os presets e sincronização bidirecional via IPC entre dois processos.

### Fase 3 — Interface Híbrida (Overlay ImGui DX11 + App Externo)
- [x] Implementar hook DX11 `Present` / `ResizeBuffers` + WndProc (toggle `F9`, captura segura de mouse/teclado) na DLL com Dear ImGui.
- [x] Implementar `a3perf_launcher.exe` (Win32 + DX11 + ImGui) com seleção de presets, toggles, visualização dos 12 threads, status IPC e configuração de caminho do Arma 3.
- **Validação obrigatória:** compilar ambos sem erros; testar inicialização/render/fechamento limpo do `a3perf_launcher.exe` e testar o hook DX11 + Overlay ImGui em um executável harness DX11 local (validando `Present`, toggle, edição de preset e sync IPC com o launcher).

### Fase 4 — Orquestrador de Headless Client Local (1-Clique)
- [x] Implementar no `a3perf_launcher.exe` o gerenciador de sessão Multi-Core: gera config mínima temporária do servidor local (`127.0.0.1`), sobe `arma3server_x64.exe` + 1–2 HCs + cliente com **Windows Job Objects** e aplica afinidade CCX (`6–7`, `8–9`, `10–11`) e prioridade.
- [x] Implementar na DLL (modo Servidor) descoberta de HCs, métrica de carga/FPS via IPC/network, distribuição via `setGroupOwner` e rebalanceamento contínuo com histerese/cooldown.
- **Validação obrigatória:** testes unitários do algoritmo de balanceamento/rebalanceamento; teste de integração do gerenciador de processos (verificando criação com Job Object, aplicação real de `SetProcessAffinityMask` / `SetPriorityClass` e encerramento automático dos processos filhos ao fechar o pai).

### Fase 5 — Culling e Oclusão em Workers (Cliente)
- [x] Implementar grade/cache incremental de heightmap + estrutura espacial (grid/BVH leve) de AABBs de prédios.
- [x] Implementar raycast de oclusão nos workers, histerese anti *pop-in*, raio mínimo de segurança e geração de *diff* para `hideObject` local na fila com budget.
- **Validação obrigatória:** testes automatizados com terreno sintético + obstáculos AABB comprovando detecção correta de oclusão, histerese, zero vazamento de memória e performance em paralelo para 500+ unidades abaixo de 1 ms em workers.

### Fase 6 — Simulação Dinâmica & Auto View Distance
- [x] Implementar avaliação em workers de distância, visibilidade e combate para `enableSimulation` / `enableDynamicSimulation` em lote no budget.
- [x] Implementar controlador suave de `setViewDistance` / `setObjectViewDistance` guiado pelo frame time da main thread e parâmetros do preset.
- **Validação obrigatória:** testes automatizados do controlador dinâmico (simulação de picos de frame time -> redução suave e recuperação sem oscilação) e das regras de simulação dinâmica.

### Fase 7 — Framework de Offload de Scripts SQF
- [x] Expor funções nativas via Intercept (consultas espaciais/filtragem em lote executadas nos workers) e incluir script SQF de integração opcional + instruções de coleta com *ArmaScriptProfiler* para os mods/missões específicas do usuário.
- **Validação obrigatória:** compilar integração Intercept/SQF sem erros, validar registro de comandos nativos e testes unitários das funções espaciais em C++.

### Fase 8 — Build Integrada, Empacotamento `@a3perf` e Guia de Testes
- [x] Montar a estrutura final pronta para teste em `dist/@a3perf` (e `dist/a3perf_launcher.exe`, presets padrão, `mod.cpp`, dependências do Intercept documentadas/incluídas).
- [x] Criar missão de benchmark pronta (`benchmark_200ai.Altis` ou script de editor pronto para colar/carregar) + `COMO_TESTAR.md` passo a passo para o usuário testar em 2 minutos ao voltar ao PC.
- [x] Executar suíte completa de testes automatizados + verificação final de binários, dependências DLL (`dumpbin /dependents`) e integridade do pacote.

---

## 8. Progresso e Validação por Fase (Diário Vivo)

| Fase | Status | Build | Testes / Validação | Notas |
| :--- | :--- | :--- | :--- | :--- |
| Fase 1 — Base, Toolchain, Intercept e Telemetria | Concluída | Release x64 OK (`intercept_x64.dll`, `intercept_client.lib`, `a3perf_x64.dll`) | `Phase1_Telemetry` PASS (12 threads via `NtQuerySystemInformation`, carga real no core 0, `FrameTimeTracker`, logger); `dumpbin /exports` (12 exports Intercept); `dumpbin /dependents` (`KERNEL32.dll`, `ntdll.dll`); `a3perf_core.pbo` empacotado | CMake 3.31.6 + Ninja 1.12.1 portáteis em `tools/`; CRT estático `/MT` |
| Fase 2 — Job System, Presets JSON e IPC | Concluída | Release x64 OK (`a3perf_common`, `a3perf_x64.dll`, `test_phase2_jobs_ipc`) | `Phase2_Jobs_IPC` PASS (4 workers paralelos reais, `DoubleBuffer` sem race, `BudgetedCommandQueue` 0.5 ms executou 4/40 e deferiu 36, 4 presets JSON round-trip, IPC bidirecional real entre 2 processos) | Seqlock lock-free em memória compartilhada `Local\A3Perf_SharedState_v1` |
| Fase 3 — Interface Híbrida (Overlay + Launcher) | Concluída | Release x64 OK (`a3perf_x64.dll`, `a3perf_launcher.exe`, `imgui_dx11`, `minhook`) | `Phase3_DX11_Overlay_And_Launcher` PASS (20 frames interceptados no hook DX11 `Present` + Overlay ImGui visível + `ResizeBuffers` 800x600 + sync de preset Overlay→IPC + `a3perf_launcher.exe --smoke-test` exit 0) | Tema tático escuro; toggle `F9`; visualização separada CCX0 (`0–5`) vs CCX1 (`6–11`) |
| Fase 4 — Orquestrador de HC Local (1-Clique) | Concluída | Release x64 OK (`hc_balancer`, `process_manager`, `hc_runtime`, `a3perf_x64.dll`, `a3perf_launcher.exe`) | `Phase4_HC_Orchestrator` PASS (LPT 18/18 grupos `56.0` vs `54.0`, rebalanceamento por estresse de FPS 18→50, máscaras CCX1 reais no SO `0x300`/`0xC00` + `ABOVE_NORMAL`, encerramento automático via Job Object) | Criação `CREATE_SUSPENDED` → Job Object + Afinidade + Prioridade → `ResumeThread` |
| Fase 5 — Culling e Oclusão em Workers | Concluída | Release x64 OK (`culling_engine`, `culling_runtime`, `a3perf_x64.dll`) | `Phase5_Culling` PASS (terreno + AABB parede + distância + histerese assimétrica 4 frames hide / 1 frame unhide imediato + pruning sem leak + **0,199 ms** em paralelo para 600 unidades) | Streaming incremental de 16 amostras heightmap/tick + grid espacial 64 m para prédios |
| Fase 6 — Simulação Dinâmica & Auto View Distance | Concluída | Release x64 OK (`dyn_sim_engine`, `dynsim_runtime`, `a3perf_x64.dll`) | `Phase6_DynSim_AutoVD` PASS (raios infantaria/veículo/aéreo + proteção jogador + grace combate 30 s + histerese espacial + Auto VD reduz 2000→800 m em pico 32 ms, zero oscilação na deadband e recupera suavemente para 1250 m em 10 ms) | Quantização em passos de 25 m para evitar spam de `setViewDistance` |
| Fase 7 — Framework de Offload de Scripts SQF | Concluída | Release x64 OK (`spatial_offload`, `sqf_offload`, `a3perf_x64.dll`) | `Phase7_SQF_Offload` PASS (`filter_within_radius` 2000 pts em 0,978 ms, `nearest_k` 2000 pts em **0,060 ms**, `batch_min_distance` 10.000 pares em **0,020 ms**, `cluster_density` OK) | 4 comandos nativos SQF via Intercept (`a3perfStatus`, `a3perfSetPreset`, `a3perfFilterRadius`, `a3perfNearestK`) + `A3Perf_fnc_runBenchmark` |
| Fase 8 — Empacotamento `@a3perf` & Guia de Testes (`v0.1.0`) | Concluída | Release x64 OK (`dist/@a3perf`, `dist/a3perf_launcher.exe`, `intercept_core.pbo`, `a3perf_core.pbo`, 4 presets JSON, missão `benchmark_200ai.Altis`) | **7/7 CTest PASS (100%)** em 1,59 s + `a3perf_launcher.exe --smoke-test` PASS (exit 0) + `dumpbin /dependents` limpo (zero dependência de VCRUNTIME) | Primeira base funcional completa |
| Fase 9 — Auto-Injeção Universal, `MainThreadProfiler` & `ThreadRedistributor v4` (`v0.2.0`–`v0.4.0`) | Concluída | Release x64 OK (`injector.cpp`, `main_thread_profiler.cpp`, `dllmain.cpp` standalone, `builds\v0.4.0\`) | **9/9 CTest PASS (100%)** + validação real em batalha com 50+ mods: FPS subiu de `28–32 FPS` para `38,9–47,1 FPS`; stutter de `SuspendThread` eliminado (profiler *opt-in* no `F9`); `NtSetTimerResolution(0,5 ms)` + DXGI latency `1` | Funciona direto com o Launcher Oficial da Steam sem editar presets de mods; pastas versionadas `builds\vX.Y.Z\` |
| Fase 10 — Hooks Nativos RV4 (Culling Visual + LOD Anti-Bombardeio + CCX1 `0xFC0` + Benchmark A/B) (`v0.5.0`) | Concluída | Release x64 OK (`rv4_controller.cpp`, `rv4_engine_hooks.cpp`, `ThreadRedistributor v5`, `builds\v0.5.0\`) | **10/10 CTest PASS (100%)** em 3,13 s (incluindo verificação PE real contra `Arma3_x64.exe` v2.22 em disco) + `builds\v0.5.0\a3perf_launcher.exe --smoke-test` PASS | Hooks seguros com guardas de assinatura + SEH em `Scene::ObjectListPrepareRender` (`+0x13B9280`) e `World::UpdateEntities` (`+0x13B3580`), isolamento L3 CCX1 (`0xFC0`) e Benchmark A/B `15s OFF → 15s ON`. Ver [PLANEJAMENTO_V05.md](PLANEJAMENTO_V05.md) |

---

## 9. Próxima Fase Planejada (`v0.6.0`) e Limites Conhecidos
- **Próxima entrega (`v0.6.0` — ver [PLANEJAMENTO_V05.md](PLANEJAMENTO_V05.md)):** Clonagem automática da linha de comando `-mod=...` via `GetCommandLineW()` do processo `arma3_x64.exe` injetado para subir HCs locais no CCX1 (`T6–T11`) com 1 clique sem precisar configurar mods manualmente.
- Requer execução **sem BattlEye** (`-useBE=0` / caixa BattlEye desmarcada no Launcher da Steam).
- Todos os hooks nativos do motor possuem verificação estrita dos bytes de prólogo e offsets RIP-relative (`verify_rv4_v222_image`), desativando-se automaticamente com aviso no log caso uma atualização futura do Arma 3 altere o binário.
