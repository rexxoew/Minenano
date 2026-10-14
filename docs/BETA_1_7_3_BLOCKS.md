# Catálogo de blocos — Minecraft Java Beta 1.7.3

Este documento registra o catálogo histórico de blocos da Java Edition Beta 1.7.3 e propõe uma ordem de implementação para o Minenano. O registro usa IDs numéricos de bloco de 0 a 96; vários IDs representam estados de um mesmo bloco jogável, e alguns são estruturas internas, fluidos ou conteúdo legado. Portanto, **97 IDs registrados não equivalem a 97 escolhas independentes de inventário**.

## Auditoria do catálogo no Minenano

O código atual já associa seus 97 IDs internos ao registro Beta 0–96. Isso é
somente cobertura nominal do registro: atlas/texturas, metadata e estados,
geometria, colisão, orientação, drops e comportamento ainda não reproduzem com
fidelidade muitos dos blocos listados. A maioria continua como cubo genérico ou
estado sem mecânica. Use as prioridades abaixo como plano, não como indicação de
que o item está completo no jogo.

## Como ler a classificação

- **Normal**: bloco com representação jogável e item selecionável/colocável normal, embora alguns sejam obtidos apenas por receitas, drops ou exploração.
- **Estado/metadata**: variante de estado, orientação, cor, crescimento, energia ou estágio; em geral é produzida por interação, colocação ou atualização do mundo, não deve ocupar um slot de inventário por variante.
- **Fluido**: água ou lava; corrente e parada são estados/IDs distintos no registro Beta.
- **Técnico**: bloco interno ou estado de bloco criado pelo jogo; não é uma escolha normal de hotbar.
- **Deprecated**: conteúdo legado ainda representado na tabela histórica de Beta 1.7.3, mas removido/desativado como recurso normal antes dessa versão.

### Prioridade Minenano

- **P0 — base**: necessário para terreno, leitura do mundo e ciclo principal.
- **P1 — alto**: grande ganho de variedade ou identidade visual com geometria/custo simples.
- **P2 — médio**: decoração ou mecânica útil, exige regra ou geometria especial moderada.
- **P3 — baixo**: conteúdo de nicho, estados adicionais ou custo desproporcional à contribuição inicial.
- **Fora do escopo jogável**: preservar somente para compatibilidade/importação ou depuração.

“Selecionável” abaixo descreve o papel histórico do bloco como item/entrada de inventário na Beta, não garante que fosse obtenível legitimamente em Survival sem comandos, estruturas, drops ou condições específicas. Beta 1.7.3 não tinha o modo Creative padrão que chegou na Beta 1.8; não confundir bloco selecionável em editores/comandos com disponibilidade normal no Survival.

## Registro completo (IDs 0–96)

