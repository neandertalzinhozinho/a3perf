# RE — Extração Total do `arma3_x64.exe` (plano + estado honesto)

Atualizado: 2026-12-12 · Parte do objetivo inegociável: **fazer o Arma 3 usar 100% da CPU** (ver `PLANEJAMENTO_MESTRE.md` §1).

## 1. Estado real (sem enfeite)
| Item | Situação |
|---|---|
| IDA Pro 9.3 + Hex-Rays | Usado. Banco `scratch\arma3_re.i64` (261 MB, auto-análise completa do exe **154220**). |
| Decompilação | **Cirúrgica**: ~dezenas de funções (SimulateScripts, uSens, GJobManager, PhysX scratch, PostSimEntities…) ≈ 0,5 MB de C. **Nunca foi extraído 100% do executável.** |
| Ghidra 12.2 | Usado só pelo projeto paralelo (headless `-noanalysis` + callees) para ~15 funções do 154245. |
| Frida / x64dbg / ret-sync | **Nunca usados.** Toda evidência é estática + amostragem RIP. Zero tracing dinâmico de submit/worker. |
| Diaphora / capa / yara / floss / rizin / ImHex | Instalados em `D:\TOOLS`, **não usados**. |
| Build 154245 (instalada) | **Sem banco IDA próprio.** RVAs vieram de scan AOB/xref pontual. |
| Ofuscação/packing | **Nunca verificado formalmente** (entropia/seções/anti-debug). Assumido "sem packer" por o IDA ter analisado normalmente. |
| Nomes/estruturas | Poucos símbolos manuais; sem RTTI recuperada, sem tipos de `World`, `Entity`, `GJobManager`, `cSim`, `AIBrain`. |

Consequência: cada hook novo custa dias porque redescobrimos o motor função por função. O diferencial do projeto (RE) ainda não foi usado em escala.

## 2. Meta da extração total
Ter um **mapa completo e navegável do motor** (funções nomeadas, vtables/RTTI, structs, grafo de chamadas, loops paralelizáveis, alocadores, locks) para 154220 **e** 154245, regenerável por script a cada update do jogo.

### Entregáveis
1. **E1 — Banco IDA 154245** + auto-análise completa (e import dos nomes do 154220 via Diaphora).
2. **E2 — Dump total Hex-Rays**: todas as funções decompiladas em `re_out\<build>\*.c` (índice JSON: RVA, tamanho, callers/callees, strings referenciadas, chamadas a APIs de sync/alloc).
3. **E3 — RTTI + vtables**: classes do RV4 (`World`, `Entity*`, `AIBrain`, `AISubgroup`, `GameState`, `ScriptVM`, `GJobManager`, `cSim`, `Landscape`…) com layout inferido (offsets mais acessados por classe).
4. **E4 — Strings/xrefs**: todo texto do motor (`enfWork*`, `ParallelFor`, profiler markers, nomes de comandos SQF) → mapeia cada comando SQF ao seu handler C++ (ex.: tabela de `GameState` com ~2.000 comandos).
5. **E5 — Mapa de concorrência**: todo uso de `CreateThread`, `WaitForSingleObject`, `Interlocked*`, `SRWLock/CRITICAL_SECTION`, TLS (`TlsGetValue`, `gs:`) com funções donas → onde o motor já é paralelo, onde há lock global, e qual estado é por-thread (a chave do transplante).
6. **E6 — Mapa de alocação**: `FastAlloc`/`tbb4malloc`/`malloc` e sua thread-safety (a causa de todas as falhas de EXP-1).
7. **E7 — Candidatos a paralelização**: loops por entidade/grupo/unidade com análise de escritas compartilhadas (ranking automático por pureza × custo na T0).
8. **E8 — Tabela de RVAs automática**: gerador que, a cada build, resolve todos os RVAs dos hooks por assinatura+diff (substitui scan manual; alimenta `rv4_v2xx`).
9. **E9 — Verificação de ofuscação**: entropia por seção, imports ocultos, strings cifradas (floss), checks anti-debug, regiões com código gerado em runtime; `capa`/`yara` no exe e nas DLLs do motor.

