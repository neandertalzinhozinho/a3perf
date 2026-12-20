# Estado atual

## Marco v0.9.29-legacy (Suporte Arma 3 `2.22.154258` + Adaptação Universal de CPU + Organização Legacy, 19/12/2026) — Versão Estável Publicada

- **Suporte nativo à build `2.22.154258` (`profiling` branch):** tabela completa `rv4_v258` em [rv4_controller.hpp](src/common/include/a3perf/rv4_controller.hpp) / [rv4_controller.cpp](src/common/src/rv4_controller.cpp) / [rv4_engine_hooks.cpp](src/dll/rv4_engine_hooks.cpp) (mantendo compatibilidade integral com `2.22.154245`). Corrigido o overload `NetAddrSetIpv4` de 16 bytes (`0x003B1570`, evitando `0xc0000409` ao clicar na missão) e ampliado `ipv6_mapped[32]`.
- **Adaptação Universal de CPU (`CpuTopology`):** novo módulo [cpu_topology.hpp](src/common/include/a3perf/cpu_topology.hpp) / [cpu_topology.cpp](src/common/src/cpu_topology.cpp) usando `GetLogicalProcessorInformationEx` (`RelationProcessorCore` + `RelationCache` L3) para se adaptar automaticamente a qualquer CPU Windows sem hardcodes de `0x3F`/`0xFC0`/`-cpuCount=5`:
  - **AMD Multi-CCX / Multi-CCD** (4600G, 3600, 5900X, 7950X3D): prioriza o CCD de maior cache L3 (3D V-Cache) para o Host e isola Workers nos demais domínios.
  - **AMD Single-CCX / 3D V-Cache** (5800X3D, 5700X3D, 7800X3D, 9800X3D, 5600X): particiona por núcleos físicos inteiros aproveitando **100% dos threads** (ex.: 5800X3D `8C/16T` → `Host 12T 0x0FFF | Workers 4T 0xF000`, `-cpuCount=8`).
  - **Intel Híbrido (P-Cores + E-Cores):** fixa o jogo nos P-Cores e isola Workers nos E-Cores.
  - **CPUs pequenas (`<= 4T`) e RAM Guard (`<= 12 GiB`):** desativa isolamento rígido / spawn excessivo para evitar *starvation* ou OOM.
- **Auto-detecção da instalação do Arma 3:** `detect_arma3_install_dir()` consulta o Registro do Windows e `libraryfolders.vdf` da Steam automaticamente no primeiro boot do Launcher.
- **Organização do Repositório Legacy:** documentos históricos movidos para `docs/archive/`, [README.md](README.md) reescrito como guia completo de uso, arquitetura e compilação.
- **Validação offline (`build_v0928`):** compilação Release limpa (`0` erros), `test_phase4_hc_orchestrator` validou 7 topologias de CPU + host real (`1-CCX 8C/16T, Host 12T 0xFFF | Workers 4T 0xF000`), e `tools/smoke_offline.ps1` **PASS (`10/10` CTests em `3,80 s`, `0` falhas)**.

## Marco v0.9.28 (Correções Definitivas Fases 1–3 pós-teste real `a3perf_4452.log`, 15/12/2026) — Build anterior publicada

- **Fase 1 (Visual PID real + 0 `[WRN]` no `CPUUnlock`):**
  - `seh_tick_visual_pid` em [rv4_engine_hooks.cpp](src/dll/rv4_engine_hooks.cpp) agora lê os valores ativos reais em `*(float*)(exe_base + 0x258E4FC)` (`ObjectViewDistance`) e `*(float*)(exe_base + 0x258E508)` (`ShadowDistance`), com fallback para `GWorld+0x372C`/`+0x3730` se os globais forem `<= 0` (pois `GWorld+0x372C`/`+0x3730` ficam `0.0f` até um script escrever neles, provado em `0x13A4370.c:24`).
  - Publica **sempre** `pid_obj_vd_m` e `pid_shd_vd_m` com os metros reais (inclusive dentro da deadband quando `pid.changed == false`), eliminando `PID(Obj=0m Shd=0m)` no `[Telemetry]`; quando `pid.changed == true`, grava `GWorld+0x372C`/`+0x3730` e propaga via `0x13A4370(gworld)` e `0x08CADC0(0x258E4F8, shd_vd)` sob SEH sem nunca tocar `TerrainViewDistance` (`+0x3724`/`0x258E4F8`).
  - `try_unlock_gjobmanager_once` silencia o falso `[WRN][CPUUnlock]` quando `active_workers >= 4` (dimensionamento intencional `-cpuCount=5` pré-boot na CCX0), registrando `[INF][CPUUnlock] Pre-Boot CCX0 Ativo`.
- **Fase 2 (DualRoute Classificador SP/MP + Sanitização de Template):**
  - `classify_mission_for_dedicated` em [rv4_controller.cpp](src/common/src/rv4_controller.cpp) agora aceita `world_mode == 0 || world_mode == 1` (Menu Intro ativo no fundo do Lobby MP) e `max_players == 0 || max_players > 1` (`MissionHeader` ainda não parseado no momento de `SelectMission`), rejeitando `world_mode == 2` (SP estrito), `max_players == 1` (ou `< 0`), `campaign_dir` não-vazio, template vazio ou `__cur_sp`/`tempMissionSP`.
  - `ProcessManager::sanitize_mission_template` em [process_manager.cpp](src/common/src/process_manager.cpp) limpa aspas, prefixo de caminho e sufixo `.pbo` (case-insensitive) antes de gravar `template = "..."` em `a3perf_server.cfg`, mantendo o fallback seguro para `Host+HC` em 12 s.