| ID | Nome em português (PT-BR) | Nome em inglês | Classificação e seleção histórica | Prioridade Minenano / nota |
|---:|---|---|---|---|
| 0 | Ar | Air | Normal; não selecionável, representa célula vazia | **P0** — já existe; manter ID interno separado do ID Beta. |
| 1 | Pedra | Stone | Normal; selecionável por item | **P0** — já existe; base do terreno. |
| 2 | Bloco de grama | Grass | Normal; selecionável por item | **P0** — já existe; já usa faces superior/lateral distintas. |
| 3 | Terra | Dirt | Normal; selecionável por item | **P0** — já existe. |
| 4 | Pedregulho | Cobblestone | Normal; selecionável por item | **P0** — já existe. |
| 5 | Tábuas de madeira | Wooden Planks | Normal; selecionável por item | **P0** — já existe. |
| 6 | Muda | Sapling | Estado/metadata (carvalho, pinheiro, bétula); item selecionável | **P2** — sprite recortado; variantes usam metadata, sem novos IDs internos por árvore. |
| 7 | Bedrock (rocha matriz) | Bedrock | Normal; bloco do mundo, normalmente não selecionável em Survival | **P1** — já existe; textura própria recomendada. |
| 8 | Água corrente | Flowing Water | Fluido; não selecionável como bloco independente | **P2** — renderizar como água com estado de nível/fluxo simples. |
| 9 | Água parada (fonte) | Stationary Water | Fluido; fonte criada por balde/geração | **P2** — compartilhar textura e lógica simplificada com ID 8. |
| 10 | Lava corrente | Flowing Lava | Fluido; não selecionável como bloco independente | **P3** — exige dano/calor e custo visual; adiar. |
| 11 | Lava parada (fonte) | Stationary Lava | Fluido; fonte criada por balde/geração | **P3** — compartilhar sistema com ID 10. |
| 12 | Areia | Sand | Normal; selecionável por item | **P0** — já existe; gravidade pode vir depois. |
| 13 | Cascalho | Gravel | Normal; selecionável por item | **P1** — textura cúbica; física pode ser simplificada. |
| 14 | Minério de ouro | Gold Ore | Normal; selecionável/drop de mineração | **P1** — nova textura de minério. |
| 15 | Minério de ferro | Iron Ore | Normal; selecionável/drop de mineração | **P1** — nova textura de minério. |
| 16 | Minério de carvão | Coal Ore | Normal; selecionável/drop de mineração | **P0** — já existe. |
| 17 | Tronco | Log | Estado/metadata (carvalho, pinheiro, bétula); item selecionável | **P0** — já existe; acrescentar tipos e orientar topo/laterais. |
| 18 | Folhas | Leaves | Estado/metadata (carvalho, pinheiro, bétula; colocação/decadência); item selecionável | **P1** — textura recortada/dithered barata; sem transparência alfa geral. |
| 19 | Esponja | Sponge | Normal; selecionável por item | **P2** — textura cúbica; efeito de absorção pode ser limitado. |
| 20 | Vidro | Glass | Normal; selecionável por item; bloco transparente | **P2** — priorizar versão opaca ou dithered para evitar ordenação de transparência. |
| 21 | Minério de lápis-lazúli | Lapis Lazuli Ore | Normal; selecionável/drop de mineração | **P1** — nova textura de minério. |
| 22 | Bloco de lápis-lazúli | Lapis Lazuli Block | Normal; selecionável por item | **P2** — textura cúbica azul. |
| 23 | Ejetor (dispenser) | Dispenser | Estado/metadata (orientação); item selecionável | **P3** — seis faces distintas e comportamento próprio; início pode ser decorativo. |
| 24 | Arenito | Sandstone | Estado/metadata visual de faces (topo/lateral); item selecionável | **P1** — bom custo/benefício; adicionar textura para laterais e topo. |
| 25 | Bloco musical | Note Block | Normal; selecionável por item | **P2** — bloco simples; áudio pode ser fase posterior. |
| 26 | Cama | Bed | Estado/metadata (orientação, cabeceira/pés); item selecionável que ocupa duas células | **P3** — geometria multibloco e regra de dormir; pode começar como decoração. |
| 27 | Trilho energizado | Powered Rail | Estado/metadata (orientação, inclinação, ligado); item selecionável | **P3** — forma fina e sistema de carrinhos/redstone; adiar. |
| 28 | Trilho detector | Detector Rail | Estado/metadata (orientação, inclinação, ativação); item selecionável | **P3** — depende de carrinhos/redstone. |
| 29 | Pistão grudento | Sticky Piston | Estado/metadata (orientação, extensão); item selecionável | **P3** — mecânica de movimentação de blocos complexa; deixar para depois. |
| 30 | Teia | Cobweb | Normal; item selecionável em contexto especial | **P2** — sprite/planos cruzados ou textura recortada; baixa colisão/velocidade é opcional. |
| 31 | Vegetação alta (arbusto, grama ou samambaia) | Tall Grass | Estado/metadata (3 formas); item selecionável por drop/contexto | **P1** — sprite recortado; três variantes usam metadata. |
| 32 | Arbusto seco | Dead Bush | Normal; item selecionável por drop/contexto | **P2** — sprite recortado e sem colisão. |
| 33 | Pistão | Piston | Estado/metadata (orientação, extensão); item selecionável | **P3** — mecânica avançada; estados internos não devem virar itens distintos. |
| 34 | Cabeça de pistão | Piston Head | Técnico; gerado pelo pistão, não selecionável normalmente | **Fora do escopo jogável** — representar como geometria/estado do pistão se a mecânica for feita. |
| 35 | Lã | Wool | Estado/metadata (16 cores); selecionável por cor/metadata | **P1** — bom ganho visual; colorir por metadata para compartilhar geometria/material. |
| 36 | Bloco em movimento | Moving Block / Moving Piston | Técnico; estado transitório gerado pelo pistão | **Fora do escopo jogável** — não expor em hotbar; só necessário com pistões. |
| 37 | Dente-de-leão (flor amarela) | Dandelion / Yellow Flower | Normal; item selecionável por drop/contexto | **P1** — sprite recortado, sem colisão. |
| 38 | Rosa (flor vermelha) | Rose / Red Flower | Normal; item selecionável por drop/contexto | **P1** — sprite recortado, sem colisão. |
| 39 | Cogumelo marrom | Brown Mushroom | Normal; item selecionável por drop/contexto | **P2** — sprite recortado; pode ser plantado. |
| 40 | Cogumelo vermelho | Red Mushroom | Normal; item selecionável por drop/contexto | **P2** — sprite recortado; pode ser plantado. |
| 41 | Bloco de ouro | Gold Block | Normal; selecionável por item | **P2** — textura cúbica; entra com minérios/receitas. |
| 42 | Bloco de ferro | Iron Block | Normal; selecionável por item | **P2** — textura cúbica; entra com minérios/receitas. |
| 43 | Laje dupla | Double Slab | Estado/metadata (pedra, arenito, tábuas ou pedregulho); item de laje dupla não é escolha normal | **P2** — bloco cheio derivado da combinação de duas lajes; metadata define material. |
| 44 | Laje | Slab | Estado/metadata (pedra, arenito, madeira ou pedregulho); item selecionável | **P2** — meia altura; exige colisão/raycast/render de forma parcial. |
| 45 | Tijolos | Bricks | Normal; selecionável por item | **P1** — textura cúbica de grande identidade visual. |
| 46 | TNT | TNT | Normal; selecionável por item | **Feito em 2026-10-09**: receita da era (5 sulphur + 4 areia), pederneira acende pavio de 4 s, explosão esburaca como a do creeper e encadeia TNT vizinho; prova em `tests/test_tnt.c`. |
| 47 | Estante de livros | Bookshelf | Normal; selecionável por item | **P1** — textura por face: lombadas nas laterais, madeira em cima/baixo. |
| 48 | Pedregulho musgoso | Mossy Cobblestone / Moss Stone | Normal; selecionável por item/contexto | **P1** — variação cúbica barata. |
| 49 | Obsidiana | Obsidian | Normal; selecionável por mineração | **P1** — textura cúbica escura e distinta. |
| 50 | Tocha | Torch | Estado/metadata (parede/chão, orientação); item selecionável | **P1** — sprite/haste simples; luz dinâmica pode ser omitida inicialmente. |
| 51 | Fogo | Fire | Estado/metadata animado; bloco criado pelo mundo, não item normal | **P3** — efeito visual e dano/incêndio são sistemas caros; adiar. |
| 52 | Gerador de monstros | Monster Spawner | Normal no registro, mas não selecionável/obtível normalmente no Survival Beta | **P3** — decorativo primeiro; geração de entidades não faz parte do catálogo visual básico. |
| 53 | Escadas de madeira | Wooden Stairs | Estado/metadata (orientação); item selecionável | **P2** — forma parcial; precisa de geometria e colisão específicas. |
| 54 | Baú | Chest | Normal; item selecionável; possui orientação/estado visual | **P1** — interação requer inventário e entidade/armazenamento por bloco. |
| 55 | Redstone (fio/pó) | Redstone Wire | Estado/metadata (nível de energia); item selecionável | **P3** — geometria plana e circuito; pode ser posterior ao inventário/crafting. |
| 56 | Minério de diamante | Diamond Ore | Normal; selecionável/drop de mineração | **P1** — nova textura de minério. |
| 57 | Bloco de diamante | Diamond Block | Normal; selecionável por item | **P2** — textura cúbica; consequência de crafting/mineração. |
| 58 | Bancada de trabalho | Crafting Table / Workbench | Normal; selecionável por item; faces distintas | **P1** — essencial para crafting; textura de topo e laterais próprias. |
| 59 | Trigo (cultivo) | Wheat / Crops | Estado/metadata (crescimento 0–7); sementes plantam o bloco, estágio não é selecionável | **P2** — sprite por estágio, crescimento pode ser simplificado. |
| 60 | Terra arada | Farmland | Estado/metadata (umidade 0–7); criada por enxada, não item normal | **P2** — superfície rebaixada/escurecida; depende de agricultura. |
| 61 | Fornalha apagada | Furnace | Estado/metadata (orientação); item selecionável | **P1** — faces frontal/lateral/superior; fundição é mecânica valiosa. |
| 62 | Fornalha acesa | Lit Furnace / Burning Furnace | Estado/metadata (acesa/orientação); estado automático da fornalha | **P1** — variante de render/estado, não novo item de inventário. |
| 63 | Placa em pé | Standing Sign | Estado/metadata (rotação); item de placa selecionável | **P2** — modelo plano e texto; pode começar como placa sem texto. |
| 64 | Porta de madeira | Wooden Door | Estado/metadata (orientação, aberta/fechada, metade superior/inferior); item selecionável | **P2** — modelo em duas células e colisão especial. |
| 65 | Escada de mão | Ladder | Estado/metadata (orientação); item selecionável | **P2** — plano vertical; regra de escalada pode ser posterior. |
| 66 | Trilho | Rail | Estado/metadata (direção, curva, inclinação); item selecionável | **P3** — geometria plana; requer carrinho para gameplay completo. |
| 67 | Escadas de pedregulho | Cobblestone Stairs / Stone Stairs | Estado/metadata (orientação); item selecionável | **P2** — forma parcial; reutilizar sistema de escadas de madeira. |
| 68 | Placa de parede | Wall Sign | Estado/metadata (orientação); variante de colocação do item placa | **P2** — compartilhar texto/modelo com placa em pé. |
| 69 | Alavanca | Lever | Estado/metadata (orientação, ligada/desligada); item selecionável | **P2** — modelo pequeno; sinal de redstone pode vir depois. |
| 70 | Placa de pressão de pedra | Stone Pressure Plate | Estado/metadata (pressionada); item selecionável | **P2** — geometria fina e ativação simples. |
| 71 | Porta de ferro | Iron Door | Estado/metadata (orientação, aberta/fechada, metade superior/inferior); item selecionável | **P2** — compartilhar modelo da porta de madeira; exige mecanismo para abrir. |
| 72 | Placa de pressão de madeira | Wooden Pressure Plate | Estado/metadata (pressionada); item selecionável | **P2** — geometria fina e ativação simples. |
| 73 | Minério de redstone | Redstone Ore | Normal; selecionável/drop de mineração | **P1** — textura de minério; sinalização visual diferente do estado aceso. |
| 74 | Minério de redstone aceso | Lit Redstone Ore | Estado/metadata; acende temporariamente ao interagir, não é item normal independente | **P2** — variante de brilho pode ser aproximada com cor mais clara. |
| 75 | Tocha de redstone apagada | Redstone Torch (Off) | Estado/metadata; variante interna, sem item selecionável independente | **P2** — estado apagado do sistema de redstone. |
| 76 | Tocha de redstone acesa | Lit Redstone Torch | Estado/metadata; item de tocha de redstone normalmente coloca este estado | **P2** — compartilhar modelo da tocha; emissivo pode ser cor fixa. |
| 77 | Botão de pedra | Stone Button | Estado/metadata (orientação, pressionado); item selecionável | **P2** — modelo pequeno e interação curta. |
| 78 | Camada de neve | Snow Layer | Estado/metadata (altura da camada); camada pode ser coletada/colocada | **P2** — plano/cubo parcial e espessura por estágio. |
| 79 | Gelo | Ice | Normal; selecionável por mineração com ferramenta apropriada; translúcido | **P2** — aproximar opaco/dithered inicialmente. |
| 80 | Bloco de neve | Snow Block | Normal; selecionável por item | **P1** — textura cúbica simples. |
| 81 | Cacto | Cactus | Estado/metadata (crescimento); item selecionável | **P2** — faces superior/laterais e colisão; crescimento opcional. |
| 82 | Argila (bloco) | Clay Block | Normal; selecionável/drop de mineração | **P1** — textura cúbica; material necessário para tijolo. |
| 83 | Cana-de-açúcar | Sugar Cane | Estado/metadata (crescimento); item selecionável | **P2** — sprite recortado e crescimento simples. |
| 84 | Jukebox | Jukebox | Normal; selecionável por item; faces distintas | **P2** — bloco cúbico; discos/áudio podem ser fase posterior. |
| 85 | Cerca de madeira | Fence | Normal; item selecionável; geometria conecta a blocos vizinhos | **P2** — forma parcial/colisão; renderizar hastes simplificadas. |
| 86 | Abóbora | Pumpkin | Estado/metadata (orientação da face); item selecionável | **P1** — face frontal orientada, textura diferente por face. |
| 87 | Netherrack (rocha do Nether) | Netherrack | Normal; selecionável por mineração no Nether | **P1** — textura cúbica barata; bioma/Nether pode vir depois. |
| 88 | Areia das almas | Soul Sand | Normal; selecionável por item; topo deprimido | **P2** — textura distinta e superfície/velocidade podem ser simplificadas. |
| 89 | Glowstone (pedra luminosa) | Glowstone | Normal; selecionável por mineração | **P1** — textura luminosa; cor emissiva fixa, sem luz dinâmica. |
| 90 | Portal do Nether | Nether Portal | Estado/metadata visual; criado por estrutura/interação, não item normal | **P3** — plano animado; viagem entre dimensões posterior. |
| 91 | Abóbora-lanterna | Jack o'Lantern | Estado/metadata (orientação); selecionável por item | **P1** — como abóbora, com face iluminada; emissão fixa barata. |
| 92 | Bolo | Cake | Estado/metadata (porções comidas); item selecionável que vira bloco ao colocar | **P2** — modelo parcial e interação de consumo. |
| 93 | Repetidor de redstone apagado | Redstone Repeater (Off) | Estado/metadata (orientação, atraso); item selecionável coloca o estado desligado | **P3** — pequena geometria; lógica de redstone/ticks é posterior. |
| 94 | Repetidor de redstone aceso | Lit Redstone Repeater (On) | Estado/metadata (orientação, atraso, ligado); estado automático | **P3** — compartilhar modelo/metadata do ID 93. |
| 95 | Baú trancado (April Fools) | Locked Chest | **Deprecated**; sobrevive no registro histórico, sem disponibilidade normal na Beta 1.7.3 | **Fora do escopo jogável** — não adicionar ao inventário normal; só compatibilidade/importação. |
| 96 | Alçapão | Trapdoor | Estado/metadata (orientação, aberto/fechado); item selecionável | **P2** — forma parcial com estado simples. |

