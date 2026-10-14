# Nether Dimension Roadmap (Minenano — Beta 1.7.3)

> **Status em 2026-10-09: REDE LIGADA.** Moldura 4x5 + pederneira
> (2x3), travessia de 4 s a 8:1 com plataforma de chegada, geração
> própria v110 (com ruínas de fortaleza em 1/8 dos chunks), Ghast voador
> com fireball (0-2 sulphur + 0-1 lágrima), Pigman neutro com alerta
> e barganha (1 ouro → 6 pagamentos, irado não troca), céu/nevoeiro
> vermelhos, save com dimensão + retorno + 16 links de portal (adoção
> num raio de 16, pouso em portal). Prova: `tests/test_nether.c`.
> Restam: rede além de 16 links, usos da lágrima além de comer,
> fortalezas maiores que ponte+pátio. Aparelho: NOT VERIFIED.

Este documento registra o planejamento e a arquitetura prevista para a implementação futura da dimensão do Nether no Minenano, mantendo as restrições estritas de hardware do Anbernic RG Nano (Cortex-A7 ARMv7, 64 MB RAM, framebuffer direto `/dev/fb0`, sem GPU).

---

## 0. Estado em 2026-10-08 — o que já existe como pré-requisito

O lote de sobrevivência fechou parte do caminho sem tocar na dimensão:

- **Obsidiana é produzida pelo jogo.** Água encontrando lava nascente gera
  `BLOCK_OBSIDIAN` (e fluxo de lava vira cobblestone) em `src/game/world_sim.c`,
  então a moldura do portal já pode ser obtida sem comando nem mapa editado.
- **Obsidiana já tem as regras de bloco:** dureza 10.0 s e drop gated em picareta
  de diamante (`PICKAXE_DIAMOND`), como na era.
- **Catálogo nominal completo:** `BLOCK_NETHERRACK` (87), `BLOCK_SOUL_SAND` (88),
  `BLOCK_GLOWSTONE` (89) e `BLOCK_NETHER_PORTAL` (90) existem na lista de ids.
- **Pederneira existe como item desde 2026-10-08:** `ITEM_FLINT_AND_STEEL`
  (1 silex + 1 ferro) acende fogo na mira e o portal (`try_portal_ignite`);
  a etapa do Nether a reutiliza sem criar item novo.

O que continua ausente é exatamente o que esta etapa exige: dimensão secundária,
coordenação 8:1, geração contínua com teto/chão de bedrock, transição e
entidades próprias.

---

## 1. Motivação da Postergação
A dimensão do Nether requer um sistema secundário de coordenadas de mundo ($8:1$ em relação ao Overworld), geração procedural subterrânea contínua com teto e chão de Bedrock, suporte a portais de Obsidian com checagem de moldura e renderização de vórtice, além de entidades específicas (Ghasts voadores com projéteis explosivos e Zombie Pigmen neutros). 
Para preservar a estabilidade da memória (64 MB compartilhados com o sistema operacional) e garantir zero alocações dinâmicas no loop principal, o Nether permanece documentado como pendência estrutural para uma etapa dedicada.

---

## 2. Componentes Necessários

### A. Moldura e Ativação do Portal (`BLOCK_NETHER_PORTAL`)
- **Moldura:** Estrutura vertical de $4 \times 5$ blocos de Obsidiana (`BLOCK_OBSIDIAN`).
- **Ignição:** Uso de pederneira (`ITEM_FLINT_AND_STEEL`) no espaço interno preenche os $2 \times 3$ blocos centrais com `BLOCK_NETHER_PORTAL`.
- **Transição de Dimensão:** Temporizador de teleporte (4.0s de permanência na área de portal) que salva os dados do Overworld e carrega o arquivo de região do Nether.

### B. Geração do Nether (`worldgen_nether.c`)
- **Limites Verticais:** Altura fixa de 128 blocos.
  - $Y=0$: Teto de Bedrock.
  - $Y=127$: Piso de Bedrock.
- **Bioma Único do Nether:**
  - `BLOCK_NETHERRACK` como bloco predominante de rocha vermelha.
  - Bolsões de `BLOCK_SOUL_SAND` próximos aos lagos de lava.
  - Aglomerados pendentes de `BLOCK_GLOWSTONE` no teto.
  - Grandes oceanos de `BLOCK_STATIONARY_LAVA` na camada $Y \le 32$.

### C. Mobs Específicos do Nether
- **Ghast (`MOB_KIND_GHAST`):**
  - Caixa de colisão $4 \times 4 \times 4$ blocos.
  - Movimentação aérea (voo autônomo sem gravidade).
  - Projétil de bola de fogo com trajetória linear e raio de explosão ao colidir.
- **Zombie Pigman (`MOB_KIND_ZOMBIE_PIGMAN`):**
  - IA neutra (não hostil até sofrer dano do jogador).
  - Alerta em bando: atacar um Zombie Pigman faz todos os membros num raio de 16 blocos perseguirem o jogador simultaneamente.
  - Segura espada de ouro (`TOOL_SWORD`, `PICKAXE_GOLD`).

### D. Persistência e Formato de Arquivos
- **Armazenamento:** Pastas separadas ou prefixos de região `nether/r.<x>.<z>.mnr`.
- **Manifest:** Registro de dimensão ativa (`dimension = 0` para Overworld, `dimension = -1` para Nether) e coordenadas salvas de saída de portal.
- **Proporção Espacial:** $1$ bloco percorrido no Nether equivale a $8$ blocos no Overworld.

---

## 3. Critérios de Desempenho e Aceitação
1. **Consumo de Memória:** O cache do Nether deve compartilhar exatamente o mesmo pool de 25 colunas residentes em RAM já alocado pelo Overworld, liberando as colunas do Overworld para disco antes de instanciar as do Nether.
2. **Taxa de Quadros:** O nevoeiro vermelho espesso característico do Nether deve ser renderizado utilizando a curva de atenuação já otimizada do motor voxel, sem penalidade de FPS.
