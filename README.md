# A3Perf (`@a3perf`) — Arma 3 Multi-Core Performance Mod

Mod nativo em **C++20 (x64 / MSVC / Intercept)** + **App Externo (`a3perf_launcher.exe`)** para aliviar a thread principal do Arma 3 e distribuir carga entre todos os núcleos/threads da CPU (otimizado inicialmente para Ryzen 5 4600G — 6C/12T, 2 CCXs), rodando **sem BattlEye**.

> **Status:** `v0.1.0-pre-alpha` (Experimental — Build 1 pronta para testes).

## O que está incluído na Build `v0.1.0-pre-alpha`
- **`@a3perf` (Mod completo e autocontido com Intercept embutido):**
  - `a3perf_x64.dll` (plugin Intercept C++20, zero dependência de VCRUNTIME)
  - `intercept_x64.dll` + `intercept_core.pbo` + `a3perf_core.pbo`
  - **Overlay in-game Dear ImGui (`F9`)** via hook DX11 `Present`/`ResizeBuffers`
  - **Worker Pool multi-core** com *double-buffered snapshots* e fila de aplicação com budget rígido (`0,5 ms/frame`)
  - **Culling & Oclusão em Workers:** heightmap incremental + AABBs de prédios em grid espacial + histerese assimétrica anti *pop-in*
  - **Simulação Dinâmica & Auto View Distance** suave sem oscilação
  - **Orquestrador de Headless Clients (HC) Locais:** balanceamento LPT via `setGroupOwner` + rebalanceamento contínuo por FPS/carga
  - **4 comandos SQF nativos:** `a3perfStatus`, `a3perfSetPreset`, `a3perfFilterRadius`, `a3perfNearestK`
- **`a3perf_launcher.exe`:**
  - Painel desktop Win32 + DX11 + Dear ImGui sincronizado em tempo real com a DLL via memória compartilhada (IPC)
  - **1-Clique Multi-Core HC:** sobe `arma3server_x64.exe` (`CCX1 6–7`) + 2 HCs (`CCX1 8–9`, `10–11`) + cliente (`HIGH_PRIORITY_CLASS`) gerenciados via **Windows Job Objects** (`KILL_ON_JOB_CLOSE`)
- **Benchmark padronizado:** `benchmark_200ai.Altis` (208 IAs em combate, câmera fixa, 60 s, 2 slots HC)

## Documentação
- Planejamento técnico e diário de validação por fase: [PLANEJAMENTO_MOD.md](PLANEJAMENTO_MOD.md)
- Guia passo a passo de teste: [COMO_TESTAR.md](COMO_TESTAR.md)

## Requisitos para Uso
- Arma 3 x64 **sem BattlEye** (`-useBE=0`)
- `@CBA_A3` (detectado automaticamente pelo launcher se estiver em `!Workshop\@CBA_A3`)