## Variantes de metadata que não devem virar novos IDs de bloco

O registro Beta reutiliza o ID e armazena variantes em metadata (4 bits). Para o Minenano, é preferível modelar isso como `tipo + estado/variante`, mantendo nomes estáveis e uma conversão explícita quando salvar/importar mundos Beta.

- **6 muda**: carvalho, pinheiro e bétula.
- **17 tronco** e **18 folhas**: carvalho, pinheiro e bétula (folhas também têm informação de colocação/decadência).
- **31 vegetação alta**: arbusto, grama alta e samambaia.
- **35 lã**: 16 cores.
- **43/44 lajes**: pedra, arenito, madeira e pedregulho; ID 43 é laje dupla.
- **8–11 fluidos**: níveis/queda/fluxo usam metadata além da distinção corrente/parada.
- **23, 26–29, 33–34, 50, 53, 54, 61–71, 75–77, 81, 86, 91, 93–94 e 96**: direção, orientação, abertura, energia, idade/crescimento ou estado, conforme o bloco.
- **59 cultivo**: estágio de crescimento 0–7; **60 terra arada**: umidade 0–7; **78 neve**: altura; **83 cana** e **81 cacto**: progresso de crescimento.
- **43/44 e 35** são um mesmo ID por família: não reservar 16 IDs internos para lã nem um ID por material de laje.

