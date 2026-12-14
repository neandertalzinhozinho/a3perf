# v0.9.15 · Etapa 4 · 13/12/2026

**Decisão de concorrência.** Rejeitar a divisão direta dos três laços e o lote de consultas de visibilidade na forma atual. Suspender a promoção da v0.9.14-fix após novo travamento. Preservar o binário para reprodução controlada.

## Base verificada

O SHA-256 do executável instalado coincide com o registrado pelo IDA no banco 154245 (`2fc7b04120b3f2425f021df2478721981fa48d2b70f6cfcc4f691636388361f6`). A leitura foi feita em cópia temporária do banco usando Hex-Rays. Os identificadores abaixo são relativos à base do módulo. Os nomes funcionais são interpretações.

Nos três pares finais do [Gate 3](RE_RESULTADOS.md), as cópias da DLL têm o SHA-256 aprovado `74CFECEB1251FA2EA7D653B6C2792B112ED39F286C07104844F4C8AED1E72304`. Os logs 7336, 22228 e 22164 registram mudanças de 50 para 75 ms no passo adaptativo. A configuração de 25 ms do executável original não representa toda a execução medida.

As amostras do Achado 13 são da v0.9.12. Os 22,63% inclusivos de visibilidade, 19,29% inclusivos de simulação e 3,34% exclusivos da compactação têm escopos diferentes. Não somar essas frações nem projetá-las nos 17,17 FPS do Gate 3.

## Sensores

Em um dos caminhos de `162F70`, `15E140` recebe P pares de 16 bytes e devolve o novo fim. O chamador remove a cauda antes de enviar `jobVisPar`. Há uma passagem pelos P pares, com custo adicional do predicado e das liberações. P pode crescer como o produto das dimensões. Outro caminho em `162F70` usa esse produto como limite e verifica o tempo a cada 200 iterações.

O filtro limpa uma marca na célula antes de chamar `15F420` e só a restaura se o teste passar. Uma segunda ocorrência da mesma célula pode observar a mudança. A compactação preserva ordem, transfere duas referências, zera a origem e libera referências anteriores via `15B780`. O último decremento pode alterar outro objeto. O predicado também usa chamadas virtuais.

