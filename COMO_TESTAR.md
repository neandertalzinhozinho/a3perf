# Como testar e validar o A3Perf

Este guia separa testes offline de testes que iniciam o Arma 3. O estado completo, os gates de promoção e a ordem das etapas estão em [PLANEJAMENTO_MESTRE.md](PLANEJAMENTO_MESTRE.md), especialmente nas seções 8 e 11.

## Foco da janela e validade das medições

Para a thread principal de apresentação, consultar `Candidate.PresentCpu` quando `Status` for `Matched`. O percentual representa uma CPU lógica. A coluna `T0` no CSV representa o processador lógico 0. A thread de apresentação pode migrar entre processadores. Uma amostra de CPU não distingue espera por trabalho, bloqueio e tempo sem escalonamento. Evitar atribuir o tempo restante a qualquer uma dessas causas sem registro adicional.

Em 13/12/2026, o usuário relatou que a janela aparecia invisível e que usava Alt+Tab para continuar trabalhando no Windows 11. O coletor local [autotest_heavy_local_mod_ab.ps1](tools/autotest_heavy_local_mod_ab.ps1) solicita `-WindowStyle Hidden` e passa `-noPause`. O foco efetivo durante as coletas anteriores é desconhecido. Tratar FPS e T0 dessas rodadas como referências históricas com possível interferência. Não há evidência de que o foco explique a corrupção de memória.

1. Após cada correção, executar o smoke test e as regressões offline com o jogo fechado. Registrar resultados e limitações antes de propor uma build para teste manual.
2. No próximo teste manual autorizado, manter o jogo visível e em primeiro plano desde o aquecimento até o fim da coleta, tanto no original quanto na candidata. Usar a mesma missão, mods, resolução e configurações, com carga de fundo semelhante.
3. Registrar perda de foco, minimização ou Alt+Tab. Separar essas rodadas das comparações em primeiro plano. Para estimar o efeito do foco, comparar a mesma build nas duas condições, sem mudar as demais variáveis.

## Estado atual

**Gate 3 aprovado na `v0.9.15` (`builds/v0.9.15/`).** O coletor local agora usa `-WindowStyle Normal` e `-SensorMode SafeNative` por padrão (verificando contenção do `EXP-1`, telemetria ativa e zero falhas). Em 3/3 pares A/B consecutivos com janela visível em `a3perf_heavy.Altis`, a `v0.9.15` obteve **`12,34 → 17,44 FPS (+5,11 FPS / +41,4%)`** e `p95` médio **`111,00 → 90,33 ms (-18,62%)`**, com `0 crash`, `0 [ERR]` e `0 [WRN]`. Após qualquer alteração futura, execute `./tools/smoke_offline.ps1 -BuildDir build_v0915` antes de testar em jogo.

O modo `Quarantine` no coletor local exige marcador da suspensão, telemetria de execução e ausência de atividade experimental. É exclusivo para diagnóstico e não promove a versão 12T. Os exemplos de jogo abaixo dependem de nova autorização.

- **`v0.9.12`**: build com resultado A/B anterior registrado; serve como referência histórica validada. O ganho reportado foi medido em `a3perf_heavy.Altis`, não no cenário de referência atual Atlas War + 46 mods.
- **`v0.9.13`**: tentativa revertida após faults de acesso e desligamento da estratégia experimental pelo circuito de proteção. Não use como candidata.
- **`v0.9.14`**: reprovada no primeiro teste via Intercept. O jogo encerrou com AV em `tbb4malloc_bi_x64.dll` antes de LIVE e da janela de medição. Causa não confirmada. Não repetir o pacote inalterado.
- **Checagens offline**: preparação do agregador A/B e validação com dados de teste não iniciam o jogo e não contam como benchmark da candidata.

Feche qualquer instância do Arma 3 antes de iniciar o procedimento automatizado abaixo. O script de A/B inicia o jogo e o encerra ao final de cada rodada. Ele passa `-useBE=0`, mas o último crash ocorreu apesar desse argumento e o estado efetivo do BattlEye não foi confirmado por outro sinal. Confirme o estado no RPT/log antes de interpretar uma nova tentativa. Nenhum arquivo da instalação do jogo é editado pelo script.

## A/B com mod local e addon de telemetria

Use [`tools/autotest_heavy_local_mod_ab.ps1`](tools/autotest_heavy_local_mod_ab.ps1) para comparar a missão instalada `a3perf_heavy.Altis` em condição baseline e com a DLL candidata carregada como mod local.