### Auditoria de implementação e estados ainda ausentes

Uma revisão do código em 2026-09-23 confirmou que **nenhum ID Beta 0–96 está
faltando no mapa nominal**: `block_info[]` já associa 97 IDs internos a esses
valores. Preserve a enumeração interna atual e a coluna `beta_id`; não reordene
IDs internos, pois saves existentes gravam esses valores. Isso não significa
que os estados Beta estejam representados: cada célula de `Game.blocks` ainda
guarda apenas um byte de tipo, e o save RLE serializa apenas esse byte.

Antes de ampliar o catálogo, detalhar e verificar a tabela de estados abaixo
contra o jar Beta 1.7.3 exato; os nomes são campos necessários à implementação,
não uma afirmação de que o Minenano já usa a codificação histórica de metadata:

| ID(s) Beta | Estado que o Minenano precisa representar | Situação atual |
|---|---|---|
| 6, 17, 18 | espécie de muda/tronco/folha; persistência e decadência de folhas | Sem variantes gerais |
| 23, 29, 33 | face/orientação do dispenser e pistões; extensão do pistão | Sem orientação ou extensão |
| 27, 28, 66 | forma/inclinação de trilhos; energia/ativação nos tipos especiais | Sem shape/estado de trilho |
| 31, 37–40 | forma de vegetação e variante de planta | Tipos reduzidos a IDs/tile |
| 35, 43, 44 | cor da lã; material e metade de laje | Sem cor/material por metadata; laje ainda é cubo |
| 50, 53, 67 | direção de tocha e orientação de escadas | Sem orientação; escadas são cubos |
| 55, 69, 70, 72, 75–77, 93–94 | conexões/força, direção e estado dos componentes de redstone | Sem circuito/estado geral |
| 63–64, 68, 71 | rotação de placa; metade/abertura/direção de portas | Sem estrutura multi-célula ou texto |
| 78, 81, 83, 92 | altura de neve, crescimento de cacto/cana e porções do bolo | Sem estágios; neve é marcada sólida como cubo |
| 84–85 | disco inserido no jukebox; conexões da cerca com vizinhos | Sem estado de disco ou conexões |
| 90, 96 | eixo do portal; orientação/abertura do alçapão | Sem estado espacial |

