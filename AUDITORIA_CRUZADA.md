# Auditoria cruzada — `ARMA3PERFORMANCE` (principal) × `D:\GAMBIARRAS\ARMA3CPUGAMG` (agente independente)

Data: 2026-12-12

## 0. Objetivo (INEGOCIÁVEL — atualizado)
**Remover a limitação de uso de CPU do Arma 3 e distribuir o processamento da thread principal por TODOS os núcleos/threads (Ryzen 5 4600G 6C/12T), para atingir 60 FPS (≤16,67 ms, p95 ≤22 ms) em missões pesadas, em qualquer modo e com qualquer modpack, sem lista manual de mods e sem tocar nos arquivos do jogo.**
Culling/caps de budget são apoio, nunca o objetivo. O objetivo NÃO pode ser reescrito como "reduzir T0 onde o motor permitir" (como o outro projeto fez no seu mestre §1).

## 1. Fato crítico: o jogo foi atualizado
- Instalado agora: `2.22.0.154245` (exe de 11/12/2026 17:39, 42.733.888 B). Nossos testes e a v0.9.4 são da **154220**.
- Todas as assinaturas/RVAs da v0.9.4 (principal) são 154220 → **na 154245 nossos hooks não instalam** (precisa de tabela por build).
- O outro projeto já tem detecção de build + tabela `rv4_v245` (RE-0a/0b/0c). Isto é o que mais falta no principal.
- PostSimEntities (nosso hook da v0.9.4) na 154245: assinatura 16 B casa em hit único em **RVA `0x13EAB70`** (verificado nesta auditoria; 154220 = `0x13D5930`).

## 2. Divergência de base
O outro projeto partiu do commit v0.9.3 (`abd7c1c`) e **não tem** a v0.9.4 do principal.

| Item | Principal (v0.9.4) | Outro (0.9.5 local, não commitado) |
|---|---|---|
| Boot 12T (`-enableHT -cpuCount -exThreads -hugePages`) + auto-sync launcher oficial | ✅ | ✅ (herdado) |
| `SimulateScripts` budget SQF+FSM, rollback fix | ✅ | ✅ (herdado) |
| `uSens` hard cap wall-clock + top-8 prioridade | ✅ | ❌ |
| `PostSimEntities` LOD (PMF 16 B) | ✅ | ❌ |
| Gate automático de SceneDraw, guard afinidade 12T, sanitizer `@a3perf` | ✅ | ❌ |
| Detecção de build + tabela 154245 completa (RE-0a/b/c) | ❌ | ✅ |
| `parallel_for` corrigido (UAF/deadlock chamado de worker) + teste | ❌ (bug latente) | ✅ |
| Versão única CMake → header + VERSIONINFO | ❌ | ✅ |
| Culling visual OFF por default + piso `visual_clear_floor_m=2000` (bug "árvores sumindo") | ❌ | ✅ |
| Harness de autotest autônomo (`autotest_game.*`, `autotest_standalone.ps1`, missão VR 240 IA, `--inject` CLI) | ❌ | ✅ |
| Docs consolidados / UI honesta | doc mestre defasado (diz v0.9.2) | ✅ |
| RE do submit de jobs (`407600→405DB0→4089F0→40A320`, item cSim, consumidores de `GetWorkerCount`) | parcial | ✅ (RE-1) |

## 3. Achados do outro projeto que valem ouro
1. **EXP-1 (sensores fora da T0) falhou de 3 formas — não repetir:**
   - fila do motor: desc de `SimEntParallel` é singleton persistente (`0x14254EA80` na 245), transliteração insegura (AV `0x13E65FE`);
   - pool próprio: crash do motor (FastAlloc/contexto por-thread ausente em threads nossas; AV ≈ `0x51166F`).
   Conclusão: executar corpo de IA em thread nossa é inviável; só worker `enfWorkShort` do motor tem contexto válido.
2. **`FastAlloc` não é atômico**; corpos que inserem em listas da unidade precisam serializar.
3. `GetWorkerCount`: ao menos um consumidor (`0x184A422`) itera cnt+1 entradas de array → não inflar (coerente com nosso crash de scratch buffer).
4. Bug visual real: `should_render_cell` pula célula inteira (vegetação+prédios+soldados) e o alvo adaptativo encolhe até 320 m → árvores sumindo. O principal tem o mesmo código (e a v0.9.4 liga culling/gate automático de SceneDraw!) → risco de regressão visual.
5. Telemetria na 245 (missão pesada): uSens 4,3–13,3 ms e Other 24–33 ms nos picos — mesmo perfil do principal.
6. Autotest autônomo elimina o ciclo "compilar → você abre o jogo".

## 4. O que o principal tem e o outro perdeu/ignorou
- Ganho real medido: 12 workers no boot levou CPU de 18–23% → 48–78% e FPS pesado 35 → 46–58 (v0.9.3).
- Descoberta: parâmetro `budget_sec` do `SimulateScripts` regula SQS+SQF spawn+FSMs de IA juntos.
- Fix do loophole `(1-priority)*elapsed` no uSens (6,97 ms → ≤2,2 ms).
- Medição de que a DLL custa 0,7% da T0 e que 21,7% da T0 espera workers retardatários (`GJobManager::Wait`).
- Banco IDA 9.3 já decompilado (`scratch\arma3_re.i64`), mais rápido que o Ghidra deles.

## 5. Divergências de direção (decidir)
- O outro projeto rebaixou o objetivo e declarou "pool próprio inviável"; M3 (HC em processo separado) é mantido por ele como única via real. Isso confirma: dentro da T0 só o próprio motor (workers de boot) paraleliza.
- Ele rejeitou transplante via fila do motor como "bloqueado"; a RE-1f segue em aberto. Alternativa aqui: aproveitar o que o **motor já paraleliza** (cSim, PhysX, `ParallelFor`) e reduzir a espera de retardatários (21,7% da T0), em vez de portar IA.

## 6. Plano de junção proposto (base = principal v0.9.4, importar do outro)
1. **J1** Portar do outro: detecção de build + `rv4_v245` + `ActiveRv4Table`; acrescentar PostSimEntities `0x13EAB70` e demais RVAs v0.9.4 (uSens cb, SimulateScripts etc. já têm) na tabela 245, com verificação por assinatura (SKIP seguro se não casar).
2. **J2** Portar `parallel_for` corrigido + testes Phase2; versão única; culling visual OFF por default + piso 2000 m (e proteger o gate automático de SceneDraw da v0.9.4 contra o bug de scenery).
3. **J3** Portar autotest autônomo (validar na 245 sem o usuário abrir o jogo).
4. **J4** Revalidar com 1 compilação: ctest + smoke + autotest + sua missão pesada; A/B 12T on/off.
5. **J5** Próximo ganho real contra o objetivo (RE no IDA, sem compilar): (a) 21,7% de espera por retardatários no `GJobManager::Wait` (balanceamento dos 24 chunks/work-stealing); (b) congelar entidades distantes no PhysX/cSim via Dynamic Simulation nativa; (c) M3 HC automático como válvula para batalhas 4.000+ entidades.
6. Consolidar docs num único `PLANEJAMENTO_MESTRE.md` com este objetivo.

## 7. Riscos
- Mesclar `rv4_engine_hooks.cpp` (114 KB vs 101 KB, ambos divergentes) é o ponto de maior conflito → merge manual por função, não por arquivo.
- Nunca ligar EXP-1 nem criar workers pós-boot.
