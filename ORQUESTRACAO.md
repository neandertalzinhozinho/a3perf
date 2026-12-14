# Orquestração de agentes

## Princípios

- O agente principal planeja, decide prioridades, revisa as evidências relevantes, integra alterações e comunica o resultado.
- Se delegar, use um único subagente por padrão. Use mais somente para tarefas independentes, sem sobreposição de edições e com vantagem clara.
- Inicie o subagente sem histórico completo por padrão. Forneça apenas objetivo, contexto e arquivos necessários. Subagentes não delegam novamente.
- Cada subagente relata em até 300 palavras o resultado, evidências, verificações, limitações e arquivos alterados.
- Leia apenas os trechos relevantes e reutilize análises ainda válidas. Exclua builds, backups e dependências de leituras rotineiras, salvo necessidade.
- Atualize [ESTADO_ATUAL.md](./ESTADO_ATUAL.md) somente em marcos relevantes ou quando mudar a próxima ação. Em caso de divergência, prevalece o [planejamento mestre](./PLANEJAMENTO_MESTRE.md).

## Escolha econômica

Para perguntas e tarefas pequenas, execute diretamente com esforço baixo quando disponível. Delegue apenas quando reduzir custo ou tempo sem prejudicar a qualidade.

- GPT-6 Luna com esforço baixo para leitura extensa e documentação.
- GPT-6.2 Sol com esforço baixo para implementação rotineira.
- GPT-6.1 Sol com esforço baixo para testes e correções.
- GPT-6.1 Terra para interface e análise visual.
- GPT-6.3 Astra com esforço médio ou alto para análises complexas e alto para arquitetura crítica.

Se o perfil indicado não estiver disponível, use substituto econômico adequado ou execute diretamente. Não delegue por obrigação.
