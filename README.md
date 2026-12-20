# A3Perf — Arma 3 Multi-Core & RV4 Performance Engine (`v0.9.29-legacy`)

> **Versão Estável Legacy (`v0.9.29-legacy`)** — Otimizador nativo em C++20 + Engenharia Reversa do motor **Real Virtuality 4 (RV4)** para **Arma 3 x64** (`profiling` branch `2.22.154245` e `2.22.154258`), com **adaptação automática para qualquer processador Intel ou AMD**, gerenciamento inteligente de RAM e interface tática unificada (Launcher + Overlay `F9`).

> **Por que "Legacy"?**  
> Esta tag marca a conclusão estável e universal da geração `v0.9.x` do A3Perf — construída para extrair o máximo desempenho de **qualquer CPU** (especialmente processadores de 4 a 16 núcleos, arquiteturas multi-CCX, híbridas P+E e CPUs intermediárias) sem jamais modificar os arquivos originais do jogo. A partir deste marco estável, o desenvolvimento futuro poderá seguir novos rumos arquiteturais voltados para CPUs modernas (como Ryzen 3D V-Cache), mantendo esta edição Legacy preservada, documentada e pronta para uso pela comunidade.

---

## Principais Recursos

- **Adaptação Universal de CPU (`CpuTopology`):** detecta automaticamente a topologia real do seu processador via `GetLogicalProcessorInformationEx` (domínios de cache L3 / CCX / CCD, SMT e núcleos híbridos P-Core/E-Core da Intel) e calcula máscaras de afinidade e `-cpuCount` sem sobreposição e sem desperdiçar threads.
- **Multi-Core HC Automático + Transferência Nativa C++ (`NativeHC`):** destrava o `NetworkServer` em tempo real (`127.0.0.1` + `kickDuplicate = 0`), inicia Headless Clients invisíveis em segundo plano e transfere grupos de IA automaticamente via `setGroupOwner` nativo (com proteção Anti-Ping-Pong e filtro de tripulação de veículos).
- **Roteamento Dual Transparente (`DualRoute`):** classifica cenários SP/MP em tempo real no `NetworkManager::SelectMission`, operando em `Dedicated` local isolado para missões MP ou `Host + HC` para cenários SP/Campanha, com fallback seguro.
- **Governador Visual PID (`Visual PID`):** ajusta dinamicamente `ObjectViewDistance` e `ShadowDistance` na thread principal sem jamais alterar `TerrainViewDistance` (zero flicker de sombras ou terreno).
- **Frustum LOD 6-Planos (`Entity::SimulateStep`):** reduz a taxa de simulação de entidades distantes fora do campo de visão da câmera, preservando 60 Hz integrais em combate próximo.
- **Proteção de Memória (`RAM Guard`):** limita automaticamente o uso de memória dos workers HC/Dedicated (`-maxMem=2048 -maxVRAM=128 -noLogs`, trim adaptativo de Working Set sob pressão) e bloqueia spawn excessivo em PCs com pouca RAM.
- **Detecção Automática do Arma 3:** localiza automaticamente a instalação do jogo via Registro do Windows e `libraryfolders.vdf` da Steam, sem exigir configuração manual.
- **Interface Tática Militar (`Launcher` + Overlay `[F9]`):** painel unificado em preto fosco e amarelo tático com telemetria em tempo real de FPS, `FrameBudget` (Scripts, `JobWait`, `SceneDraw`, `PresentWait`), uso por thread e status dos workers.

---

## Adaptação Automática por Processador

O A3Perf se adapta automaticamente ao hardware detectado na inicialização:

| Arquitetura / CPU | Exemplos | Estratégia Automática do A3Perf |
|---|---|---|
| **AMD Multi-CCX / Multi-CCD** | Ryzen 5 4600G, Ryzen 5 3600, Ryzen 9 5900X | Host no CCX0/CCD0; Dedicated/HC isolados no CCX1/CCD1 |
| **AMD Dual-CCD 3D V-Cache** | Ryzen 9 7900X3D, 7950X3D | Detecta o CCD de **maior L3 (96 MB)** para o Jogo e joga Workers no CCD de frequência |
| **AMD Single-CCX / 3D V-Cache** | Ryzen 7 5800X3D, 5700X3D, 7800X3D, 9800X3D, 5600X | Particiona por **núcleos físicos inteiros** (ex.: 8C/16T → 6 cores / 12T Host + 2 cores / 4T Workers, **100% dos threads aproveitados**) |
| **Intel Híbrido (P-Cores + E-Cores)** | i5-13600K, i7-14700K, i9-14900K | Fixa o Arma 3 exclusivamente nos **P-Cores** e isola Dedicated/HC nos **E-Cores** |
| **CPUs Intermediárias (6C/6T, 4C/8T)** | i5-9400F, i7-7700K, Ryzen 3 3100 | Divide de forma equilibrada sem conflito de SMT |
| **CPUs de Entrada (≤ 4 threads)** | i5-6500, i3-7100 | Desativa isolamento rígido para evitar *starvation* e deixa o Windows escalonar livremente |

---