- **Fase 3 (Frustum 6-Planos 1:1 com `0x0FAF560.c`/`0x0FAE450.c` + Autovalidação Runtime):**
  - `compute_frustum_clip_mask` / `is_sphere_outside_frustum` em [rv4_controller.cpp](src/common/src/rv4_controller.cpp) replicam exatamente a ordem e os bits de `0x0FAF560.c` (`Camera+0x1E8..0x244` = Right `0x08`, Left `0x04`, Bottom `0x20`, Top `0x10`, Near `0x01`, Far `0x02`, normais para dentro, fora iff `dot(pos, n) + d <= -r`).
  - `validate_frustum_planes` em `seh_read_camera_pos` valida em runtime as normais e testa `+25 m` à frente (dentro) e `-25 m` atrás (fora) contra `cam_pos (+0x2C)` e `cam_dir (+0x20)`, descartando planos zerados/invertidos/desalinhados em telas de menu/loading e preservando 60 Hz 100% para entidades visíveis `<= 300 m`.
- **Invariantes mantidos:** zero hook/cap em `0x0040B0C0`, zero `EXP-1`, zero filtro no batch `0x13B1E90` (`uVSs`), instalação do Arma 3 intocada e jogo fechado.
- **Build, pacote e validação offline:** Release limpa em `build_v0928` (`62/62` alvos, `-j 4`, `1m12s`), empacotada em `builds/v0.9.28/`:
  - `a3perf_launcher.exe` SHA-256 `CA3ECB0D8808151C286D718280A01CC56FF4AFE4BAE366E1036683CBD9EBD1F9`
  - `a3perf_x64.dll` e `@a3perf/intercept/a3perf_x64.dll` SHA-256 `258EB86F0B35B107EFA394A045BBB239FB6B34E0E1EA5A10DEBC9F7146E49BC9`
  - `@a3perf/intercept_x64.dll` SHA-256 `4BA3E5E10AA2BDA3AE9BC27D8C48C973BA6BDDA290B8390D87792F03543ABF44`
  - `@a3perf/mod.cpp` SHA-256 `B2A3A02D8C08E81712C4335B78E4B128C52E6DDF8DA306E54B2D621297F39022`
- **Testes offline:** `powershell -ExecutionPolicy Bypass -File tools/smoke_offline.ps1 -BuildDir build_v0928` → **`10/10` CTests PASS** (`4,60 s`), 2 suítes PowerShell PASS, 0 falhas. Aguardando auditoria independente (`v0928-verifier`).

## Marco v0.9.27 (Plano RE Embarcado Universal 60 FPS — Fases 1, 2 e 3, 14/12/2026) — Build anterior testada ingame (`a3perf_4452.log`)

- **Fase 1 (Pre-Boot CCX0 + Visual PID Governor):** cliente iniciado com `-cpuCount=5` pré-boot no CCX0 (`0x3F`, T0–T5) sem alterar `GetWorkerCount (0x0040B0C0)` em runtime; `seh_tick_visual_pid` na Main Thread (`on_present_frame`, rate-limit >= 500 ms) ajusta dinamicamente apenas `ObjectViewDistance` (`GWorld+0x372C`, propagado via `0x13A4370`) e `ShadowDistance` (`GWorld+0x3730`, propagado via `0x08CADC0` em `0x258E4F8`), sem nunca tocar `TerrainViewDistance` (`+0x3724`) e desativando `DynSimRuntime::auto_vd_enabled` quando o Visual PID está ativo.
- **Fase 2 (Ponte Dedicated Transparente SP/MP — Dual-Route `DedicatedCCX1`):** hook `NetworkManager::SelectMission (0x0E0B960)` captura `*a3+0x10`/`*a6+0x10` sob SEH antes da chamada original (ABI *callee-destroys*), classifica o cenário via `classify_mission_for_dedicated` (`GWorld+0x1BE8`, `GCampaignDir 0x2562E40`, `MissionHeader+0x20` via `0x0E09150`) e solicita `DedicatedCCX1` no CCX1 (ou fallback seguro `Host+HC`). Quando pronto, executa redirect `NetworkManager::Done (0x0E06910)` + `ConnectCmdLine (0x1679BA0)` com `NativeStaticRString` imortal (`"127.0.0.1"`, `ref_count=0x1000000`) e `null_pass=nullptr` (timeout 12 s → fallback `Host+HC`).
- **Fase 3 (Frustum 6-Planos LOD em `Entity::SimulateStep`):** `seh_read_camera_pos` copia sob SEH os 6 planos do frustum da câmera (`Camera+0x1E8..0x244`, 24 floats validados com `std::isfinite`) em `on_present_frame`; `hooked_entity_sim_step (0x10F89D0)` avalia `is_sphere_outside_frustum(..., 8.0f)` por entidade com bolha de segurança `<= 40 m` em 60 Hz fora do frustum, preservando `0x13B1E90` (`uVSs`) e `EXP-1` intocados.
- **Build, pacote e validação offline:** Release limpa em `build_v0927` (`62/62` alvos, `-j 4`), empacotada em `builds/v0.9.27/`:
  - `a3perf_launcher.exe` SHA-256 `8F2E33C1FDF66B0570FCC2CC31A9A464DF28BCEFE5CE142BE0FD280051A80E3F`
  - `a3perf_x64.dll` e `@a3perf/intercept/a3perf_x64.dll` SHA-256 `78A3FCE85D0C8C0AA4A39755820D87F6CCB10AF90827ECD2A60DA6F5CDFFE0E2`
  - `@a3perf/intercept_x64.dll` SHA-256 `4BA3E5E10AA2BDA3AE9BC27D8C48C973BA6BDDA290B8390D87792F03543ABF44`
  - `@a3perf/mod.cpp` SHA-256 `B2A3A02D8C08E81712C4335B78E4B128C52E6DDF8DA306E54B2D621297F39022`