## 3. Pipeline (ferramentas → entregável)
| Etapa | Ferramenta | Saída |
|---|---|---|
| Auditoria de packer | `die`, `pe-bear`, `floss`, entropia | E9 |
| Análise full 154245 | `idat -A` (headless) | E1 |
| Transferência de nomes 154220→154245 | **Diaphora** (export SQLite dos 2 bancos + diff) | E1, E8 |
| Decompilação massiva | IDAPython + Hex-Rays, **N processos IDA em paralelo** (cada um processa fatia de funções em cópia do `.i64`) | E2 |
| RTTI/vtables/structs | IDAPython (`??_R4` / MSVC RTTI), heurística de offsets | E3 |
| Strings/comandos | IDAPython + floss | E4 |
| Concorrência/alocação | IDAPython (xrefs a APIs) + capa | E5, E6 |
| Ranking de paralelização | script sobre E2/E5/E6 | E7 |
| **Verdade dinâmica** | **Frida** (spawn do jogo, hook em `ParallelFor`/enqueue/wake/Wait/FastAlloc, histograma de quem submete o quê e em qual thread) + **x64dbg** (breakpoints condicionais) | valida E5–E7 |
| Orquestração | `run_workflow` (agentes lendo E2 por módulo) | resumo por subsistema |

### Estimativa de tempo (hardware: 12T)
- Auto-análise IDA 154245: ~10–20 min (uma vez; o 154220 já existe).
- Diaphora diff: ~15–30 min.
- Decompilação total (~100k+ funções): serial > 3 h; **com 8–10 processos IDA paralelos ≈ 25–40 min**.
- Frida tracing: ~1 h para montar scripts + sessões automáticas de 3–5 min (usando o autotest).
- Total até E1–E8: ~3–4 h de relógio, em grande parte automático.

## 4. Como isso destrava o objetivo (CPU 100%)
- **E5+E6** respondem de uma vez o que bloqueou EXP-1: qual contexto/TLS o `enfWorkShort` possui e como entrar nele legitimamente (hook do loop do worker), e quais alocações exigem serialização.
- **E7** escolhe com dados (não palpite) os próximos loops da T0 a transplantar (sensores, planning, PostSim, partes do PhysX).
- **Frida** mostra em tempo real quem espera quem (`GJobManager::Wait` 21,7% da T0) → base da Frente B.
- **E8** elimina o custo de cada update do jogo (154220→154245 custou um projeto inteiro).

## 5. Ordem de execução proposta (sem compilar o produto)
1. E9 (auditar packer/ofuscação) — 10 min.
2. E1 (+Diaphora) — banco 154245 com nomes.
3. E2/E3/E4 em paralelo multiprocesso.
4. E5/E6/E7 + Frida com o autotest.
5. Relatório `RE_RESULTADOS.md` com a lista priorizada de transplantes → só então escrever código.

## 6. Resultado E9 � auditoria de packer/ofusca��o (12/12/2026, build 154245)
- DIE: MSVC 14.43 / VS2022, assinado (Authenticode), **prote��o: SteamStub x64**.
- Se��es (entropia): `.text` 6,46 (c�digo normal, **n�o cifrado em disco**), `.rdata` 6,09, `.data` 5,21, `.pdata` 6,96, `.rsrc` 6,76, `.reloc` 5,46, **`.bind` 232 KB entropia 7,96 = stub SteamStub (cifrado)**, overlay 12 KB (7,66 = assinatura).
- Conclus�o: **o c�digo do motor (.text) � analis�vel direto do arquivo**; SteamStub s� protege o entry point (.bind). N�o h� ofusca��o de l�gica nem virtualiza��o no RV4. Cuidado apenas para (a) n�o confundir o stub `.bind` com c�digo do motor e (b) usar dump da mem�ria (Frida/x64dbg ap�s o entry) se alguma regi�o mudar em runtime. Para an�lise est�tica, o .exe de disco basta.