## Arquitetura do Sistema

```mermaid
flowchart LR
    L["a3perf_launcher.exe<br/>(UI ImGui DX11 + CpuTopology + ProcessManager)"] <-->|"Shared Memory IPC"| D["a3perf_x64.dll<br/>(Injetada em arma3_x64.exe)"]
    L -->|"Job Object + Afinidade Dinâmica<br/>+ RAM Guard"| W["Workers Isolados<br/>(arma3server_x64.exe: HC / Dedicated)"]
    D --> H1["RV4 Engine Hooks<br/>(2.22.154245 / 2.22.154258)"]
    H1 --> M1["Visual PID<br/>(ObjectVD / ShadowVD)"]
    H1 --> M2["Frustum 6-Planos LOD<br/>(Entity::SimulateStep)"]
    H1 --> M3["NativeHC + DualRoute<br/>(NetworkServer / SelectMission)"]
    D --> O["Overlay Tático DX11<br/>(Tecla F9 in-game)"]
```

---

## Como Usar (Guia Rápido)

1. **Baixe a Release:** vá em [Releases](../../releases) e extraia `A3Perf-v0.9.29-legacy-win64.zip` em qualquer pasta fora do diretório do Arma 3.
2. **Execute o Launcher:** abra `a3perf_launcher.exe`. Ele detectará automaticamente a pasta do Arma 3 e a topologia da sua CPU.
3. **Inicie o Jogo:** clique em **Iniciar Arma 3** (ou abra o Arma 3 normalmente sem BattlEye para modos SP/LAN).
4. **Controle em Tempo Real:** pressione **`F9`** dentro do jogo para abrir/fechar o overlay tático com telemetria de FPS, `FrameBudget`, uso por thread e status dos HCs.

> **Aviso importante:** O A3Perf realiza hooks nativos em memória (`MinHook`) no processo do jogo e requer **BattlEye desativado** (`-useBE=0`). Utilize apenas em Singleplayer, LAN ou servidores privados sem BattlEye. Nenhum arquivo da instalação original do Arma 3 é modificado.

---

## Resultados Medidos (Missões Reais Pesadas)

- **Missão pesada (Altis + 47 mods, *ImpasseTW / Atlas War Simulator*):** ganho médio de **`24,8 → 40,9 FPS (+65%)`**, `SCAI` `-98%`, `cba_common_fnc_onFrame` `-84%`, `0` crashes.
- **Linha de frente (84–86 grupos de IA ativos):** **`41,5–57,1 FPS`** estáveis, com redução de **`-89,6%`** no consumo de RAM dos Headless Clients (`7.728 MB → ~800–1.145 MB`).
- **Benchmark controlado A/B (`a3perf_heavy.Altis`, 434 IA + 12 blindados, 3/3 pares consecutivos):** **`12,34 → 17,44 FPS (+41,4%)`**, `p95` **`111,0 → 90,3 ms (-18,6%)`**, `0` erros/avisos.

---

## Como Compilar e Validar (Desenvolvedores)

### Requisitos
- Windows 10/11 x64
- Visual Studio 2022+ (MSVC v143+ com C++20)
- CMake 3.20+ e Ninja
- Dependências de terceiros em `third_party/` (`imgui`, `minhook`, `json`, `intercept`)

### Build & Testes Offline
```powershell
# Compilar (Release x64)
.\tools\run_msvc.bat cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
.\tools\run_msvc.bat cmake --build build -j 4

# Executar suíte completa de validação offline (10/10 CTests + guardas binários + suítes PS)
powershell -ExecutionPolicy Bypass -File .\tools\smoke_offline.ps1 -BuildDir build
```

---

## Estrutura do Repositório

```text
├── src/
│   ├── common/          # Núcleo compartilhado: CpuTopology, ProcessManager, Config, IPC, Rv4Controller
│   ├── dll/             # a3perf_x64.dll: Hooks RV4, Overlay DX11 (F9), ThreadRedistributor, NativeHC
│   └── launcher/        # a3perf_launcher.exe: Painel tático ImGui DX11 e orquestração
├── tests/               # 10 suítes CTest (Telemetria, IPC, DX11, Topologia CPU, Culling, RV4 Hooks)
├── mod/@a3perf/         # Definição do addon local (@a3perf)
├── tools/               # Scripts de smoke test offline, empacotamento e benchmarks A/B
├── docs/archive/        # Relatórios históricos de Engenharia Reversa e estudos de versões anteriores
├── ESTADO_ATUAL.md      # Registro cronológico de marcos e hashes de builds
├── PLANEJAMENTO_MESTRE.md # Arquitetura, gates de validação e roadmap técnico
└── COMO_TESTAR.md       # Guia detalhado de testes locais e leitura de logs
```

---

## Documentação Adicional

- [Estado Atual e Histórico de Marcos](ESTADO_ATUAL.md)
- [Planejamento Mestre e Gates de Validação](PLANEJAMENTO_MESTRE.md)
- [Como Testar e Interpretar Logs](COMO_TESTAR.md)
- [Arquivo Histórico de Engenharia Reversa](docs/archive/)
