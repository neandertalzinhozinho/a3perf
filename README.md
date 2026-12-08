# A3Perf (`@a3perf`) — Arma 3 Multi-Core & RV4 Engine Performance Optimizer

Otimizador nativo em **C++20 (x64 / MSVC / MinHook / DX11 Dear ImGui)** + **Command Center Externo (`a3perf_launcher.exe`)** projetado para eliminar o gargalo single-thread da Main Thread do Arma 3 (v2.22, **sem BattlEye**) e distribuir carga entre os CCXs da CPU (otimizado para **AMD Ryzen 5 4600G — 6C/12T, 2 CCXs** + **RTX 5060 Ti**), mirando **60 FPS estáveis** em batalhas massivas com dezenas de mods.

> **Status Atual:** **`v0.5.0-pre-alpha`** — Pacote Único Universal auto-injetável empacotado em [`builds/v0.5.0/`](file:///d:/PROJETOS/ARMA3PERFORMANCE/builds/v0.5.0/) (**10/10 suítes CTest aprovadas**).

---

## Destaques da Arquitetura (`v0.5.0`)

- **Auto-Injeção Universal (Zero Edição de Mods):**
  - Abra o Arma 3 normalmente pelo **Launcher Oficial da Steam** com qualquer preset de 50+ mods (com BattlEye desligado). O `a3perf_launcher.exe` detecta `arma3_x64.exe` e injeta a `a3perf_x64.dll` automaticamente.
- **Culling Visual Nativo no Motor RV4 (`Scene::ObjectListPrepareRender` `+0x13B9280`):**
  - Desacopla visibilidade gráfica da simulação: **100% das unidades, veículos, tiros, triggers e o terreno/montanhas continuam ativos e simulados**, enquanto células 50×50 m de objetos e cascatas de sombras distantes deixam de gerar draw calls na Main Thread (`T0`), com raio seguro mínimo e histerese `±18 m` anti-*flicker*.
- **LOD Adaptativo de Entidades & Escudo Anti-Bombardeio (`World::UpdateEntities` `+0x13B3580`):**
  - Mantém o jogador, veículos primários/mísseis e o combate próximo (`<= 200 m`) em **`1/1` (full-rate)**, aplicando *time-slicing* (`2x`/`4x` com `dt` compensado) em entidades distantes e no **frame 0** de surtos de explosões/bombardeios.
- **Isolamento Exclusivo de Cache L3 no CCX1 (`ThreadRedistributor v5` — `0xFC0`):**
  - Fixa a Main Thread real (identificada pelo DX11 `Present TID`) em `T0` (`ABOVE_NORMAL`, processo `HIGH_PRIORITY_CLASS`, timer NT `0,5 ms`) e isola todas as threads secundárias no **CCX1 (`T6–T11`, máscara `0xFC0`)**, dedicando 100% do cache L3 do **CCX0** à Main Thread.
- **Overlay In-Game (`F9`) & Benchmark A/B Automático (`15s OFF → 15s ON`):**
  - Painel tático Dear ImGui dentro do jogo sincronizado via memória compartilhada (`Local\A3Perf_SharedState_v2`) com o `a3perf_launcher.exe`, telemetria CSV de 1s, Profiler RIP de 40 Hz sob demanda e botão **Benchmark A/B (30s)** de 1 clique.
- **Builds Versionadas Isoladas:**
  - Cada versão é empacotada em sua própria pasta (`builds\v0.4.0\`, `builds\v0.5.0\`, etc.) via `tools\package_dist.ps1 -Version "vX.Y.Z"`.

---

## Documentação do Projeto
- **Planejamento Consolidado `v0.5.0` → `v0.6.0` (Engenharia Reversa RV4 & Roadmap):** [PLANEJAMENTO_V05.md](PLANEJAMENTO_V05.md)
- **Histórico Completo de Arquitetura e Validação por Fase (`Fase 1` a `Fase 10`):** [PLANEJAMENTO_MOD.md](PLANEJAMENTO_MOD.md)
- **Guia Prático de Uso, Benchmark A/B e Diagnóstico (`v0.5.0`):** [COMO_TESTAR.md](COMO_TESTAR.md)

## Requisitos
- Windows 10/11 x64 + Arma 3 x64 (v2.22) **sem BattlEye** (desative a caixa BattlEye no Launcher da Steam).