O bloqueio de [consulta de visibilidade](src/dll/rv4_engine_hooks.cpp#L1264) cobre a chamada interceptada durante a fase ativa. Isso não demonstra exclusão mútua com toda a compactação. Preservar ordem, marcas, vida útil e remoção da cauda antes do consumo. Uma soma de prefixos resolveria apenas os índices de destino.

## Visibilidade de terreno

### Contratos confirmados offline em 13/12/2026

Na build 154245, 15C5D0 copia o par de 16 bytes (dono e prazo) para o registro compartilhado do lote. Cada item mantém uma referência ao registro. 15FE40 passa o endereço da cópia e o índice a 15EC40, depois sinaliza conclusão. 15FE90 sinaliza o pai e libera os itens e o registro. A reutilização da variável local em 162F70 é compatível com essa cópia. A cópia não inclui os limites do agrupamento do A3Perf. Não usar o endereço local, nem guardar o registro depois da conclusão. Em 15EC40 há atualização da matriz e substituição de referências no par. Nem o registro por lote nem índices distintos provam exclusividade da célula.

Em 161B5E0, a coleção seleciona uma região de 32 × 32 e pode crescer na ausência da região. Em 14F4120 cada posição local contém dois contadores saturados de quatro bits. O caminho observado em 161B5E0 pede incremento. Os dois contadores usam leitura e escrita do byte inteiro. A unidade mínima de exclusão é a célula dentro da região, mesmo para contadores distintos. Manter a ordem original no dono para mutações e para alterações da coleção. A árvore em 14F4270 também atualiza referências e um contador do nó. Não extrapolar a independência de células para os nós ou para o tempo de vida das referências.

O modelo [test_terrain_cells.py](tools/test_terrain_cells.py) cobre os 256 estados, quatro combinações de direção e duas ordens de gravação após leitura simultânea. A execução ordenada coincidiu com a referência. Em 1.920 de 2.048 casos de leitura desatualizada houve perda de atualização. Esse total descreve o modelo, sem estimar probabilidade em jogo ou explicar por si só a corrupção do alocador.

`14F7850` usa chamadas virtuais e altera o destino recebido. `1515B20` seleciona dois caminhos conforme o contexto. Em separado, `14F15F0` chama `14E4070` em três pontos. Um laço só avalia a próxima célula enquanto o produto acumulado supera 0,025. Reordenar multiplicações pode alterar tanto o arredondamento quanto as células visitadas. A relação direta entre as duas rotinas principais ainda não foi demonstrada.

Investigar lotes de consultas inteiras mantendo a ordem interna. Exigir destino exclusivo por consulta, contexto de terreno válido até o fim do lote, ausência de efeitos compartilhados nos métodos virtuais e publicação na ordem original. Comparar contagem, ordem e valores dos resultados com a execução serial. Se houver consumo imediato do resultado pela consulta seguinte, descartar esse lote.

## Simulação

`13E5AF0` prepara trabalho nativo, executa subpassos com `13EBE20`, percursos de listas e `13E8A60`, depois trata o restante. Em `13EBE20`, o primeiro grupo pode seguir um caminho baseado em distância. Os grupos seguintes usam `138A8A0` em sequência. A independência das entidades entre listas não foi estabelecida.

O [controle adaptativo](src/dll/rv4_engine_hooks.cpp#L278) já seleciona 25, 50 ou 75 ms. Preservar a sequência temporal e medir por faixa de passo. Verificar entidades repetidas, alterações de lista e dependências entre grupos antes de considerar divisão dentro de um subpasso.

## Concorrência e memória · segunda análise

| Região | Evidência | Decisão |
|---|---|---|
| Matriz de sensores | Em `160050`, a idade da célula pode disparar `163F50` mesmo com os dois índices válidos. Essa rotina escreve o valor, a marca, o instante e dados de posição na célula de 76 bytes. | Índices válidos não asseguram leitura pura. O bloqueio compartilhado admite dois acessos à mesma célula. A existência de uma colisão específica no travamento não foi demonstrada. |
| Consultas de terreno | O caminho `163F50 → 14F2520 → 14F15F0 → 14E4070` pode ocorrer durante a atualização da célula. A última rotina usa armazenamento temporário e chama métodos virtuais. No caminho distinto de `14F7850`, `18FDC60` altera comprimentos e copia dados em dois vetores do destino. `18D5F90` altera flags desse objeto. | Uma cópia rasa mantém referências aos mesmos vetores. Separar só a saída final não isola as escritas na matriz nem garante a vida útil dos objetos. Não executar esse lote em paralelo. |
| Simulação | `138A8A0` relê o tamanho da lista a cada iteração. `10F89D0` acumula tempo na entidade. `13E8A60` altera uma marca antes de chamar a operação da entidade. `13EBCF0` processa duas coleções entre fases de manutenção. | Uma divisão por índice não assegura entidade exclusiva. Preservar ordem, manutenção de listas e barreiras entre subpassos. |

O [código de sincronização](src/dll/rv4_engine_hooks.cpp#L1238) usa domínios diferentes para inserção por lista, acesso à matriz e atualização por proprietário. A decisão de leitura ou escrita consulta os índices antes de adquirir o bloqueio da matriz. Não há exclusão por célula nesse caminho. Os bloqueios por lista ou proprietário não demonstram exclusão entre acessos à mesma célula por caminhos diferentes. O sinalizador de fase com ordem relaxada não publica sozinho os dados dos trabalhadores.

Não manter uma trava nova durante chamadas virtuais ou durante a espera do grupo. As chamadas indiretas impedem provar uma ordem global de aquisição. A opção conservadora para investigação futura é serializar a fase inteira no dono original, mantendo alocação, atualização e liberação na ordem original. Isso precisa de validação própria antes de qualquer mudança na DLL.

### Vida útil e ordem

- Em 13C73D0, o caminho direto chama a unidade durante o percurso. O caminho enfileirado incrementa a referência da unidade, transfere o valor para a tarefa em 1396440 e move a tarefa em 402570. O callback 13B1E40 usa o endereço da tarefa original. Após o processamento do grupo, 13C73D0 limpa as referências da lista temporária via 15B780 antes de prosseguir para outro subpasso ou retornar. A referência da lista e a da unidade são objetos diferentes. A limpeza da lista não prova destruição da unidade. A captura antiga não transfere ao A3Perf a propriedade de nenhuma delas. A espera do lote adiado só começa depois do retorno e não cobre esse intervalo.

- O [envio nativo](src/dll/rv4_engine_hooks.cpp#L1422) empresta o functor da pilha, os vetores de resultados e contadores locais até a devolução de `138C700`. O caminho paralelo monta `ParallelFor sync`, publica tarefas, aguarda em `40A320` e só depois libera o armazenamento. O caminho serial executa em linha. Não prolongar a vida dos trabalhos além dessa barreira. Índices distintos de resultado não provam que os objetos do motor apontados são distintos.
- Na matriz, a marca manipulada pela compactação também é zerada por `163F50`. O valor, a marca, o tempo e as posições constituem uma atualização composta. A referência contada protege a vida da referência, sem garantir uma visão coerente de todos esses campos.
- Na simulação, `10F8390` acumula tempo no campo de deslocamento 456 e pode chamar um método virtual antes de subtrair o período. `10F89D0` usa outro acumulador em 452. `13C3AF0` testa várias listas pendentes e as processa em sequência. Nenhum desses caminhos fornece uma fotografia imutável das entidades.

## Travamento em 13/12/2026

Primeiro par em `builds/validation/local_mod_ab_20261213_182654_148_12984/`. No candidato, o log deixou de avançar às 18:30:12 durante o aquecimento. O RPT registrou avisos de ausência de resposta. A janela de 60 s iniciada às 18:30:37 teve zero quadros, T0 (TID 19016) com 0 ms de CPU e TID 3096 com 59.718,75 ms (99,5% de um processador lógico). Não atribuir FPS à rodada.

O contexto da thread 3096 no minidump local `hang.dmp` aponta para `tbb4malloc_bi_x64.dll+0xA315`, o mesmo endereço do Achado 15. A T0 estava em espera. A coincidência de endereço não identifica a origem da falha nem comprova uma segunda liberação. Os contadores de erros, avisos e falhas nativas da DLL ficaram zerados. Exigir também progresso de quadros e cobertura da janela.

A pilha bruta de 3096 contém valores compatíveis com `14F3BF0` e `14F4270`. A primeira rotina aloca um nó de 136 bytes e altera máscara e ponteiro no pai. A segunda é recursiva e pode chamar a primeira. Esses valores são pistas, sem reconstrução completa da pilha. Não atribuir o travamento à árvore nem à matriz sem demonstrar o caminho de chamada e os objetos compartilhados.

## Diagnóstico offline do alocador e contenção

Foi analisada uma cópia de `tbb4malloc_bi_x64.dll` com SHA-256 `AE77EE6D99A3C42D262C09CEE571221470C4127974F50F11206AB5ACFCEACF06`. O original não foi alterado.

1. No congelamento, a instrução anterior a `+0xA315` leu o próximo nó. O contexto salvo mostra RAX, RDX e RBX iguais a `0x12820112160`. O próximo nó é ele mesmo. O laço de incorporação das liberações remotas não alcança o terminador. O dump não guarda a escrita que produziu esse ciclo.
2. No par `local_mod_ab_20261213_183209_442_6984`, a thread 18100 sofreu `0xC0000005` antes da janela. Em `pool_malloc+deslocamento` (RVA `0xB0A3`), o endereço em R8 coincide com a cabeça da lista livre gravada no bloco. O valor `0x43F23D70A` é desalinhado e a leitura falhou. O log da DLL registra uma falha EXP-1. Não há histórico suficiente para atribuir as duas corrupções a um único escritor.
3. As referências A sem o mod tiveram 11,4 e 11,5 FPS. A thread mais antiga consumiu 64,05% e 64,32% de um processador lógico. O Windows não forneceu o nome da thread. Nenhuma candidata completou uma janela válida. Não existe novo perfil estável de T0 nem estimativa de ganho.

Os dois logs registraram `transplant=0` antes dos envios 12T. A condição anterior aceitava a disponibilidade da API como autorização. A contenção bloqueia a instalação dos hooks experimentais e a captura, inclusive com configuração antiga ligada. Sem captura, o motor mantém a ordem original das chamadas de sensores. A proteção não recupera um heap já corrompido e pode reduzir o ganho histórico.

Compilação Release isolada em `build_offline_quarantine`, sem nova versão ou instalação. O smoke test cobre as 64 combinações da política, a presença do marcador na DLL, oito testes C++ e duas suítes PowerShell. Três avisos de compilação (dois de alinhamento e uma variável não usada). Não foram executados os testes de launcher/DX11 e injeção externa. A validação offline não comprova estabilidade em jogo.

## Reconstituição da fila do congelamento das 18h29

Nos dumps FROZEN0 e FROZEN11, a estrutura do lote na pilha da thread 25556 aponta para 85 entradas distintas, sem nulos, com prioridade desativada. Há 82 entradas concluídas e três pendentes (3, 22 e 23). A pilha e os registradores da thread 3096 contêm a identidade de índice 22. Isso associa o trabalhador bloqueado a uma unidade, sem identificar o autor da escrita anterior. Só três das 85 identidades têm dados de objeto disponíveis e a de índice 23 não está entre elas. Os dumps não contêm o histórico de liberações.

O diagnóstico descarta uma unidade repetida nesse lote. Não descarta objetos internos compartilhados por unidades distintas. O caminho de atualização de terreno em `161B5E0` consulta e expande uma coleção, depois atualiza uma região. Contagem atômica de referências não serializa a mutação da coleção. Falta comprovar se houve dois escritores para a mesma região.

**Correção preventiva separada.** Antes, a detecção de duplicata em `begin` apenas desativava a prioridade. O envio ainda ocorria. A fila agora rejeita nulos, duplicatas e lotes acima do limite antes de rotacionar, preservando a ordem do caminho sequencial. Removido o caminho antigo do pool próprio. A quarentena continua ativa.

Foram atualizados apenas os executáveis de teste e suas dependências. O MSVC verificou a sintaxe do arquivo de integração com `/Zs` e indicou dois avisos de alinhamento. O smoke test passou em 8/8 CTests e duas suítes PowerShell. Doze threads de teste fizeram 12 mil iterações sobre filas sintéticas. A DLL de contenção anterior não inclui essa última alteração. Não houve execução do jogo.

## Verificações para uma futura implementação

1. Manter o jogo fechado. Investigar a origem das escritas e a propriedade dos objetos a partir dos dumps. Não repetir os pares antigos nem liberar o EXP-1 por configuração.
2. Cruzar as pilhas de visibilidade com os chamadores de `14F7850` e `14F15F0`. Identificar quem possui o destino, quando o consome e se leituras de terreno atualizam caches compartilhados. Documentar a ordem dos bloqueios antes de propor qualquer espera.
3. Só escolher uma intervenção após confirmar custo relevante e equivalência semântica. Manter a exigência do [planejamento mestre](PLANEJAMENTO_MESTRE.md) antes de escrever código ou compilar.