- **Testes offline:** `powershell -ExecutionPolicy Bypass -File tools/smoke_offline.ps1 -BuildDir build_v0927` → **`10/10` CTests PASS** (`5,92 s`), 2 suítes PowerShell PASS, 0 falhas. Jogo fechado; aguardando auditoria independente (`v0927-verifier`) e validação ingame autorizada pelo usuário.

## Marco v0.9.26 (Hotfix Zero Flicker, 14/12/2026) — Build estável anterior

- **Reversão cirúrgica do cap de workers em runtime:** removido o hook/cap de `GetWorkerCount (0x0040B0C0)` que causou flicker de sombras/terreno e piora de `uSens` na `v0.9.25`.
- **Otimizações e diagnósticos mantidos:** P1 (clamp SQF `1,5 / 1,2 ms`), P2 (decimação `1/4` de `babe_ai_em_fnc_noclipmain`) e P3 (`+1 frame unwind` no `[JobWaitMap]`).
- **Pacote e validação offline:** empacotada em `builds/v0.9.26/` (`a3perf_launcher.exe` SHA-256 `D3ABDB6962FA557D2508F5DFC8F51C3F70E4651B21655AC3C4D478E2DCE76E2A`, `a3perf_x64.dll` SHA-256 `548D3C1FA39B5FA5D6C7633FBC0DB36E35DF9F3FB87CFC66D06343C89DFF1AAE`). Aprovados **`10/10` CTests** + `smoke_offline.ps1` **PASS**.
- **Próxima etapa vigente:** **Plano RE Embarcado Universal 60 FPS (Fases 1, 2 e 3)**, detalhado em [PLANEJAMENTO_MESTRE.md](./PLANEJAMENTO_MESTRE.md).

## Resumo consolidado `v0.9.22` → `v0.9.25` (14/12/2026)

- **`v0.9.22`:** expansão de `NativeStaticRString::text[1024]` (zero erros SQF no RPT), UI limpa com foco em Performance Total (removidos Perfis, Benchmark, Motor RV4 e lista manual de mods), `smoke_offline.ps1` + `10/10` CTests PASS.
- **`v0.9.23`:** fix urgente de RAM dos Headless Clients (`1 HC` padrão + RAM Guard `<= 28 GiB`, remoção de `-hugePages`/`-enableHT`, flags `-maxMem=2048 -maxVRAM=128 -exThreads=1 -cpuCount=2 -noLogs -limitFPS=50`, trim de Working Set inicial e sob pressão).
- **`v0.9.24`:** validação real na linha de frente com **84–86 grupos de IA** (`41,5–57,1 FPS`, `p95 = 19,8–29,8 ms`, RAM do HC caiu **`-89,6%`** de `7.728 MB → 804–1.145 MB`, uso global de RAM do PC caiu de `99% → 74–84%`; `PresentWait = 0,27 ms` descartou gargalo de GPU; Anti-Ping-Pong `a3p_hc_t < 3`, `[JobWaitMap]` Top-3 RVAs, log limpo + `[Paused/NoFrames]` + `[SessionSummary]`, `0 [ERR]/[WRN]`).
- **`v0.9.25`:** `+1 frame unwind` revelou os RVAs reais por trás de `JobWait`: `0x13E4037` (`1,2–1,4 ms`), `0x1525135` (`1,0–1,1 ms`) e `0x13E3BE5` (`0,5–0,6 ms`); provou empiricamente que capar `0x0040B0C0` em runtime causa flicker de sombras/terreno (revertido na `v0.9.26`).

## Marco v0.9.21 compilado e validado offline em 14/12/2026 — Multi-Core HC Automático + Transferência Nativa C++ (`NativeHC`) + UI Tática Militar Preto/Amarelo

Evolução completa e validada ao vivo (`v0.9.18` → `v0.9.20` em missão real com 47 mods *ImpasseTW / Atlas War Simulator* em Altis: **`24.8 FPS → 40.9 FPS (+65%)`**, `SCAI` `-98%` de `2.69 ms → 0.06 ms`, `cba_common_fnc_onFrame` `-84%` de `4.05 ms → 0.62 ms`, `0` crashes/`[ERR]`/`[WRN]`):
- **Automação Total Multi-Core HC:** Auto-Unlock do `NetworkServer` em `on_present_frame` (`127.0.0.1` em `+0x9D0`, `kickDuplicate=0`), auto-spawn silencioso dos HCs no CCX1 (`T6–T11`) pelo Launcher assim que `NetServer` fica ativo (Host LAN ou `Ponte SP -> HC`), auto-cleanup ao fechar o jogo, e isolamento automático do Host no **CCX0 (`0x3F`, T0–T5)** em [plugin_entry.cpp](src/dll/plugin_entry.cpp).
- **Transferência Nativa de IAs sem Intercept (`NativeHC`):** executa `setGroupOwner` nativamente via `EventHandlerItem::Evaluate (0x04D5560)` em [rv4_engine_hooks.cpp](src/dll/rv4_engine_hooks.cpp) (funciona inclusive abrindo o jogo pela Steam). Na `v0.9.21`, corrigido o offset exato de `GameDataScalar` (`+0x18` = `24` bytes, provado em `0x0324AB0.c`), `{local _x}` e `param [9, []]` no fallback `getUserInfo`, retornando contagem empacotada `(_n * 10000) + _remote` para exibir na UI o número exato de HCs conectados reais e grupos de IA rodando nos HCs (sem contar slots vazios do `mission.sqm`).
- **Interface Militar Refinada (aprovada pelo usuário):** [tactical_ui.hpp](src/common/include/a3perf/tactical_ui.hpp) compartilhado entre Launcher ([launcher_ui.cpp](src/launcher/launcher_ui.cpp)) e Overlay `[F9]` ([overlay_ui.cpp](src/dll/overlay_ui.cpp)) — tema preto fosco + amarelo tático (`#E5B324`), botões animados, fade-in entre abas, barras gradiente de performance/CPU, status pills e remoção da lista manual de mods da UI (sincronização transparente em segundo plano).

