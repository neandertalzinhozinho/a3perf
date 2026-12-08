# Como Testar o A3Perf (`v0.5.0`)

Cada versão agora é compilada em sua própria pasta versionada para facilitar comparação direta:
- **Build atual (`v0.5.0`):** `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.5.0\`
- **Build anterior (`v0.4.0`):** `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.4.0\`

> **Pré-requisito único:** Desmarcar o **BattlEye** no Launcher Oficial do Arma 3 / Steam. **Nenhum arquivo original da instalação do Arma 3 é modificado.**

---

## 1. Fluxo Recomendado — Pacote Único Auto-Injetado (Qualquer Modpack!)

1. Se o Arma 3 ou algum `a3perf_launcher.exe` antigo (`v0.4.0`) estiver aberto, **feche ambos primeiro**.
2. Abra **`d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.5.0\a3perf_launcher.exe`**.
   - Verifique que a caixa **`Auto-Injetar ao abrir Arma 3`** já vem marcada por padrão.
3. Abra o Arma 3 normalmente pelo **Launcher Oficial da Steam** com seu preset habitual de mods (50+ mods, sem BattlEye) e clique em **Jogar**.
4. Assim que o `arma3_x64.exe` abrir, o `a3perf_launcher.exe` mostrará **`Arma 3 DLL: CONECTADA`** em verde.
5. Dentro da missão ou batalha pesada, pressione **`F9`** para abrir o menu tático in-game:
   - Confira na linha superior em verde: **`RV4 Hooks [0x3]`** (confirma que o **Culling Visual `+0x13B9280`** e o **LOD Adaptativo / Anti-Bombardeio `+0x13B3580`** estão ativos) e **`CCX1 Isolado: SIM (0xFC0)`**.
   - Observe os contadores em tempo real:
     - **`Celulas: X (Culled: Y)`** — células 50×50 m desenhadas vs. poupadas da CPU (mantendo 100% da simulação e terreno).
     - **`Entidades: X (Throt: Y, Stride: 1x/2x/4x)`** — entidades atualizadas no frame vs. fatiadas no tempo durante combate pesado/explosões.
     - **`ObjCut: XXXm`** — distância adaptativa atual de renderização de objetos mirando `60 FPS`.

---

## 2. Como Rodar o Benchmark A/B Real (`15s OFF → 15s ON`) na Sua Missão

1. Posicione-se no meio da batalha pesada (ou logo antes/durante ação intensa).
2. Pressione **`F9`** e clique no botão verde **`Benchmark A/B (30s)`** (também disponível na janela do `a3perf_launcher.exe`).
3. Você pode apertar **`F9`** para fechar o menu e continuar jogando normalmente: um **mini-HUD transparente** no canto superior esquerdo mostrará a contagem regressiva:
   - **Fase 1/2 (`STOCK OFF` — 15s):** desativa temporariamente os hooks RV4 e restaura a afinidade padrão do Windows para medir o FPS original da cena.
   - **Fase 2/2 (`A3PERF ON` — 15s):** reativa o isolamento de cache L3 no CCX1 (`0xFC0`), o Culling Visual e o LOD Adaptativo/Anti-Bombardeio.
4. Ao final dos 30 segundos, o ganho exato (`OFF FPS / p95 ms → ON FPS / p95 ms | +FPS / +%`) fica exibido no topo do menu `F9`, no Launcher e gravado no arquivo de log!

---

## 3. Ajustes Finos em Tempo Real (`F9` → `Otimizadores (v0.5)`)

- **`FPS Alvo` (`60 FPS` padrão):** meta usada pelo controlador adaptativo.
- **`Isolar Threads Secundarias no CCX1 (T6-T11)`:** mantém `T0..T5` livres para que a Main Thread (`T0`) use 100% dos 4 MB de cache L3 do CCX0 no Ryzen 5 4600G.
- **`Raio Seguro Minimo (m)` (`150 m` padrão):** nada dentro desse raio jamais sofre culling visual no passe principal.
- **`Distancia Maxima de Objetos (m)` / `Distancia Maxima de Sombras (m)`:** tetos visuais quando o FPS está folgado acima da meta.
- **`Raio Full-Rate 1/1 Combate Proximo (m)` (`200 m` padrão):** entidades, sons e explosões próximos continuam atualizando em 100% dos frames mesmo durante bombardeios.
- **Aba `Profiler (Main Thread)`:** permanece **DESLIGADO por padrão** (`0% overhead`) para evitar qualquer micro-stutter de `SuspendThread`. Ligue apenas por 15–30 s quando quiser capturar um diagnóstico de RVA para análise.

---

## 4. Onde Ficam os Logs e Métricas CSV da `v0.5.0`

Para análise após o seu teste, todos os arquivos ficam salvos dentro da própria pasta da versão `v0.5.0`:
- **Log detalhado da DLL (com resultado do Benchmark A/B):**
  `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.5.0\@a3perf\intercept\logs\a3perf_<PID>.log`
- **Telemetria CSV segundo a segundo (FPS, p95, 12 threads, células culled, entidades throttled, stride):**
  `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.5.0\@a3perf\intercept\logs\a3perf_metrics_<PID>.csv`
- **Log do Launcher:**
  `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.5.0\logs\a3perf_launcher.log`
- **Configuração salva:**
  `d:\PROJETOS\ARMA3PERFORMANCE\builds\v0.5.0\@a3perf\a3perf_config.json`
