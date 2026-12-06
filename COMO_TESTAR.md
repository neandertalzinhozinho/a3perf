# Como Testar o A3Perf (Build 1)

Tudo foi empacotado de forma autocontida em `d:\PROJETOS\ARMA3PERFORMANCE\dist\` — **nenhum arquivo original da sua pasta do Arma 3 foi modificado**.

> **Pré-requisito:** Rodar **sem BattlEye** (o `a3perf_launcher.exe` já passa `-useBE=0` automaticamente) e com `@CBA_A3` (já detectado automaticamente em `D:\Steam\steamapps\common\Arma 3\!Workshop\@CBA_A3`).

---

## 1. O que está pronto em `dist/`

- `dist\a3perf_launcher.exe` — Painel de controle + lançador **1-clique** (presets, monitoramento ao vivo dos 12 threads CCX0/CCX1, orquestrador de Servidor Local + HCs com Windows Job Objects).
- `dist\@a3perf\` — Pasta completa do mod pronta para uso:
  - `intercept_x64.dll` + `addons\intercept_core.pbo` (Intercept embutido, compilado para MSVC x64).
  - `intercept\a3perf_x64.dll` (plugin nativo C++20: Workers, Culling, Simulação Dinâmica, Auto View Distance, Balanceador de HCs, Comandos SQF nativos e Overlay DX11 ImGui).
  - `addons\a3perf_core.pbo` (registro automático no Intercept + função `A3Perf_fnc_runBenchmark`).
  - `presets\` (`max_fps.json`, `balanced.json`, `fidelity.json`, `multicore_hc.json`).
- `dist\benchmark\benchmark_200ai.Altis\` — Missão pronta com 2 slots de Headless Client (`HC1`, `HC2`) e benchmark automático de 208 IAs em combate por 60 s com câmera fixa.

---

## 2. Teste Rápido A — Modo Normal (Singleplayer / Editor)

1. Abra **`d:\PROJETOS\ARMA3PERFORMANCE\dist\a3perf_launcher.exe`**.
2. Escolha um preset no topo (recomendado começar com **Balanceado** ou **Max FPS**).
3. Clique em **Iniciar Jogo Normal (SP / Editor)**.
   - O launcher abre o Arma 3 sem BattlEye já com `@CBA_A3` e `@a3perf` carregados e prioridade alta.
4. Dentro de qualquer missão ou no Editor Eden:
   - Aperte **`F9`** para abrir/fechar o **Overlay ImGui in-game**.
   - Teste trocar presets no overlay (`Max FPS` / `Balanceado` / `Fidelidade`) e observe as mudanças refletindo instantaneamente na janela do `a3perf_launcher.exe` (via IPC) e vice-versa.
   - Na aba **CPU (12 Threads)**, confira o uso individual de `T00..T05` (CCX0) e `T06..T11` (CCX1).

---

## 3. Teste Rápido B — Modo Multi-Core HC (1-Clique: Divisão Real da IA nos Núcleos)

1. Abra **`d:\PROJETOS\ARMA3PERFORMANCE\dist\a3perf_launcher.exe`**.
2. Selecione o preset **Multi-Core HC** (ou ajuste *Número de HCs Locais* = `2` na aba *Configurações & Workers*).
3. Clique no botão verde **Iniciar Multi-Core HC (1-Clique: Server + HCs + Jogo)**.
   - O launcher gera automaticamente um `runtime\a3perf_server.cfg` temporário (loopback `127.0.0.1`, `BattlEye = 0`, `headlessClients[] = {"127.0.0.1"}`).
   - Sobe `arma3server_x64.exe` fixado em **CCX1 threads `6–7`**.
   - Sobe **HC1** em **CCX1 threads `8–9`** e **HC2** em **CCX1 threads `10–11`**.
   - Abre o cliente `arma3_x64.exe` em prioridade **Alta** conectando direto em `127.0.0.1:2302`.
4. No lobby do servidor local, escolha uma missão com slots de Headless Client (ex.: copie `dist\benchmark\benchmark_200ai.Altis` para sua pasta `MPMissions` ou rode sua missão co-op/Antistasi/Liberation).
5. Dentro do jogo, aperte **`F9`** → aba **Cluster HC** (ou veja na aba **Telemetria 12 Threads & Cluster HC** do launcher):
   - Confira `HC #1` e `HC #2` como **CONECTADO/ATIVO**, o número de grupos/unidades transferidos via `setGroupOwner`, e a carga distribuída nos threads `T06..T11` do Ryzen 5 4600G!
6. Quando terminar, clique em **Encerrar Sessão Local** (ou simplesmente feche o `a3perf_launcher.exe` — os *Windows Job Objects* garantem que o servidor e os HCs fechem automaticamente sem deixar processo zumbi).

---

## 4. Como Rodar o Benchmark Padronizado (200+ IAs, 60s)

- **Opção 1 (Qualquer mapa no Editor):**
  1. Coloque um soldado jogador no Editor (ex.: aeroporto de Altis) e dê **Jogar**.
  2. Abra o **Debug Console** (`Esc`) e execute:
     ```sqf
     [] spawn A3Perf_fnc_runBenchmark;
     ```
  3. Ele cria 13 grupos BLUFOR + 13 grupos OPFOR (~208 IAs) convergindo em combate, trava a câmera por 60 s e mostra FPS, ms da main thread, p95, uso da CPU, unidades ocultadas e distância de visão em tempo real.
- **Opção 2 (Missão pronta com 2 HCs):**
  - Copie a pasta `dist\benchmark\benchmark_200ai.Altis` para:
    - `Documents\Arma 3\missions\` (para testar no Editor SP), ou
    - `D:\Steam\steamapps\common\Arma 3\MPMissions\` (para testar com o modo **Multi-Core HC 1-Clique**!).

---

## 5. Comandos SQF Nativos Expostos (Offload C++)

Você pode testar diretamente no Debug Console do jogo:
- `a3perfStatus` → retorna `[fps, avgFrameMs, p95FrameMs, cpuTotalPct, unitsTracked, unitsCulled, viewDistance, roleStr]`.
- `0 call { a3perfSetPreset _this }` → troca o preset via script (`0=MaxFPS`, `1=Balanced`, `2=Fidelity`, `3=MultiCoreHC`).
- `[getPosASL player, 500] a3perfFilterRadius allUnits` → filtra unidades em raio usando o pool de workers C++.
- `[getPosASL player, 10] a3perfNearestK allUnits` → retorna as 10 unidades mais próximas ordenadas usando workers C++.

### Próximo passo opcional (Offload específico das suas missões/mods)
Se quiser que eu migre scripts pesados de alguma missão específica (ex.: Antistasi, Liberation, servidor próprio), rode o **ArmaScriptProfiler** durante a missão, salve o relatório de funções SQF mais lentas e me mande aqui que já conectamos direto na ponte C++ do `sqf_offload.cpp`.

---

## 6. Logs e Diagnóstico
- Logs da DLL (um por processo — Cliente, Servidor, HC1, HC2): `dist\@a3perf\intercept\logs\a3perf_<PID>.log`
- Log do Launcher: `dist\logs\a3perf_launcher.log`
- Configuração compartilhada: `dist\@a3perf\a3perf_config.json`
- Se o overlay `F9` não aparecer em modo *Fullscreen exclusivo*, teste em **Fullscreen Windowed (Sem Bordas)** nas opções de vídeo do Arma 3.