Build Release limpa em `build_v0921` (`62/62` alvos) empacotada em `builds/v0.9.21/` (`a3perf_x64.dll` SHA-256 `6FEE38A37445AD7C67756890187D55661606BB8C261BC93FF12CB2172108B4B0`). Validados offline: `smoke_offline.ps1` e **10/10 CTests** (`3.55s`).

## Marco v0.9.18 compilado e validado offline em 14/12/2026 — Ponte HC Universal (`NetworkServer::Init 0x0F164D0` + `CreateServer 0x0E03580` loopback) + Multi-Core `Srv+HCs`

Extração paralela completa do subsistema de rede/HC/missão (10 workers IDA 9.3, `342/342` funções descompiladas, `0` falhas, `148` funções únicas acessando `GNetworkManager 0x02506E38`) validou os contratos binários implementados na **`v0.9.18`**:
- **Ponte HC Universal no `NetworkServer::Init` (`0x0F164D0`):** injeta `127.0.0.1` (`0x7F000001`) em `NetworkServer + 0x9D0` (`headlessClients[]`) via `0x03AFCF0` + `0x0ED46F0` e zera `kickDuplicate` (`NetworkServer + 0x785 = 0`), eliminando o bloqueio de `server.cfg` e o kick `"Same Steam user already in game."` no Host LAN.
- **Gatilho opt-in `Ponte LAN Loopback (SP->HC)`:** chama `NetworkManager::CreateServer` (`0x0E03580`) na Main Thread com `loopback = 1, port = 2302, isDedicated = 0` (acionável no menu principal antes do load da missão), criando `NetworkServer` (`7136 B`) + socket UDP + `NetworkClient` local (`3808 B`).
- **Orquestrador Multi-Core (`v0.9.17`/`v0.9.18`):** botão `Multi-Core (Srv+HCs)` no Launcher (`LocalServer CCX1 T6–T7` + `HC1/HC2 CCX1 T8–T11` + `Cliente CCX0 T0–T5`), `intercept_x64.dll` incluído em `@a3perf/`, e isolamento de afinidade CCX1 preservado em `arma3server_x64.exe`.

Build Release limpa em `build_v0918` (`62/62` alvos) empacotada em `builds/v0.9.18/` (`a3perf_x64.dll` SHA-256 `F82BBE7694A2B230DE6627082443C77742846101C83B29AEE8062872B4ACEB8C`, `a3perf_launcher.exe` SHA-256 `13F3F004029C23F4784AFD4C39D037AE6997CAE0543BF04C7F8E750639D4A587`, `intercept_x64.dll` SHA-256 `4BA3E5E10AA2BDA3AE9BC27D8C48C973BA6BDDA290B8390D87792F03543ABF44`). Validados offline: `smoke_offline.ps1`, 2 suítes PowerShell e **9/9 CTests** (incluindo verificação das 4 assinaturas reais de `net_hc_bridge_ok` contra `Arma3_x64.exe 154245`). Jogo fechado; pronta para teste ingame pelo usuário.

## Marco v0.9.16 compilado e validado offline em 14/12/2026 — LOD nativo de `Entity::SimulateStep`, `EachFrame` nativo na 154245 e mapa de `JobWait`

Extração paralela completa (10 workers IDA Pro 9.3 + Hex-Rays sobre `scratch/re245/arma3_154245.i64`, `2.397` funções descompiladas, `4.111` classes RTTI, `47` callers de `JobManager::Wait`) + diagnóstico do teste real com 47 mods (`a3perf_18668.log`, `0` crashes/`ERR`/`WRN`, `uSens 1,41–3,20 ms`) embasaram as seguintes entregas na **`v0.9.16`**:
- **LOD nativo de `Entity::SimulateStep` (`0x10F89D0`):** usa o acumulador nativo da engine (`*(float*)(ent + 452)`) em [rv4_engine_hooks.cpp](src/dll/rv4_engine_hooks.cpp) + [compute_entity_sim_min_step_sec](src/common/src/rv4_controller.cpp), preservando raio próximo (`<= 300 m`) em 60 Hz e reduzindo taxa de entidades distantes sob carga (funciona inclusive em `Standalone-Injected`).
- **`EachFrame` Profiler + Auto-Throttle nativo ativado na `154245`:** mapeado `kRvaGameValueNilVtbl = 0x01DA7868` (comprovado em `0x138C340.c`), corrigida a ABI de `FnTriggerMissionEH` para 4 parâmetros `(a1, a2, a3, a4)` (evitando corrupção de `R8`/`R9`) e ativados os hooks `0x138C340` + `0x04D5560`.
- **Mapa lock-free Top-3 de `JobWait` (`[JobWaitMap]`):** classifica callers de `JobManager::Wait (0x40A320)` via `_ReturnAddress()` sem dereferência de ponteiros (`uSens`, `mtVehS`, `snd`, `jobVisPar`, `aiTLiG`, `sAAL_sligt`, `CLPrep`, `other`).
- **Correções de estabilidade/telemetria:** corrigida a oscilação do `No-Gain Rollback` em [AdaptiveRv4Controller](src/common/src/rv4_controller.cpp) (agora estritamente visual, nunca zerando `active_sim_stride_`) e habilitada leitura read-only de workers do `GJobManager` na `154245`.