- A telemetria comum às duas rodadas vem do addon em `builds\telemetry\@telemetry\addons\a3perf_telemetry.pbo`.
- O baseline carrega o addon de telemetria, CBA e mods opcionais, sem `@a3perf`.
- A rodada candidata carrega a mesma lista mais a pasta local candidata `@a3perf`.
- O addon coleta amostras de frametime no RPT. Na rodada candidata, o script também procura evidências de carregamento do core e de atividade de `uSens` no log da DLL.
- Os perfis são novos e isolados por rodada. O script registra hashes da missão instalada, DLL candidata e PBO de telemetria e grava `pair.json` em `builds\validation\local_mod_ab_<timestamp>_<pid>\`.

Uma chamada executa **um par** A/B. Para cumprir o gate, execute pelo menos três pares com os mesmos parâmetros e cenário:

```powershell
.\tools\autotest_heavy_local_mod_ab.ps1 `
  -CandidateMod '<pasta de uma futura candidata autorizada>' `
  -AdditionalMods @('D:\caminho\para\mod1', 'D:\caminho\para\mod2')
```

Parâmetros disponíveis:

- `-CandidateMod` (obrigatório): pasta do pacote local que contém `intercept\a3perf_x64.dll` e `addons\a3perf_core.pbo`.
- `-Arma3Dir`: raiz da instalação. O padrão está configurado no script.
- `-TelemetryMod`: pasta local do addon de telemetria; por padrão usa `builds\telemetry\@telemetry`.
- `-CbaMod`: pasta do CBA; por padrão usa o caminho Workshop configurado no script. Passe outro caminho se necessário.
- `-AdditionalMods`: caminhos de mods adicionais, iguais em A e B. Use os mesmos 46 mods do cenário de referência quando aplicável.
- `-WarmupSec` e `-MeasureSec`: aquecimento (padrão 25 s) e duração medida por rodada (padrão 60 s).

O script interrompe se o Arma 3 já estiver aberto, se arquivos obrigatórios faltarem, se o baseline carregar A3Perf ou se a candidata não produzir as evidências de telemetria esperadas. Inspecione os JSONs, RPTs e logs guardados na pasta da execução; não use somente a mensagem final do script como relatório completo.

## Gates para promoção

De acordo com as seções 8 e 11 do planejamento mestre:

1. Faça pelo menos **três pares A/B** com cenário idêntico e janela de medição controlada por relógio real.
2. Exija cobertura de amostras ≥80% da janela em cada rodada, amostras válidas, e ausência de interrupção, crash, `[ERR]`, `[WRN]` ou faults.
3. Registre FPS médio, p95 de frametime, uso por thread e `[FrameBudget]`. O `fpsMin` do RPT não é p95. A média dos p95 por rodada não é um p95 global agrupado.
4. O agregador aceita promoção se o ganho médio for ≥3 FPS **ou** a redução na média dos p95 por rodada for ≥5%; todos os pares fornecidos precisam ser válidos.
5. Valide também o cenário fixo Atlas War Simulator + 46 mods e a missão VR de 240 IA. O script acima testa `a3perf_heavy.Altis`; mesmo com 46 mods passados em `-AdditionalMods`, ele não troca a missão para Atlas War.

Não declare a `v0.9.14` validada nem anuncie ganho antes de cumprir esses gates e documentar os artefatos. O resultado histórico da `v0.9.12` não pode ser atribuído à candidata. As checagens offline existentes também não substituem a execução A/B em jogo.

## Resultado e limitações do teste local

O script mede `a3perf_heavy.Altis`, verifica cobertura temporal e coleta FPS médio, `fpsMin` indicativo, p95 de frametime, CPU total/por thread e telemetria do core. O agregado compara a média dos resultados de cada rodada e não pode descartar silenciosamente pares inválidos. A missão Atlas War e a missão VR de 240 IA precisam de validação própria para atender ao cenário de referência.

Arquivos que ajudam a interpretar os resultados:

- [Planejamento mestre e status dos gates](PLANEJAMENTO_MESTRE.md)
- [Agregador e validação offline das métricas](tools/autotest_heavy_metrics.ps1)
- [Coleta de janelas de frametime e cobertura](tools/autotest_heavy_collection.ps1)
- [Addon de telemetria](tools/telemetry_addon/config.cpp)
