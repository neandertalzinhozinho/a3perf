# Planejamento Oficial Consolidado — A3Perf Universal (`v0.5.0` → `v0.6.0`)

## Decisão de Arquitetura: Pacote Único Injetado Universal
- **Formato único:** `a3perf_launcher.exe` + `a3perf_x64.dll` (gerados em pastas versionadas `builds\v0.4.0\`, `builds\v0.5.0\`, `builds\v0.6.0\`, etc.).
- **Zero configuração manual de mods:** o usuário abre o Arma 3 normalmente pelo **Launcher Oficial da Steam** com qualquer preset de mods (sem BattlEye), e o `a3perf_launcher.exe` injeta a `a3perf_x64.dll` automaticamente.
- **Universalidade total:** todos os otimizadores operam diretamente sobre as estruturas e funções nativas C++ do motor (`Arma3_x64.exe`), valendo automaticamente para qualquer mod (vanilla, ACE, CUP, AFR, Blastcore, WWII, etc.) e qualquer modo (Singleplayer, Editor, Campanha, Host LAN).

---

## Base Já Concluída e Validada (`v0.1.0` – `v0.4.0`)
- **Injetor Externo Automático** (`Injector::inject_dll` + detecção contínua de `arma3_x64.exe`).
- **`ThreadRedistributor v4` (Zero-Overhead):** trava a Main Thread real via DX11 `Present TID` (`ABOVE_NORMAL` no `T0`), mantém `HIGH_PRIORITY_CLASS` persistente no processo e direciona threads secundárias para `T2–T11` (`0xFFC`) uma vez por TID.
- **`NtSetTimerResolution(0,5 ms)`** + **DX11 `SetMaximumFrameLatency(1)`**.
- **Overlay Dear ImGui (`F9`) + IPC em memória compartilhada + Telemetria CSV (`1s`) + Profiler RIP `40 Hz` sob demanda.**
- **Endereços quentes já mapeados no `Arma3_x64.exe` (build 2.22, ImageBase `0x140000000`):**
  - `+0x360A00`: Loop interno de despacho da VM SQF (`2,5%` da Main Thread)
  - `+0x349500`: Lookup hash de variáveis SQF (`GameVarSpace`, `1,0%`)
  - `+0x13B3B00`: Loop sequencial de simulação de entidades (`World::SimulateEntities`, `vtable+0xC50`)
  - `+0x13B9580`: Loop de preparação visual / culling de cena (`World::PrepareRender`, `vtable+0x4A8` / `vtable+0x1A8`)

---

## Escopo da `v0.5.0` — Motor Injetado Universal (Mirando 60 FPS)

1. **Engenharia Reversa Cirúrgica (`Arma3_x64.exe` v2.22):**
   - Extrair limites exatos de função via tabela `.pdata` (`RUNTIME_FUNCTION`) para as funções que contêm `+0x13B3B00` (`SimulateEntities`) e `+0x13B9580` (`PrepareRender`).
   - Validar prólogo, convenção de chamada x64 (`rcx, rdx, r8, r9, xmm0..xmm3`), ponteiros de câmera/jogador e flags de entidade, com **verificação de assinatura de bytes (pattern/prolog guard)** antes de instalar qualquer hook MinHook (fail-safe: se o executável mudar em patch futuro da Steam, nunca dá crash — usa pattern scan ou desativa o hook com aviso no log).
2. **LOD Adaptativo de Simulação (`SimulateEntities`):**
   - Todas as entidades continuam vivas e simuladas, mas quando o frame time da Main Thread sobe acima da meta (`16,6 ms` = 60 FPS) — como em batalhas pesadas ou bombardeios — entidades distantes/secundárias rodam `Simulate(dt)` em frequência escalonada (`1/2`, `1/3` ou `1/4` dos frames, compensando `dt` quando aplicável ou respeitando entidades críticas/jogador/projéteis próximos em `1/1` = 100% dos frames!).
3. **Culling Visual Nativo (`PrepareRender`):**
   - Unidades distantes/fora do orçamento visual **continuam 100% simuladas**, mas pulam a submissão gráfica pesada (animação de esqueleto/malha/draw calls) respeitando raio seguro mínimo e histerese anti *pop-in*.
4. **Controles ao Vivo no `F9` e no Launcher + Teste A/B (`15s OFF → 15s ON`):**
   - Toggles independentes em tempo real para *Thread Redistributor*, *Simulation LOD* e *Visual Culling*, slider de *FPS Alvo (60 FPS)*, contadores ao vivo de entidades simuladas/poupadas/ocultadas e botão de **Benchmark A/B automático**.
5. **Saída empacotada isolada:** `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.5.0\`.

---

## Escopo da `v0.6.0` — Multi-Core HC por Clonagem Automática
- A DLL injetada lê `GetCommandLineW()` diretamente do `arma3_x64.exe` aberto pelo usuário (capturando todos os `-mod=...` do preset atual da Steam) e publica via IPC para o `a3perf_launcher.exe`.
- Com 1 clique, o launcher sobe `arma3server_x64.exe` + 1–2 HCs locais no CCX1 (`T6–T11`) clonando exatamente os mesmos mods da sessão atual para dividir a IA completa entre núcleos físicos sem nenhuma edição manual.

---

## Progresso `v0.5.0`
| Etapa | Status | Notas |
| :--- | :--- | :--- |
| 1. Consolidação do `PLANEJAMENTO_V05.md` | Concluída | Arquitetura Pacote Único Universal documentada |
| 2. Engenharia reversa `.pdata` + ASM (`+0x13B3580`, `+0x13B9280`) | Concluída | `GWorld` `+0x251EE58`, `FrameBase::pos` `+0x2C`, 14 arrays de entidades e células 50x50m mapeados |
| 3. Hooks universais (LOD de Entidades/Anti-Bombardeio + Culling Visual + CCX1 `0xFC0`) | Concluída | `rv4_controller.cpp`, `rv4_engine_hooks.cpp` (guards de assinatura + SEH) e `ThreadRedistributor v5` |
| 4. Integração UI (`F9` + Launcher) + Benchmark A/B (`15s OFF → 15s ON`) | Concluída | HUD de contagem regressiva + painel ao vivo no `F9` e `a3perf_launcher.exe` |
| 5. Testes CTest (`10/10`) + Build `builds\v0.5.0\` + GitHub | Concluída | `Phase1` a `Phase10` validados + pacote versionado em `builds\v0.5.0\` |