Build Release limpa em `build_v0916` (`62/62` alvos) empacotada em `builds/v0.9.16/` (`a3perf_x64.dll` SHA-256 `D00C20B04EB2672D72D63F60A11E64F487ADA96BE690C3A5D6917A917FEA48DE`, `a3perf_launcher.exe` SHA-256 `FADC07276EF692EE21A2E4CF72F4D86628CE001048041D23341FD47579133C4F`). Validados offline: `smoke_offline.ps1`, 2 suítes PowerShell e **9/9 CTests** (incluindo novos testes para `compute_entity_sim_min_step_sec` e `Visual No-Gain Rollback`). Jogo fechado; pronta para teste ingame pelo usuário.

## Marco v0.9.15 validado em 13/12/2026 — correção de ABI XMM1, contenção definitiva do EXP-1 e Gate 3 aprovado (3/3)

A desmontagem de `0x13B1E40` e `0x15B24E0` (`AiBrain::UpdateSensors`) confirmou assinatura real de dois parâmetros `(void* ai_brain [RCX], float remaining_budget_sec [XMM1])`, usada internamente na histerese de varredura completa de alvos `(2 * dt + rem * 200.0 > 1.0)`. Corrigida `FnAiBrainUpdSens` em [rv4_engine_hooks.cpp](src/dll/rv4_engine_hooks.cpp) com orçamento limitado por [compute_usens_unit_budget_sec](src/common/include/a3perf/usens_schedule.hpp), compilado o `EXP-1` fora do caminho ativo (`if constexpr (!kUsensTransplantQuarantined)`), removida a inflação `23` em `hooked_get_worker_count`, isolado `jobVisPar` por `{owner, deadline, active_chunks}` na `main_tid` e ajustado [plugin_entry.cpp](src/dll/plugin_entry.cpp) para limpar `g_apply_queue` e restaurar `CullingRuntime`/`DynSimRuntime` antes de `drain()` em transições de bypass ou desativação.

Build Release limpa em `build_v0915` (`62/62` alvos) empacotada em `builds/v0.9.15/` (`a3perf_x64.dll` SHA-256 `B182CB47D9BFA7506758449ED29289CE799B52EAB2B72D8E7D3911D3560BE295`, `a3perf_launcher.exe` SHA-256 `F4849AFC9F482CD6C0139EFB26F18E1C73174556E60A8CDC61740B365DACBF2C`). Aprovados `smoke_offline.ps1`, duas suítes PowerShell e `9/9` CTests offline (incluindo `Phase3_DX11_Overlay_And_Launcher` e `Phase10_RV4_Engine_Hooks` contra `arma3_x64.exe` 154245). Na validação A/B em jogo com janela visível (`-WindowStyle Normal`, `-SensorMode SafeNative`), passaram **3/3 pares consecutivos** (`Passed=True`, `0 crash`, `0 [ERR]`, `0 [WRN]`, `QuarantineVerified=True`):
- Par #1 (`local_mod_ab_20261213_195453_220_18028`): `12,17 → 18,33 FPS` (`fpsMin 10,83 → 15,00`, `p95 115 → 87 ms`, `PresentCpu 64,67%`)
- Par #2 (`local_mod_ab_20261213_195955_680_1700`): `12,17 → 16,67 FPS` (`fpsMin 10,33 → 14,33`, `p95 110 → 96 ms`, `PresentCpu 63,94%`)
- Par #3 (`local_mod_ab_20261213_200450_564_26844`): `12,67 → 17,33 FPS` (`fpsMin 11,00 → 14,00`, `p95 108 → 88 ms`, `PresentCpu 64,16%`)
- **Agregado 3/3 (`Get-HeavyAbAggregate`):** **`12,34 → 17,44 FPS (+5,11 FPS / +41,4%)`**, **`p95` médio `111,00 → 90,33 ms (-18,62%)`**, **`PresentCpu` médio `64,26%`**. Limitação: benchmark medido em `a3perf_heavy.Altis` (434 IA + 12 blindados); resta validar em gameplay prolongado no cenário *Atlas War Simulator* + 46 mods rumo à meta final de 60 FPS.

## Rodada offline de 13/12/2026 — visibilidade e simulação dinâmica

O código de CullingRuntime e DynSimRuntime mantinha mapas de objetos do Intercept nas tarefas. A última referência podia ser liberada pelo trabalhador, inclusive quando não havia comandos. O reset também podia limpar o estado durante a avaliação. [OwnerEvaluation](src/common/include/a3perf/owner_evaluation.hpp) separa o estado por geração. O trabalhador recebe dados de cálculo e o estado daquela geração. Os mapas, a criação de comandos e a liberação das referências ficam na thread que chama tick/reset. A troca de missão invalida comandos antigos e descarta resultados atrasados. A aplicação passa a depender da próxima consulta pelo tick e da drenagem posterior da fila, com possível atraso adicional.

Dois ciclos de smoke passaram em 8/8 CTests e duas suítes PowerShell. Pool configurado com 12 trabalhadores. Visibilidade de 600 unidades comparada com execução serial em dez avaliações, incluindo ordem dos comandos. Simulação de 600 entidades com 215 ativas e 385 suspensões idênticas à referência. Teste de reset durante tarefa bloqueada confirmou descarte e liberação do objeto simulado na thread dona. Modelo de terreno aprovado. MSVC /Zs nos três arquivos de integração e RV4, com avisos conhecidos. Jogo fechado, DLL inalterada. CullingRuntime é desativado quando os hooks RV4 nativos estão ativos. Esses resultados não validam EXP-1, que segue suspenso, nem explicam os dumps. Próxima etapa é verificar transições de bypass e desativação antes da drenagem de comandos. Medição de T0 pendente.

