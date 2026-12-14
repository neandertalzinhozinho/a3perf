# Estado atual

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
