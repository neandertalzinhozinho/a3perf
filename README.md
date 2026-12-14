# A3Perf — ponte de desempenho RV4 para Arma 3

O projeto investiga formas de distribuir trabalho do Arma 3 entre os 12 threads do Ryzen 5 4600G, com meta de 60 FPS estáveis em missões pesadas. Essa meta ainda não foi atingida. O planejamento vigente, as métricas de sucesso e as etapas de retomada estão em [PLANEJAMENTO_MESTRE.md](PLANEJAMENTO_MESTRE.md).

## Estado das versões

**13/12/2026 — Build estável vigente: `builds/v0.9.15/` (Gate 3 aprovado 3/3).** Não usar `v0.9.14` nem `v0.9.14-fix`.

| Versão | Estado documentado |
|---|---|
| **`v0.9.15`** | **Build estável recomendada (`builds/v0.9.15/`).** Corrige o bug de ABI `XMM1` em `AiBrain::UpdateSensors` (`0x15B24E0`), compila o `EXP-1` fora do caminho ativo (eliminando corrupção no `tbb4malloc_bi_x64.dll`), blinda `jobVisPar`, `GetWorkerCount` e transições de `CullingRuntime`/`DynSimRuntime`. Aprovada em `9/9` CTests + smoke offline e em **3/3 pares A/B consecutivos com janela visível** em `a3perf_heavy.Altis`: **`12,34 → 17,44 FPS (+5,11 FPS / +41,4%)`**, `p95` médio **`111,00 → 90,33 ms (-18,62%)`**, `0 crash`, `0 [ERR]`, `0 [WRN]`. |
| `v0.9.12` | Build com validação A/B anterior registrada; mantida apenas como histórico. |
| `v0.9.13` | Tentativa revertida após faults de acesso; não usar. |
| `v0.9.14` / `v0.9.14-fix` | Reprovadas/suspensas por corrupção de freelist em `tbb4malloc_bi_x64.dll` causada pelo `EXP-1`. Não usar. |

O teste offline do agregador A/B verifica cobertura, validade dos pares, métricas e limiares com dados de entrada. Ele não inicia o jogo e não comprova FPS, estabilidade nem distribuição de CPU da candidata. Consulte a seção 11 do planejamento para o estado detalhado dos gates.

## Validação em jogo

O fluxo local automatizado está em [`tools/autotest_heavy_local_mod_ab.ps1`](tools/autotest_heavy_local_mod_ab.ps1). Ele compara a missão instalada `a3perf_heavy.Altis` em duas rodadas com perfis isolados:

- **A — baseline:** mod de telemetria compartilhado, CBA e mods opcionais; sem `@a3perf`.
- **B — candidata:** mesmos mods e telemetria, mais a pasta local `@a3perf` candidata.

O addon de telemetria compartilhado fica em [`builds/telemetry/@telemetry`](builds/telemetry/@telemetry). O script registra hashes da DLL, do PBO de telemetria e do `init.sqf` instalado; passa `-useBE=0`; e não altera a missão instalada. No teste que falhou esse argumento estava na linha de comando, mas o estado efetivo do BattlEye não foi confirmado independentemente. O RPT não identificou BattlEye como causa. O script inicia e encerra o Arma 3. Uma execução gera um par A/B; para promoção são necessários ao menos três pares válidos e estabilidade aprovada.

Exemplo de uma rodada:

```powershell
.\tools\autotest_heavy_local_mod_ab.ps1 `
  -CandidateMod '.\builds\v0.9.15\@a3perf' `
  -AdditionalMods @('D:\caminho\para\mod1', 'D:\caminho\para\mod2')
```

`-CandidateMod` é obrigatório. Os caminhos em `-AdditionalMods` são aplicados igualmente a A e B; o script também tem parâmetros `-Arma3Dir`, `-TelemetryMod`, `-CbaMod`, `-WarmupSec` e `-MeasureSec`. Os padrões são 25 s de aquecimento e 60 s medidos por rodada. O resultado JSON e os artefatos ficam sob `builds/validation/local_mod_ab_<timestamp>_<pid>/`. O script exige que não haja outra instância de `arma3_x64.exe` em execução.

## Critérios antes de declarar resultado

O plano mestre exige cenário idêntico, pelo menos três repetições A/B e relatório de FPS médio, p95 de frametime, uso por thread e `[FrameBudget]`. Para cada par, a cobertura observada deve ser ≥80%, e as amostras/logs não podem conter interrupção, crash, erros, avisos ou faults. A promoção requer ganho médio ≥3 FPS ou redução ≥5% na média dos p95 por rodada. `fpsMin` não substitui p95; a média de p95 por rodada não é um p95 agregado global.

O script local mede a missão `a3perf_heavy.Altis`; fornecer 46 mods opcionais não transforma essa missão no cenário Atlas War Simulator. A validação final também precisa cobrir o cenário de referência Atlas War Simulator + 46 mods e a missão VR de 240 IA, conforme a seção 8 do [planejamento mestre](PLANEJAMENTO_MESTRE.md). Não há resultados atuais de A/B da `v0.9.14` nem validação atual nesse cenário.

## Requisitos e limites

- Windows x64, instalação local do Arma 3 compatível com a tabela de assinaturas RV4 usada pela build e sem BattlEye para o fluxo de autoteste.
- A instalação do jogo não deve ser modificada. O fluxo local registra o hash da missão e compara antes/depois.
- Hooks e técnicas dependem de endereços e assinaturas do motor. Leia os gates do planejamento antes de testar uma versão candidata.
- As afirmações de recursos nas análises antigas, como `ANALISE_RE_RV4_V053.md`, `ANALISE_RE_RV4_V080.md` e `ULTRAPERFARMA3/`, são históricas. O [PLANEJAMENTO_MESTRE.md](PLANEJAMENTO_MESTRE.md) é a fonte atual de estado e próximos passos.

## Documentação

- [Planejamento mestre, status e critérios de promoção](PLANEJAMENTO_MESTRE.md)
- [Procedimento de teste local e interpretação de resultados](COMO_TESTAR.md)
- [Resultados da engenharia reversa 154245](RE_RESULTADOS.md)