## Rodada offline de 13/12/2026 — referências do produtor

Na rotina original há execução imediata ou transferência de referência para uma tarefa nativa. O callback recebe um endereço emprestado. A lista temporária é limpa antes do retorno ao A3Perf. Não foi demonstrada a destruição da unidade, nem existe garantia de retenção pelo lote adiado. A política de envio e o escopo de captura agora recusam referências limitadas à chamada mesmo que a quarentena seja retirada. O contrato é declarado em código, sem retenção automática ou detecção de validade em tempo de execução.

Passaram as 128 combinações da política, 8/8 CTests, duas suítes PowerShell e o modelo de terreno. MSVC /Zs com dois avisos de alinhamento. DLL inalterada, jogo fechado e T0 pendente. Próxima etapa é delimitar cálculos sobre cópias independentes que possam ocorrer dentro da duração original da tarefa, preservando a execução de mutações pelo dono. O caminho antigo de adiar endereços brutos segue suspenso.

## Rodada offline de 13/12/2026 — escopo da captura

A captura experimental agora usa uma fila local por chamada, com associação temporária à thread. Uma chamada aninhada ao mundo suspende essa associação e restaura o contexto externo ao retornar. A contagem de execução foi removida da fase de captura para evitar duplicação. O encerramento do escopo libera os sinalizadores do lote. A recusa do envio ocorre antes da rotação e preserva a sequência da fila. Ainda há diferença temporal em relação à execução imediata.

O teste isolou filas de threads distintas, chamadas aninhadas, saída por exceção C++ e ordem de captura. Passaram 8/8 CTests, duas suítes PowerShell e o modelo de terreno. MSVC /Zs com dois avisos de alinhamento. A fila local contém endereços emprestados e não prolonga a vida dos objetos. Não há prova de que as chamadas aninhadas ocorreram nos travamentos. Manter EXP-1 suspenso. Próxima etapa é verificar se o produtor original retém as unidades até o fim da execução adiada. Jogo fechado, DLL inalterada e T0 pendente.

## Rodada offline de 13/12/2026 — conclusão e publicação dos sensores

O fluxo normal de 138C700 publica trabalhos, espera em 40A320 e depois libera o armazenamento. Essa ordem já documentada não comprova a validade das referências internas da simulação. A revisão encontrou a validação dos estados depois da atualização do histórico. Agora a unidade publica o estado final após os contadores. O dono confere os estados e as contagens antes de usar as durações. Um lote incompleto, rejeitado, com falha ou divergência descarta o histórico, não avança a rotação e bloqueia novos envios experimentais. A telemetria de diagnóstico permanece disponível.

Testes de transições inválidas, estados pendentes, falhas, divergências e expiração normal aprovados. Smoke offline passou em 8/8 CTests, duas suítes PowerShell e modelo de terreno. Integração verificada por MSVC /Zs com dois avisos de alinhamento. A verificação depende da barreira nativa, sem comprovação de execução em jogo. EXP-1 suspenso e DLL inalterada. Próxima etapa é revisar o intervalo entre captura e execução das referências de unidades e identificar quais operações devem permanecer com o dono. Medição nova de T0 pendente.

## Rodada offline de 13/12/2026 — identificação das unidades em execução

Nas duas capturas de 18h29, usando a pilha ativa corrigida, a 7968 contém a identidade da unidade de índice 3 e a 3096 a do índice 22. Ambas têm os mesmos dois retornos do A3Perf e pertencem ao lote de 85 unidades localizado na pilha da 25556. O índice 23 não foi associado a uma thread. O marcador antigo zero não distingue espera de execução. Em 14F3E20 há consulta inicial antes da trava, nova consulta sob a trava no caminho de criação e liberação antes do retorno. O chamador pode inserir na coleção e atualizar a célula depois disso. Não há comprovação de que as duas unidades escreveram na mesma célula.

O caminho experimental agora reserva o índice atomicamente antes de chamar a unidade e distingue pendente, em execução, concluído, falha e pulado. Índices rejeitados ou incompletos bloqueiam novos lotes sem repetir o atual. Teste com 12 threads e 24 tentativas concedeu uma reserva para cada um dos dois índices e impediu repetição dos três estados finais. Passaram 8/8 CTests, duas suítes PowerShell e sintaxe MSVC. A proteção exige que a chamada nativa aguarde todos os trabalhadores antes do retorno. Verificar esse contrato e a vida útil das referências na próxima rodada. EXP-1 suspenso, DLL inalterada, jogo fechado, T0 pendente.

## Rodada offline de 13/12/2026 — trava de criação de regiões

Corrigida a leitura de pilhas com RVA zero em [scan_visibility_dumps.py](tools/scan_visibility_dumps.py). O leitor anterior podia interpretar o cabeçalho como pilha. Reanálise de 399 registros em cinco dumps. Nas duas capturas de 18h29 a seção crítica de criação de regiões pertence à thread 3096, profundidade 1. Ela está presa no alocador durante a atualização da árvore. A pilha da 7968 contém o retorno da aquisição e referências à mesma trava, compatível com espera. Isso explica a propagação do bloqueio. Não há prova de duas escritas simultâneas nessa seção. A proteção não abrange automaticamente a consulta inicial, a coleção externa ou os contadores de célula.

