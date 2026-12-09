# Como Testar o A3Perf (`v0.7.1`)

Cada versão é empacotada em sua própria pasta isolada em `d:\PROJETOS\ARMA3PERFORMANCE\builds\`:
- **Build atual (`v0.7.1`):** `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.7.1\`

> **Pré-requisito único:** Desmarcar o **BattlEye** no Launcher Oficial do Arma 3 / Steam. **Nenhum arquivo original da instalação do Arma 3 é modificado.**

---

## 1. Uso Padrão — 100% Universal (Qualquer Modo de Jogo, Qualquer Modpack)

1. **Importante:** feche **todas** as instâncias antigas do `a3perf_launcher.exe` (ex.: `v0.7.0`) e o `arma3_x64.exe` antes de começar — se o jogo já estiver aberto com uma DLL antiga injetada, a `v0.7.1` não substituirá a DLL em memória.
2. Abra **`d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.7.1\a3perf_launcher.exe`** (`Auto-Injetar ao abrir Arma 3` já vem ativado).
3. Abra o Arma 3 normalmente pelo **Launcher Oficial da Steam** com seu preset habitual de mods (sem BattlEye) e entre na missão (Singleplayer, Editor ou Host LAN).
4. Assim que o jogo abrir, o Launcher exibirá **`Arma 3 DLL: CONECTADA`** e os seus mods detectados automaticamente.
5. Dentro da missão, pressione **`F9`** para abrir o painel tático in-game:
   - Confira no topo: **`RV4 Hooks [0x1F]`** (todos os 5 hooks nativos ativos) e **`Core0 Exclusivo + 0xFFC`**.
   - Veja em tempo real:
     - **`SQF VM:`** tempo por frame dividido em **`Sched`** (`spawn`) vs **`Unsched`** (`call`/`EachFrame`), pico único e `Clamps`.
     - **`Virtual HC (cSim):`** entidades simuladas em paralelo nos workers vs `Deferred` na Main Thread + `Async RPT`.
     - **`Top SQF Offenders (ms/s na Thread 0):`** mostra **ao vivo** os Top 5 arquivos `.sqf` / expressões que mais consomem CPU na Thread 0 (destacados em **vermelho** quando `UNSCH > 80 ms/s`).

---

## 2. Benchmark A/B Real (`15s OFF → 15s ON`)

1. No meio da missão/combate, pressione **`F9`** e clique em **`Benchmark A/B (30s)`** (pode fechar o F9 durante o teste; um mini-HUD no canto superior esquerdo mostra o progresso).
2. **Fase 1/2 (`STOCK OFF` — 15s):** desativa temporariamente os hooks RV4, o Async `.rpt` e restaura afinidade padrão do Windows.
3. **Fase 2/2 (`A3PERF ON` — 15s):** reativa tudo e calcula o ganho real (`OFF FPS / p95 → ON FPS / p95 | +FPS / +%`).

---

## 3. Modo Opcional — Conectar HCs no seu Host LAN

- Se você hospedar uma partida **Multiplayer → Host Server (LAN, porta 2302)** com 150+ IAs, você pode clicar em **`Conectar HCs no Host LAN`** no Launcher **sem fechar o seu jogo**: ele sobe apenas os Headless Clients (`HC1` em `T8–T9`, `HC2` em `T10–T11`) clonando os seus mods automaticamente. Clique em **`Parar HCs`** ao encerrar.

---

## 4. Onde Ficam os Logs da `v0.7.1`

- **Log principal da DLL (telemetria a cada 10s, `[SQFTop]` Top Offenders e Benchmark A/B):**
  `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.7.1\@a3perf\intercept\logs\a3perf_<PID>.log`
- **CSV segundo a segundo (FPS, p95, T0..T11, células, entidades, stride):**
  `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.7.1\@a3perf\intercept\logs\a3perf_metrics_<PID>.csv`
- **Log do Launcher:**
  `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.7.1\logs\a3perf_launcher.log`
- **Configuração salva:**
  `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.7.1\@a3perf\a3perf_config.json`
