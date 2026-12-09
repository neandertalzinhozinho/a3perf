# Como Testar o A3Perf (`v0.8.1`)

Cada versão é empacotada em sua própria pasta isolada em `d:\PROJETOS\ARMA3PERFORMANCE\builds\`:
- **Build atual (`v0.8.1`):** `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.8.1\`

> **Pré-requisito único:** Desmarcar o **BattlEye** no Launcher Oficial do Arma 3 / Steam. **Nenhum arquivo original da instalação do Arma 3 é modificado.**

---

## 1. Uso Padrão — 100% Universal (Qualquer Modo de Jogo, Qualquer Modpack)

1. **Importante:** feche **todas** as instâncias antigas do `a3perf_launcher.exe` (ex.: `v0.7.0`/`v0.7.1`) e o `arma3_x64.exe` antes de começar — se o jogo já estiver aberto com uma DLL antiga injetada, a `v0.8.0` não substituirá a DLL em memória.
2. Abra **`d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.8.1\a3perf_launcher.exe`** (`Auto-Injetar ao abrir Arma 3` já vem ativado).
3. Abra o Arma 3 normalmente pelo **Launcher Oficial da Steam** com seu preset habitual de mods (sem BattlEye) e entre na missão (Singleplayer, Editor ou Host LAN).
4. Assim que o jogo abrir, o Launcher exibirá **`Arma 3 DLL: CONECTADA`** e os seus mods detectados automaticamente.
5. Dentro da missão, pressione **`F9`** para abrir o painel tático in-game:
   - Confira no topo: **`RV4 Hooks [0x7F]`** (todos os **7 hooks nativos** ativos em verde!) e **`Core0 Exclusivo + 0xFFC`**.
   - Abra a aba **`EachFrame Limiter (v0.8)`** para ver ao vivo todos os handlers `EachFrame` ativos (`ID`, `ms/frame`, `skip/s`, `[WL]` protegido e trecho exato do código SQF), ajustar o **Auto-Throttle** ou forçar **`1/1 | 1/2 | 1/3 | 1/4`** com 1 clique por handler!

---

## 2. Benchmark A/B Real (`15s OFF → 15s ON`)

1. No meio da missão/combate, pressione **`F9`** e clique em **`Benchmark A/B (30s)`** (pode fechar o F9 durante o teste; um mini-HUD no canto superior esquerdo mostra o progresso).
2. **Fase 1/2 (`STOCK OFF` — 15s):** desativa temporariamente os hooks RV4, o Async `.rpt` e restaura afinidade padrão do Windows.
3. **Fase 2/2 (`A3PERF ON` — 15s):** reativa tudo e calcula o ganho real (`OFF FPS / p95 → ON FPS / p95 | +FPS / +%`).

---

## 3. Modo Opcional — Conectar HCs no seu Host LAN

- Se você hospedar uma partida **Multiplayer → Host Server (LAN, porta 2302)** com 150+ IAs, você pode clicar em **`Conectar HCs no Host LAN`** no Launcher **sem fechar o seu jogo**: ele sobe apenas os Headless Clients (`HC1` em `T8–T9`, `HC2` em `T10–T11`) clonando os seus mods automaticamente. Clique em **`Parar HCs`** ao encerrar.

---

## 4. Onde Ficam os Logs da `v0.8.0`

- **Log principal da DLL (telemetria a cada 10s, `[EachFrame]`, `[SQFTop]` e Benchmark A/B):**
  `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.8.0\@a3perf\intercept\logs\a3perf_<PID>.log`
- **CSV segundo a segundo (FPS, p95, T0..T11, células, entidades, stride):**
  `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.8.0\@a3perf\intercept\logs\a3perf_metrics_<PID>.csv`
- **Log do Launcher:**
  `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.8.0\logs\a3perf_launcher.log`
- **Configuração salva:**
  `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.8.0\@a3perf\a3perf_config.json`