Na falha de inicialização a 18100 apresenta outro chamador após o ponto comum de alocação. Não atribuir os dois eventos ao mesmo escritor. Próxima análise deve distinguir acessos anteriores à trava e alterações da coleção após o retorno. Quatro verificações do leitor, cinco dumps, 8/8 CTests, duas suítes PowerShell e modelo de terreno aprovados. EXP-1 suspenso, DLL inalterada, jogo fechado e nova medição T0 pendente.

## Rodada offline de 13/12/2026 — duração de JobManagerWait

Corrigida a atribuição de job_wait_ms. Antes do primeiro Present o contador aceitava todas as threads e chamadas aninhadas podiam somar intervalos já incluídos na chamada externa. O novo temporizador por thread considera somente a chamada externa do TID identificado. A troca de TID descarta o intervalo de transição e reinicia a média. Na desinstalação a identificação é limpa. A duração inclui trabalho executado dentro da chamada. Não equivale a ociosidade e não permite corrigir retroativamente os valores históricos.

O teste do profiler verificou TID ausente, outra thread, aninhamento, finalização repetida, saída antecipada, tempo invertido e leitura por intervalo. Passaram 8/8 CTests, duas suítes PowerShell e o modelo de terreno. MSVC /Zs com os dois avisos de alinhamento conhecidos. Sem compilação de DLL ou execução do jogo. A medição real da T0 segue pendente. Retomar a análise do caminho de escrita do terreno, mantendo EXP-1 suspenso e a identidade dos lotes nativos como questão em aberto.

## Rodada offline de 13/12/2026 — identificação da T0 histórica

O CSV T0–T11 mede processadores lógicos. O identificador main_tid vem da thread DX11 Present. A coleta local agora salva PresentCpu no JSON da candidata quando o log do PID identifica um único TID e os dois limites confirmam a mesma criação da thread. Sem log, troca de TID ou identificação instável, não inferir T0 pela maior carga. A duração de JobManagerWait inclui trabalho durante a chamada e não mede isoladamente espera fora da CPU.

Reanálise dos três pares históricos da v0.9.14-fix (SHA iniciado por 74CFECEB). PID/TID 7336/12036 consumiu 73,59%, 22228/13116 73,54% e 22164/27900 73,47% de um processador lógico. Média simples de 73,53%. No congelamento 13772/19016 registrou 0% enquanto 3096 atingiu 99,5%. Esses dados não validam a estabilidade ou o foco da janela. O controle sem DLL não identifica Present por esse método. A medição nova permanece pendente. Smoke passou em 8/8 CTests e duas suítes PowerShell. Jogo fechado e DLL inalterada. A associação dos limites ao lote nativo continua aberta.

## Rodada offline de 13/12/2026 — lotes com identidade própria

VisBatchQueue reserva uma posição e uma geração por lote no código comum. Cada tarefa retira sua faixa uma vez e leva uma cópia dos limites. A fila libera a posição após a última retirada. Uma fila cheia recusa a reserva antes do agrupamento. O teste no WorkerPool intercalou 161 tarefas cobrindo 43.952 índices. Em outro teste, 12 threads disputaram dois lotes idênticos em 1.152 tentativas e obtiveram 96 faixas por lote. Identificadores antigos, índices inválidos e duplicatas foram rejeitados. Duas rodadas de smoke passaram em 8/8 CTests e duas suítes PowerShell, além do modelo de terreno na última rodada. MSVC /Zs com dois avisos de alinhamento.

Uso limitado aos testes. O par nativo contém dono e prazo e não transporta a geração. Não substituir esses dados nem presumir unicidade. A fila não resolve a vida útil dos objetos da engine e exige entrega de todas as tarefas para liberar a posição. O caminho nativo ainda consulta limites globais. Próximo passo é verificar a fronteira de publicação e conclusão do lote para associar as faixas sem alterar o contexto da engine. EXP-1 suspenso, jogo fechado, DLL inalterada, T0 pendente.

## Rodada offline de 13/12/2026 — diagnóstico de sobreposição

VisBatchWindow acompanha quantas tarefas agrupadas ainda precisam obter os limites. Se chegar outra submissão antes da última confirmação, o código registra uma vez o aviso “jobVisPar submission before all grouped snapshots”. O teste reteve a última de 96 confirmações e detectou tanto uma nova submissão agrupada quanto uma sem agrupamento. Após 96 confirmações em 12 threads não houve alerta. Passaram 8/8 CTests e as suítes PowerShell. MSVC /Zs com dois avisos de alinhamento. DLL inalterada, jogo fechado.

O aviso registra uma janela de possível troca, sem comprovar mistura nem impedir a sobreposição. Não acompanha tarefas anteriores sem agrupamento. O dono e o prazo não têm garantia de unicidade. Evitar usá-los como chave exclusiva. Próxima etapa é isolar os limites por lote sem depender do último valor global. EXP-1 suspenso e T0 pendente.

## Rodada offline de 13/12/2026 — tarefas tardias no WorkerPool

O encerramento do WorkerPool agora altera a condição de parada sob o mesmo mutex usado na espera. Isso fecha a janela de perda de notificação. O teste ocupou 12 trabalhadores, intercalou 161 tarefas de dois lotes, reutilizou e limpou a variável de submissão antes de liberar a fila. A captura por valor cobriu os 43.952 índices sem lacunas ou sobreposição. Também passaram 16 ciclos de início e parada com 12 trabalhadores, 8/8 CTests e duas suítes PowerShell. MSVC /Zs com dois avisos de alinhamento. Jogo fechado e DLL inalterada.

O teste exerce o pool do projeto. O executor nativo de jobVisPar ainda consulta limites globais. O par copiado pela engine não carrega a faixa do A3Perf. A próxima etapa deve preservar a identidade do lote na execução nativa e garantir que tarefas sem agrupamento não sejam reinterpretadas. Sem evidência de que o encerramento do pool causou os travamentos. EXP-1 permanece suspenso e T0 pendente.

