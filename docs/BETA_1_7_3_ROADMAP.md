# Roteiro do Minenano rumo à Beta 1.7.3

O objetivo é chegar à sensação de exploração, construção e sobrevivência da
Java Beta 1.7.3 sem portar código ou assets do Minecraft. O RG Nano continua
sendo a restrição de CPU, RAM, tela e controles. O projeto ainda é uma base
parcial: catálogo nominal de blocos não significa disponibilidade, geometria,
receita ou comportamento completos. A lista histórica está em
[BETA_1_7_3_BLOCKS.md](BETA_1_7_3_BLOCKS.md).

## Entregue no código e pacote

- Menu e inventário recebem eventos de navegação do D-pad; os aliases de
  teclado/evdev e hotbar foram alinhados.
- O HUD mostra dicas normais e as combinações do modificador `L`.
- R/Z não retomam a partida quando o menu está aberto; B cancela confirmações
  destrutivas sem fechar o menu, e inventário passa a focar apenas blocos com
  estoque disponível.
- `RENDER SIZE: AUTO` deriva a adaptação do limite de FPS configurado.
- Falha de alocação de terreno é propagada sem substituir o mundo anterior.
- Catálogo nominal de 97 IDs internos que mapeiam os IDs Beta 0–96, inventário
  paginado, materiais separados, quatro tiers de picareta e fornalha contextual.
  O save v11 persiste até 16 registros esparsos de fornalha, adiciona flint e migra v5–v10.
- A bancada abre um navegador de receitas contextual com preview 3×3. O D-pad
  navega, A fabrica uma vez e B fecha. Há receitas de baú, tochas, escadas,
  cerca, escada de mão, alçapão, porta e quatro picaretas. É uma interface
  recipe-first; ainda não permite mover itens manualmente numa grade 2×2/3×3.
- Select abre a fornalha ou bancada contextual. Na bancada, D-pad navega receitas
  com preview 3×3, A fabrica e B fecha; no forno, D-pad escolhe
  entrada/combustível/saída, A transfere conteúdo e B fecha. Picaretas e forno
  exigem a bancada; quick-craft fora dela limita-se a receitas 2×2.
- Ferro e ouro fundem em 200 ticks; carvão, tábuas/troncos e gravetos são
  combustíveis.
- A lista e os outputs foram comparados com um guia publicado no fórum oficial
  em 2011 para Beta 1.7.2, próximo mas não idêntico à versão alvo. A quantidade
  produzida pelo alçapão (2 no jogo) ainda precisa de confirmação direta em
  Beta 1.7.3; conferir [CRAFTING_RECIPES.md](CRAFTING_RECIPES.md) antes de
  tratar todos os detalhes históricos como fechados.
- Grass, gravel, leaves e glass já têm drops Beta básicos; flint usa o contador
  de material e está persistido em save v11. As regras e fontes estão em
  [MINING_DROPS.md](MINING_DROPS.md); mineração por tempo e ferramentas além de
  picaretas ainda faltam.
- Saves e configurações sincronizam o arquivo temporário antes da substituição;
  no POSIX, sincronizam também o diretório pai.
- O parser de eventos evdev e o mapeamento de botões agora têm testes host para
  aliases, chords, múltiplos dispositivos, repetição, desconexão e
  `SYN_DROPPED`; suíte de lógica/mundo/colisão/céu, build ARMv7 e OPK passaram.
  O framebuffer e os controles físicos ainda não foram executados no RG Nano.
- Auditoria do código: nenhum ID Beta 0–96 está faltando no mapa nominal. O
  próximo passo de catálogo é representar metadata/estados e distinguir tipos
  de item, blocos de Survival e entradas de editor; detalhes em
  [BETA_1_7_3_BLOCKS.md](BETA_1_7_3_BLOCKS.md).

## Fases de produto

### 1. Catálogo, inventário e compatibilidade

- **Concluído no código-fonte desta rodada:** catálogo interno de 97 IDs com
  correspondência Beta 0–96, materiais/gravetos, picaretas de madeira, pedra,
  ferro e diamante, e forno com interface contextual, combustível, fundição e
  saída em lingotes. Save v11 persiste até 16 entidades esparsas de fornalha,
  adiciona flint e migra versões v5–v10. Durabilidade das picaretas:
  60/132/251/1562 usos.
- **Pendente:** interação manual com a grade 2×2/3×3, catálogo completo de
  itens e pilhas, metadata e regras de drop para todos os tipos, além dos
  sistemas de sobrevivência descritos nas fases seguintes.
  ID 95 (locked chest) é somente legado, não conteúdo normal da Beta 1.7.3.
- **Fundação prioritária:** as células guardam só o ID interno de 8 bits e os
  saves não armazenam metadata. Especificar a tabela completa de estados e
  escolher uma codificação compacta, com migração compatível antes de adicionar
  variantes ou formas especiais.
- Os 97 IDs já têm mapeamento nominal para o registro Beta 0–96, mas isso não
  implica paridade: texturas, metadata/estados, geometria, colisão, drops e
  comportamento continuam genéricos ou ausentes em muitos casos. Fluidos,
  sprites, formas parciais, estados técnicos e blocos orientáveis ainda
  precisam de implementação própria.
