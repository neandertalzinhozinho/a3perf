# Planejamento Técnico Consolidado — A3Perf Universal (`v0.5.0` → `v0.6.0`+)

> **Status:** **Documento Histórico da Fase `v0.5.0` (Concluído e Superado).**  
> A versão estável atual é **`v0.7.1-pre-alpha`** (`builds/v0.7.1/`, 5 hooks nativos RV4 `0x1F` + Async `.rpt` + Detector Top 5 SQF Offenders). Consulte **[PLANEJAMENTO_MESTRE.md](PLANEJAMENTO_MESTRE.md)** como fonte única de verdade.

## 1. Arquitetura Oficial: Pacote Único Injetado Universal
- **Formato único por versão:** cada build é gerada em uma pasta exclusiva `d:\PROJETOS\ARMA3PERFORMANCE\builds\vX.Y.Z\` (atual: `builds\v0.5.0\`), contendo `a3perf_launcher.exe` e `@a3perf\intercept\a3perf_x64.dll` — sem sobrescrever builds anteriores e sem alterar nenhum arquivo original do Arma 3.
- **Zero edição manual de mods:** o usuário abre o Arma 3 normalmente pelo **Launcher Oficial da Steam** com qualquer preset de mods (50+ mods, sem BattlEye / `-useBE=0`), e o `a3perf_launcher.exe` detecta `arma3_x64.exe` e injeta `a3perf_x64.dll` automaticamente (`LoadLibraryW`).
- **Universalidade total:** todas as otimizações principais operam diretamente sobre o escalonador do Windows NT, DX11/DXGI e estruturas/funções nativas C++ do motor Real Virtuality 4 (`Arma3_x64.exe`), funcionando automaticamente em qualquer modpack (vanilla, ACE, CUP, RHS, Blastcore, WWII, etc.) e qualquer missão (SP, Editor 3DEN, Campanha, Host LAN).

---

## 2. Diagnóstico Empírico no Hardware Alvo
- **Hardware:** AMD Ryzen 5 4600G (`6C/12T`, **2 CCXs**: `CCX0 = T0..T5` com 4 MB L3, `CCX1 = T6..T11` com 4 MB L3) + NVIDIA GeForce RTX 5060 Ti + 24 GB RAM.
- **Evidência coletada via `MainThreadProfiler` (34.775 amostras RIP a 40 Hz na Main Thread):**
  - `d3d11.dll` consome `< 0,4%` da Main Thread e a RTX 5060 Ti fica ociosa — o gargalo é **100% single-thread CPU-bound** na Main Thread (`T0`).
  - `Arma3_x64.exe` representa `~70%` do tempo ativo da Main Thread; `ntdll.dll` (`NtWaitForSingleObject`, `NtReleaseSemaphore`, `NtSetEvent`, `NtDelayExecution`) `~15–20%`; `tbb4malloc_bi_x64.dll` `~3,2–4,8%`.
  - Na `v0.4.0`, a máscara secundária `0xFFC` (`T2..T11`) deixava `T2` (`50%`) e `T4` (`47%`) disputando o cache L3 do **CCX0** com a Main Thread `T0` (`53%`), enquanto o **CCX1 (`T6..T11`)** ficava subutilizado (`11–25%`).
  - Durante bombardeios pesados (`mk82_explosion` + dezenas de mods), o array de entidades/efeitos `+0x25C8` disparava centenas de atualizações síncronas no mesmo frame, derrubando o FPS para ~19 FPS.

---

## 3. Mapa de Engenharia Reversa (`Arma3_x64.exe` v2.22, `ImageBase = 0x140000000`)

### 3.1 Singletons e Estruturas Globais Verificadas
| Símbolo / Estrutura | RVA / Offset | Descrição Verificada em Assembly |
| :--- | :--- | :--- |
| `GWorld` (`World*`) | `RVA 0x0251EE58` | Ponteiro global da instância ativa do mundo (`mov rax, [0x14251EE58]`) |
| `GLandscape` (`Landscape*`) | `RVA 0x02549100` | Grade de terreno e listas espaciais `ObjectListUsed` 50×50 m |
| `GSoundScene` (`SoundScene*`) | `RVA 0x024B1490` | Subsistema global de áudio 3D (`vtable+0x48` = listener transform) |
| `World::camFrame` (`FrameBase*`) | `GWorld + 0x0DF0` | Transformação da câmera ativa no frame |
| `FrameBase / VisualState` | `+0x14`, `+0x20`, `+0x2C` | `Vec3 up` (`+0x14`), `Vec3 dir` (`+0x20`), **`Vec3 position` (`+0x2C`)** |
| `Entity::renderVisualState()` | `vtable + 0x01A8` | Retorna `VisualState*` (`FrameBase*` com posição 3D exata em `+0x2C`) |
| `Entity::shouldRender()` | `vtable + 0x04A8` | Gate virtual por objeto chamado no passe de renderização |
| `Entity::updateSoundAndEffects()` | `vtable + 0x0C50` | `void(__fastcall*)(Entity* this, uint8_t isFocus, float deltaT /*xmm2*/)` |
| `GridCell` (`ObjectListUsed*`) | `+0x20`, `+0x2C`, `+0x48`, `+0x60` | `Vec3 bsphereCenter` (`+0x20`), `float bsphereRadius` (`+0x2C`), `int32 objCount` (`+0x48`), `int32 grpCount` (`+0x60`) |

### 3.2 Hotspots e Hooks Nativos Implementados na `v0.5.0`
1. **`Scene::ObjectListPrepareRender` (`RVA 0x013B9280 .. 0x013B9CA7` — contém hotspot `+0x13B9580`)**
   - **Assinatura de Prólogo (16 bytes):** `48 8B C4 4C 89 40 18 48 89 48 08 55 53 56 57 41`
   - **Chamador:** `0x1413B7DDF` (o terreno heightmap é desenhado separadamente após `0x1413B7E2D`, e o decremento de refcount `lock xadd [rax+78h], -1` ocorre no chamador `0x1413B7DF6`).
   - **Ação do Hook (Culling Visual Puro):**
     - **Zero impacto na simulação ou no terreno:** retornar cedo (`return;`) pula exclusivamente a submissão gráfica de draw calls/animações daquela célula 50×50 m, mantendo **100% da IA, balística, scripts e malha do terreno intactos**.
     - **Shadow Cascade Culling (`passType >= 2`):** corta células distantes das cascatas de sombra (`> 180 m`, adaptativo até `90 m` sob carga).
     - **Main Pass Adaptive Culling (`passType < 2`):** ajusta o raio máximo de objetos suavemente (*slew-rate limited*) mirando `60 FPS`, preservando sempre o `Raio Seguro Mínimo` (`150 m` padrão) e aplicando cache de histerese espacial `±18 m` (4096 slots) para zero *flicker*.

2. **`World::UpdateEntities` (`RVA 0x013B3580 .. 0x013B3C84` — contém hotspot `+0x13B3B00`)**
   - **Assinatura de Prólogo (16 bytes):** `40 56 41 56 48 83 EC 48 48 8B F1 0F 29 74 24 30`
   - **14 Arrays em `GWorld`:** `(+0x1D20, +0x1D28)` veículos primários, `(+0x1DE8, +0x1DF0)` projéteis rápidos/mísseis, `(+0x1EB0..+0x2698)` e `(+0x1C50, +0x1C58)`, sendo `(+0x25C8, +0x25D0)` o array massivo de *cloudlets*/efeitos/explosões.
   - **Ação do Hook (LOD Adaptativo & Escudo Anti-Bombardeio):**
     - Quando o jogo já está em `60 FPS` (`stride == 1`) e sem surto de explosões, chama a função nativa original com overhead zero.
     - Sob carga (`< 60 FPS`) ou **no frame 0 de um bombardeio** (`count >= 220` → `2x`, `count >= 500` → `4x`), mantém `focusEntity`, veículos/mísseis (`+0x1D20`, `+0x1DE8`) e tudo dentro de `200 m` da câmera em **`1/1` (full-rate)**, enquanto fatia entidades/explosões distantes em `1/2` ou `1/4` dos frames com `deltaT * stride` (limitado a `0,10 s`).

3. **Hotspots da VM SQF Mapeados (Referência para `v0.6.0+`):**
   - `RVA 0x00360A00` (`2,5%` da Main Thread): loop interno de avaliação de instruções da VM SQF.
   - `RVA 0x00349500` (`1,0%` da Main Thread): lookup hash case-insensitive DJB2 em `GameVarSpace`.

---

## 4. Camadas de Segurança Obrigatórias
- **Signature Guard (`verify_rv4_v222_image`):** verifica os 16 bytes exatos de prólogo das funções principais, os 4 helpers (`+0x1A914C0`, `+0x1A913F0`, `+0x0B4ED40`, `+0x0B538F0`) e o deslocamento RIP-relative de `GWorld` (`+0x251EE58`). Se a Steam atualizar o `arma3_x64.exe` e qualquer byte divergir, o hook é recusado de forma limpa no log, **jamais causando crash**.
- **Proteção SEH (`__try / __except`):** todas as leituras de ponteiros do motor (`GWorld`, `camFrame`, `GridCell`, `Entity`, `VisualState`) rodam em helpers POD protegidos por SEH para tolerar transições de loading/menu e objetos malformados de mods.
- **Profiler `SuspendThread` Desligado por Padrão:** permanece 100% *opt-in* na aba `Profiler` do menu `F9`, evitando micro-travamentos em locks da heap/driver.

---

## 5. Roteiro das Próximas Versões (`v0.6.0` e `v0.7.0`)

### `v0.6.0` — Multi-Core Real da IA por Clonagem Automática de HCs (`builds\v0.6.0\`)
1. **Captura Automática de Mods via Processo Injetado:**
   - A `a3perf_x64.dll` injetada no `arma3_x64.exe` lê `GetCommandLineW()` diretamente da memória do jogo aberto pelo Launcher da Steam (extraindo toda a lista `-mod=...` de 50+ mods sem o usuário digitar nada) e publica no bloco IPC.
2. **Spawn 1-Clique de Headless Clients Clonados no CCX1 (`T6–T11`):**
   - Com 1 clique no `a3perf_launcher.exe` (ou ao hospedar missão LAN/MP local), o launcher sobe `arma3server_x64.exe` (`T6–T7`) + `HC1` (`T8–T9`) + `HC2` (`T10–T11`) usando **exatamente o mesmo `-mod=...` clonado**, injetando a `a3perf_x64.dll` em todos eles e migrando grupos de IA automaticamente via `setGroupOwner` (balanceador LPT).
   - Resultado: a simulação pesada de IA (FSM, pathfinding, pontaria e scripts SQF dos grupos) passa a rodar fisicamente em paralelo nos **6 threads do CCX1**, liberando o **CCX0 (`T0`)** exclusivamente para renderização e física local do jogador.

### `v0.7.0` — Otimização de Alocador & Supressão de Spam de `.rpt` (`builds\v0.7.0\`)
1. **Filtro Opcional de Tempestade de Log `.rpt`:** durante bombardeios com muitos mods, o Arma 3 grava milhares de linhas repetidas (`Ref to nonnetwork object`, warnings de partículas/armas) sincronicamente em disco na Main Thread; interceptar/deduplicar mensagens idênticas repetidas elimina *stutters* de I/O durante explosões.
2. **Tuning Automático de Parâmetros de Inicialização / Alocador Moderno** via recomendação/atalho opcional (`-enableHT`, `-hugePages`, alocador atualizado).

---

## 6. Status Consolidado da `v0.5.0`
| Etapa | Status | Resultado |
| :--- | :--- | :--- |
| 1. Consolidação arquitetural (`PLANEJAMENTO_V05.md`) | Concluída | Pacote Único Injetado Universal documentado |
| 2. Engenharia reversa `.pdata` + ASM (`+0x13B3580`, `+0x13B9280`) | Concluída | `GWorld` `+0x251EE58`, `FrameBase::pos` `+0x2C`, células 50×50 m e 14 arrays mapeados |
| 3. Hooks RV4 + Escudo Anti-Bombardeio + Isolamento CCX1 (`0xFC0`) | Concluída | `rv4_controller.cpp`, `rv4_engine_hooks.cpp` e `ThreadRedistributor v5` implementados |
| 4. Controles ao vivo (`F9` + Launcher) + Benchmark A/B (`15s OFF → 15s ON`) | Concluída | Botão 1-clique + mini-HUD de contagem regressiva + relatório automático no log/UI |
| 5. Suíte CTest (`10/10`) + Pacote `builds\v0.5.0\` + GitHub | Concluída | **10/10 CTests PASS (3,13 s)**, `builds\v0.5.0\` validado e tag `v0.5.0-pre-alpha` publicada |