Codificações de bits e regras de atualização ainda exigem verificação direta na
Beta 1.7.3. Para blocos ausentes da tabela, a lista geral acima é um escopo,
não uma especificação bit a bit.

O modelo atual também usa uma flag binária de sólido/placeable e trata blocos
parciais como cubos: neve em camada, lajes, escadas, portas, bolo, cama e cerca
precisam de formas e colisões próprias. O caminho do raycaster também precisa
usar essas formas para seleção/mineração. A ordem de trabalho recomendada é:
inventário de estados e itens colocáveis; armazenamento de metadata que preserve
o save antigo; geometria/colisão/raycast por forma; depois texturas por face e
sprites recortados. Evite expandir o mundo denso para 16 bits por voxel sem uma
medição de RAM; compare metadata compacta por chunk ou representação híbrida.

Por fim, separar a lista de blocos de depuração/editor do inventário Survival.
Entradas como gerador de monstros, estados automáticos e estados técnicos não
devem aparecer como itens comuns só porque há um ID interno ou um tile.

## Consequências para o catálogo e renderizador Minenano

1. **Não reutilizar literalmente os IDs Beta como IDs internos.** O Minenano já possui enum compacto próprio em `src/game/game.h`, com IDs internos sequenciais. Acrescentar conteúdo ao fim da enumeração ou criar uma tabela de mapeamento explícita evita reinterpretar saves existentes. Uma mudança no conjunto de blocos também exige rever versão e serialização do save/inventário.
2. **Adicionar conteúdo em etapas.** Primeiro os blocos cúbicos e comuns de P1 (cascalho, minérios, arenito, vidro aproximado, tijolos, musgoso, obsidiana, neve/gelo aproximados, Nether, soul sand e glowstone). Depois variantes de metadata e blocos de P2; deixar redstone, pistões, trilhos/carrinhos e portal para quando as mecânicas correspondentes existirem.
3. **Separar geometria/material de comportamento.** Um ID de bloco pode mapear a um modelo cúbico, sprite recortado, forma parcial ou plano; metadata define estado sem duplicar a enumeração. Ar, fluidos e blocos técnicos precisam de regras próprias de colisão e interação.
4. **Atlas atual.** O atlas procedural é PAM P7 RGBA 128×256 (16 linhas de tiles). IDs base ficam nos slots 0–96, faces de detalhe em 97–109 e rachaduras de mineração em 112–121. Folhas, vidro, plantas, tocha, trilhos e afins usam cutout binário (alpha < 128 continua o raio). O framebuffer do atlas ocupa 131.072 bytes. Transparência com ordenação global (água/gelo) ainda não foi adicionada.
5. **Manter o caminho de renderização barato.** Compartilhar texturas por família/metadata, usar atlas RGB565 ou paleta quando conveniente, e evitar transparência alfa com ordenação global. Água, vidro, gelo e folhas podem começar com cor sólida ou dithering/cutout binário. Glowstone/lanternas podem usar cor emissiva fixa em vez de iluminação dinâmica.
6. **Itens não são blocos.** Ferramentas e armas (picaretas, machados, pás, enxadas, espadas, arco/vara), armaduras, comida, materiais (lingotes, diamante, carvão, pó de redstone, lápis-lazúli, tijolo, papel/livro), sementes, tintas, baldes, carrinho/barco, sela, discos, ovos/bolas de neve, pintura, bússola, relógio e mapa pertencem ao catálogo de itens. Alguns itens colocam blocos (placa, porta, muda, lã, laje, repetidor, trilhos etc.), mas não são IDs de bloco adicionais.

## Fontes

- [Technical Beta Wiki — Blocks](https://pixelbrush.dev/beta-wiki/general/blocks): catálogo técnico abrangente dos IDs 0–96 e tabelas de metadata/orientação; declara como escopo o comportamento da Beta 1.7.3.
- [RetroMC — b1.7.3 data values](https://wiki.retromc.org/IDs): tabela de blocos Beta 1.7.3, IDs e variantes; a legenda distingue itens legitimamente obtidos, disponíveis apenas por cheats/comandos e conteúdo removido ainda acessível por cheats/comandos.
- [Minecraft Wiki — Locked Chest](https://minecraft.wiki/w/Locked_Chest): histórico da brincadeira de April Fools e das mudanças do baú trancado. O ID 95 deve ser tratado como legado, não como conteúdo normal selecionável da Beta 1.7.3.

A disponibilidade legítima depende do modo e da mecânica de obtenção (por exemplo, mineração, receitas, drops, geração natural ou comandos). Este documento não afirma que cada bloco marcado como selecionável pudesse ser obtido normalmente em Survival sem essas condições.