- **Validação local:** as suítes automatizadas de lógica/mundo/colisão, céu e
  mapeamento de controles passaram após esta rodada, incluindo forno, save
  v11, drops e aliases físicos. A compilação ARM/OPK v11 foi verificada. O jogo
  não foi executado no RG Nano físico.

### 2. Loop clássico de construção e mineração — parcial

- **Feito (2026-10-09):** navegador contextual com preview 3×3 e 105 receitas —
  conjunto básico, ferramentas nos cinco tiers (ouro: 12x, 33 usos),
  armaduras de couro/ferro/ouro/diamante, escadas/lajes, dispositivos de
  redstone (alavanca, botões, placas que sentem, tocha inversora, trilhos,
  repetidor clicável 1-4, dispensador, trilho detector, bloco musical,
  pistões obteníveis), agricultura com luz/hidratação, abóbora-lanterna, TNT
  e a cadeia de comida/materiais (porco cozido, tijolos, neve, papel/açúcar/
  livro/tigela/ensopado/bolo/maçã dourada, tintas, lã, estante, tábuas por
  espécie). Toda a cadeia de ingredientes é obtível no jogo: nada no
  catálogo é beco sem saída. O fluxo continua recipe-first por decisão de
  controles (navegação pelo D-pad, fabricação por A e saída por B); a grade
  manual e o 2×2 da tela de inventário não voltam. A pederneira acende fogo,
  portais e TNT (pavio de 4 s com encadeamento; prova em `tests/test_tnt.c`).
  Carrinhos e barcos são dirigíveis (prova em `tests/test_vehicles.c`); o
  bolo come por fatia e a lã tinge no bloco. As receitas que ainda não
  existem dependem de sistemas inexistentes: pesca (peixe/biscoito) e
  moedas de masmorra (discos/jukebox funcional).
- Separar blocos colocáveis de itens: madeira, carvão, minério, lingotes,
  sementes, alimentos, ferramentas e materiais.
- **Parcial:** ferramentas nos cinco tiers, forno com porco/argila/tora/cacto
  e carvão vegetal. Durabilidades são 60, 132, 251, 1562 e 33 usos para
  madeira, pedra, ferro, diamante e ouro. Dano corpo a corpo da era (2/5/7/9/11).
- Separar blocos colocáveis de itens: madeira, carvão, minério, lingotes,
  sementes, alimentos, ferramentas e materiais.
- **Parcial:** picaretas de quatro tiers, forno e fundição de minério de ferro e
  ouro estão implementados. Durabilidades são 60, 132, 251 e 1562 usos para
  madeira, pedra, ferro e diamante. Faltam as outras ferramentas e regras
  específicas de drop para o catálogo completo.
- O forno suporta até 16 registros esparsos por save; Select abre sua interface
  contextual, D-pad seleciona um dos três slots, A transfere e B fecha. Cada
  item funde em 200 ticks. Carvão fornece 1600 ticks, madeira/tábuas 300 e
  gravetos 100. Falta ampliar as receitas de fundição e crafting.
- Introduzir armazenamento em pilhas, coleta e drops com limite de entidades.

### 3. Sobrevivência e combate Beta 1.7.3

- Vida, dano, respawn, armadura e comida com cura direta da era Beta 1.7.3;
  não adicionar a barra de fome da Beta 1.8.
- Ferramentas/armas, combate corpo a corpo e arcos com controles viáveis no
  RG Nano.
- Entidades hostis e passivas com orçamento estrito de quantidade, atualização
  e alcance. Começar por comportamento simples e drops.
- Agricultura básica e ciclo de crescimento apenas após itens e fornalha.

### 4. Mundo, exploração e conteúdo

- Biomas antigos com transições coerentes, árvores e paletas próprias.
- Expandir o mundo por chunks sob orçamento fixo de RAM; gerar/carregar/salvar
  chunks conforme a posição do jogador.
- Acrescentar variações de madeira, folhas, lã e blocos decorativos por
  metadados, sem duplicar IDs para cada cor/estado.
- Incluir estruturas e blocos técnicos em lotes. Redstone e pistões vêm depois
  de ticks determinísticos e perfil de CPU; conteúdo de Nether é uma fase
  separada.
- Fazer água/lava, vidro, gelo, folhas e plantas com aproximações de baixo custo
  (dithering/cutout antes de transparência geral).

### 5. Estabilidade e acabamento

- Medir frame completo, tempo de geração, save/load e RSS/PSS no Nano real.
- Corrigir `AUTO` com base nas medições e manter opções fixas para nitidez,
  economia de bateria e legibilidade.
- Melhorar contorno de alvo, indicação da face de colocação, efeitos de mineração,
  sons curtos, fonte maior e remapeamento/modificador alternável.
- Validar mapeamento físico, framebuffer, diretório gravável e suspensão/retorno
  em cada firmware suportado.
- Atualizar o relatório de performance com números de hardware e marcar qualquer
  estimativa de desktop como estimativa.

## Critério de avanço

Cada lote precisa compilar, preservar/migrar saves, ter conteúdo selecionável e
comportamento definido para colisão, mineração e renderização. O perfil do Nano
decide se efeitos e entidades entram no lote; metas de FPS sem medição no aparelho
continuam estimativas.

O catálogo e a interface ampliada são uma base de conteúdo, não uma declaração
de que os 97 tipos já têm disponibilidade, geometria e mecânica fiéis à Beta.