## Rodada offline de 13/12/2026 — cópia do contexto e contadores

[Contratos de visibilidade e terreno](ETAPA_4_V0915.md) verificados. O trabalhador recebe uma cópia por lote do dono e do prazo, sem os limites do A3Perf. A reutilização da variável local é esperada. A coleção de regiões, a célula com dois contadores no mesmo byte e os nós da árvore exigem proteção distinta. O modelo offline confirmou perda em 1.920 de 2.048 interleavings simulados com leituras desatualizadas e zero divergências na execução ordenada. Isso não prova a causa do travamento. Smoke passou em 8/8 CTests e duas suítes PowerShell. Jogo fechado, DLL inalterada, EXP-1 suspenso. Próxima etapa é validar a associação dos limites à vida útil de cada lote com chamadas tardias e sobrepostas. T0 pendente.

## Rodada offline de 13/12/2026 — contexto e terreno

[Triagem reproduzível](tools/scan_visibility_dumps.py) em cinco minidumps da build 154245. O resultado inicial foi substituído pela reanálise com tratamento de RVA zero. A busca usa RIP e até 8 KiB da pilha, sem reconstruir frames ou recuperar escritas anteriores. Não comprova ausência de sobreposição nem autoria da corrupção.

Em 162F70, o armazenamento local do par de contexto é reutilizado depois da submissão e antes da espera. Seu endereço isolado é inadequado como identificador persistente. O caminho 161B5E0 pode expandir a coleção e inserir uma região ausente. Mesmo quando a região já existe, chama a atualização 14F4120. Manter no dono original as alterações da coleção e da árvore até provar exclusividade. Próximo passo é verificar como o contexto é copiado na submissão e distinguir o dono da coleção do dono da região. Sem mudança na DLL ou execução do jogo. Smoke offline passou em 8/8 CTests e duas suítes PowerShell. EXP-1 suspenso, T0 pendente.

## Rodada offline de 13/12/2026 — lotes de visibilidade

O caminho jobVisPar funciona independentemente do EXP-1. Antes, o estado ativo, início, fim e passo eram publicados separadamente. Agora VisBatch publica os limites em uma única operação atômica e calcula o passo a partir da cópia local. O teste com 12 threads mostrou que o índice 1 do lote A começa em 456 e o mesmo índice do lote B em 50003. A cópia já adquirida mantém A após publicar B. Uma chamada tardia que só lê após a troca ainda pode obter B. Falta verificar sobreposição real e a identidade do contexto até a barreira do chamador. Não atribuir os travamentos a essa hipótese.

O primeiro teste misturou a conferência de B com a fase de carga. Após separar essas fases por barreira, passaram 12 mil iterações, 8/8 CTests e duas suítes PowerShell. MSVC /Zs com dois avisos de alinhamento. DLL inalterada, jogo fechado. Consultas que renovam células e modificam coleções de terreno seguem sem exclusividade demonstrada. Manter EXP-1 suspenso. T0 pendente.

## Rodada offline de 13/12/2026 — histórico dos sensores

A limpeza do histórico fora da exclusão do lote podia coincidir com begin/finish se o modo experimental mudasse durante uma chamada. Agora outras threads apenas solicitam a limpeza por sinal atômico. O dono do próximo lote a aplica antes da captura. Teste com 12 threads e 12 mil solicitações preservou o histórico até a limpeza e confirmou consumo único.

O primeiro smoke falhou em Phase10. O Ninja registrava zero dependências e reutilizou usens_schedule.cpp.obj anterior à mudança de layout. O CMake agora declara a dependência do cabeçalho nos três consumidores, confirmada no build.ninja. Após recompilar o objeto e religar o teste, passaram 8/8 CTests e duas suítes PowerShell. Sintaxe MSVC aprovada com dois avisos de alinhamento. DLL inalterada e jogo fechado. A falha de compilação incremental é local e não explica os dumps históricos. Próxima rodada deve verificar as escritas compartilhadas de terreno e visibilidade. EXP-1 segue suspenso e a T0 segue sem nova medição.

## Contexto

**Build estável vigente em 13/12/2026: `builds/v0.9.15/`.** Consulte o [planejamento mestre](./PLANEJAMENTO_MESTRE.md) e os [resultados](./RE_RESULTADOS.md).

- **Gate 3 aprovado na `v0.9.15` (3/3 pares limpos com janela visível).** Média `12,34 → 17,44 FPS (+5,11 FPS / +41,4%)` e `p95` médio `111,00 → 90,33 ms (-18,62%)`, com `0 crash`, `0 [ERR]`, `0 [WRN]` e `PresentCpu` médio `64,26%`. Não usar as antigas `v0.9.14` / `v0.9.14-fix`.
- `EXP-1` permanece permanentemente desativado em compilação (`kUsensTransplantQuarantined = true`), preservando ordem e propriedade nativas dos sensores com o contrato real `XMM1` (`remaining_budget_sec`) restaurado em `0x15B24E0`.
- [Smoke test offline](tools/smoke_offline.ps1) aprovado em `build_v0915` junto com `9/9` CTests e duas suítes PowerShell. Repetir após eventuais novas alterações. Não iniciar o jogo sem autorização explícita.
- Próxima etapa opcional: validação manual pelo usuário no cenário *Atlas War Simulator* + 46 mods usando `builds/v0.9.15/` (`a3perf_launcher.exe` ou `-mod=@a3perf`), mantendo a meta de longo prazo de 60 FPS e `p95 <= 22 ms`.
