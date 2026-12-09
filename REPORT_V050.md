# Relatório Técnico de Teste — A3Perf `v0.5.0`

> **Status:** **Registro Histórico (`v0.5.0`).** Todos os 3 problemas identificados aqui foram resolvidos nas versões `v0.5.1`–`v0.7.1`. Ver **[PLANEJAMENTO_MESTRE.md](PLANEJAMENTO_MESTRE.md)** para o estado atual.

**Data:** 2026-12-07  
**Sessão analisada:** `arma3_x64.exe` (PID `26160`, build `2.22.154220`, ~50+ mods + missão `[AAL]` com 68 grupos / 158 unidades / 24 veículos / 320 scripts `spawn`)  
**Hardware:** AMD Ryzen 5 4600G (6C/12T, 2 CCXs) + NVIDIA GeForce RTX 5060 Ti + 24 GB RAM  
**Arquivos de origem:**
- `builds\v0.5.0\@a3perf\intercept\logs\a3perf_26160.log`
- `builds\v0.5.0\@a3perf\intercept\logs\a3perf_metrics_26160.csv` (415 s)
- `C:\Users\tromb\AppData\Local\Arma 3\Arma3_x64_2026-12-07_23-41-20.rpt`

---

## 1. Resultado Empírico do Benchmark A/B (`15s OFF → 15s ON`)

```text
OFF = 39.4 FPS (p95 31.17 ms)  ->  ON = 39.7 FPS (p95 30.30 ms)  |  Ganho: +0.3 FPS (+0.8%)
```

| Métrica | Fase 1 (`STOCK OFF`) | Fase 2 (`A3PERF ON`) | Veredito |
| :--- | :---: | :---: | :--- |
| **Células 50×50 m desenhadas / cortadas** | `345` / `0` | `25` / `308–440` (~92% cortadas) | Hook `+0x13B9280` funcionou 100%, sem crash |
| **Entidades atualizadas / fatiadas (`+0x13B3580`)** | `2.967` / `0` | `844` / `2.114` (~71% fatiadas `4x`) | Hook `+0x13B3580` funcionou 100%, sem crash |
| **Afinidade real do processo (`PID 26160`)** | `0x3F` (CCX0 apenas) | `0x3F` (CCX0 apenas) | **BUG CRÍTICO** — `0xFC0` rejeitado pelo Windows |
| **FPS médio / p95** | `39.4 FPS` / `31.17 ms` | `39.7 FPS` / `30.30 ms` | Gargalo dominante da cena era SQF/IA, não render |

---

## 2. Três Descobertas Críticas (Causa Raiz)

### Problema 1 — Bug de Afinidade: `ProcessAffinity = 0x3F` bloqueou o Isolamento CCX1 (`0xFC0`)
- Ao criar a configuração inicial da `v0.5.0`, o `LauncherUI` selecionou o preset `MultiCoreHC` (`pin_client_to_ccx0 = true`).
- Na auto-injeção, `Injector::apply_process_tuning(pid, true)` aplicou **`SetProcessAffinityMask(arma3_x64.exe, 0x003F)`**, restringindo **todo o processo** aos 6 threads do CCX0 (`T0–T5`) e proibindo `T6–T11`.
- Em seguida, o `ThreadRedistributor v5` tentou aplicar `SetThreadAffinityMask(hSec, 0x0FC0)` (`T6–T11`). No kernel Windows NT, `SetThreadAffinityMask` falha silenciosamente (`return 0`, `ERROR_INVALID_PARAMETER`) sempre que a máscara da thread não é subconjunto da máscara do processo (`0x3F & 0xFC0 == 0`).
- **Consequência:** todas as 74 threads secundárias do Arma 3 ficaram confinadas dentro do CCX0 competindo pelo cache L3 com a Main Thread `T0` (`T0=60%`, `T2=55%`, `T4=62%`, enquanto `T6–T11` ficaram entre `3%` e `20%`), e o próprio Benchmark A/B não pôde restaurar `0xFFF` na fase OFF.

### Problema 2 — O Gargalo Real da Missão `[AAL]` Está na VM SQF e nos Blocos *Unscheduled*
- O diagnóstico interno do `[AAL]` no `.rpt` expôs a causa exata do teto de ~39 FPS e das quedas para 15 FPS:
  ```text
  fps=32 (min 15) | groups=68 units=158 (localAI=157) veh=24 | scripts spawn=320 | schedLateMs=142 (max 600)
  kernelCaptureBlock unscheduled=51ms | rbSpawnGroup unscheduled=45ms | reqRow elapsedPeak=2548ms
  ```
- Com `320` scripts `spawn` ativos, o agendador SQF consome 100% da cota de `3 ms/frame` em todos os frames (`schedLateMs` até `600 ms`), somado a blocos *unscheduled* de `45–51 ms` executados em um único frame na Main Thread.
- Como cortar 92% das células de render e 71% das atualizações de áudio/efeitos praticamente não alterou o FPS nesse cenário, fica comprovado que a Main Thread está gasta majoritariamente em **VM SQF (`+0x360A00` / `+0x349500`) + IA local (`157` unidades)**.

### Problema 3 — Controlador Adaptativo Cortou Visual ao Máximo (`320 m` / `4x`) Sem Ganho Mensurável
- Como o FPS permaneceu em ~40 (abaixo da meta de 60 FPS) por culpa de SQF/IA, o controlador adaptativo manteve `ObjCut = 320 m` e `Stride = 4x` continuamente, degradando a distância visual sem retorno de FPS.

---

## 3. Plano de Correção Executado na `v0.5.1` (`builds\v0.5.1\`)

1. **Correção Real da Afinidade de Processo (`0xFFF`) & Isolamento CCX1 (`0xFC0`):**
   - Garantir que `SetProcessAffinityMask(GetCurrentProcess(), full_mask)` (`0xFFF` em 12 threads) seja sempre aplicado antes de distribuir threads quando não há sessão Multi-Core HC ativa, e mudar o preset padrão inicial do Launcher para `Balanced` (`pin_client_to_ccx0 = false`).
   - Validar o retorno de `SetThreadAffinityMask` em `ThreadRedistributor v6` (logando sucessos vs. falhas reais).
2. **Recuo Automático Sem Ganho (*No-Gain Rollback*):**
   - No `AdaptiveRv4Controller`, se o corte agressivo (`ObjCut < 600 m` ou `Stride >= 2`) não produzir melhoria mensurável de frame time (`>= 1,2 ms` ou `>= 5%`) após ~5 segundos, o controlador recua suavemente para preservar a qualidade visual (evitando cortar objetos a `320 m` à toa quando o gargalo for 100% SQF).
3. **Telemetria / Instrumentação Direta da VM SQF (`+0x360A00` / `+0x349500`):**
   - Adicionar medição de tempo gasto na VM SQF e exposição ao vivo no `F9` / CSV / Log para quantificar exatamente quanto de cada frame (em `ms` e `%`) está sendo consumido por scripts SQF versus renderização/entidades, preparando o terreno para o offload real da IA (`v0.6.0` Auto-Clone HC).
