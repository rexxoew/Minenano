# Passada de UI e visual (2026-10-16)

Interface no estilo dos menus do Minecraft do Xbox 360, texturas de bloco,
ícones de item e mobs mais próximos do visual clássico. Toda a arte continua
**original e procedural**: nada foi copiado nem amostrado dos arquivos da
Mojang. Os painters seguem as *regras de estilo* da era: paleta curta por
material, ruído agrupado, contorno escuro onde um objeto encontra outro e
borda iluminada no canto superior esquerdo.

## O que mudou

### Interface (`src/renderer/voxel_renderer.c`)

* **Dicas de botão como botões.** Toda dica (`"A SELECT   B BACK"`) é
  desenhada por `draw_prompts_centered`: A verde, B vermelho, X azul,
  Y amarelo, L/R/SEL cinza e o D-pad com os braços que agem destacados
  (`LR`, `UD`, `DPAD`). As strings continuam as mesmas, e um item que não
  começa com tecla é desenhado como texto. Isso vale para o craft, o
  inventário, o catálogo, a fornalha, o baú, o dispensador, a pausa, o menu
  principal e as telas de mundo.
* **Craft refeito.** O craft agora tem abas de categoria com ícone, uma lista
  rolável de itens com ícone e um ✓ desenhado quando o item já pode ser feito,
  além de um cartão de detalhe com nome grande, variante `< FERRO >  2/5`,
  grade 3x3 com ícones de 16 px, seta e slot de resultado de 28 px. Cada
  ingrediente aparece em uma linha (ícone, nome, `tem/precisa`, ✓ ou ✕), e o
  botão `A CRAFT` só acende quando dá para fazer. O mapa de entrada **não
  mudou**: esquerda/direita troca a categoria, cima/baixo o item e
  L+esquerda/direita a variante.
* **Ícones grandes em todos os slots.** Ícones de 16 px no inventário, no
  catálogo, na hotbar (HUD e painel), no baú e no dispensador. Blocos inteiros
  são **cubos isométricos** (topo claro, laterais a 80% e 60%), e plantas,
  tochas e formas parciais seguem como sprite. Também ganharam a contagem
  branca com sombra no canto e a **barra de desgaste** verde → vermelho nas
  ferramentas.
* **Contraste.** A linha selecionada da pausa virou uma barra escura com texto
  dourado (~8:1, antes ~1,6:1). Os botões do menu principal agora são de pedra
  com texto claro e ficam azuis com texto amarelo no hover, sempre com sombra
  de 1 px. As linhas da lista do craft ficaram mais claras, com texto escuro
  (~7:1).

### Texturas (`scripts/texture_painter.py`, `scripts/generate_texture_atlas.py`)

Novos painters para as opacas: terra, pedra, pedregulho (pedras de Voronoi
contornadas), pedregulho com musgo, cascalho, areia, argila, neve, gelo,
bedrock, tijolo, obsidiana, arenito (3 faces), tronco e topo de carvalho,
bétula e abeto, tábuas (4 réguas com emendas), estante, bancada, baú,
fornalha (acesa e apagada), jukebox, bloco de notas, esponja, spawner, TNT,
abóbora, netherrack, areia das almas, glowstone, lã e os blocos de ouro,
ferro, diamante e lápis. Os minérios (carvão, ferro, ouro, diamante,
redstone, lápis) usam pepitas com pixel de brilho e de sombra. Todos os tiles
emendam sem costura (verificado em 2x2).

Cutouts, as camadas neutras de grama e folha (tingidas pelo bioma), as rachaduras,
as ferramentas e a máscara da franja continuam com os painters antigos, e as
regras de alfa não mudaram.

**A bedrock tem tile próprio** (36, a célula do "moving block", que nunca é
desenhado). Antes ela reaproveitava o tile do pedregulho.

### Ícones de item (`scripts/generate_item_sprites.py` → `src/renderer/item_sprites.h`)

São 35 sprites 16x16 desenhados como mapas de caracteres (dá para revisar como
texto, e o gerador valida o tamanho e a paleta): lingote de ferro e de ouro,
diamante, lágrima de ghast, carvão, carvão vegetal, lápis, pó de redstone,
açúcar, pólvora, farinha de osso, bola de neve, bola de argila, bola de slime,
ovo, os quatro baldes, osso, linha, pena, sílex, couro, trigo, sementes, pão,
porco cru e assado, tijolo, papel, livro, tigela, sopa e flecha. Os outros
itens continuam vindo da folha do catálogo visual.

### Mobs (`src/renderer/mob_model.c`)

* **Bug corrigido no rasterizador texturizado.** Os pesos baricêntricos
  estavam associados ao vértice errado (cada função de aresta pesa o vértice
  *oposto*). Por isso toda pele saía cisalhada em faixas diagonais. Esse era
  o principal motivo do visual "feio".
* **Rostos pintados** na face frontal da cabeça, no lugar dos cubinhos de
  olho: porco (olhos e focinho com narinas), ovelha, zumbi (órbitas e boca
  funda), creeper (o rosto clássico), esqueleto (órbitas, nariz e dentes),
  vaca, galinha, aranha (oito olhos vermelhos) e pigman (meio rosto podre com
  osso).
* **Paleta corrigida.** O zumbi agora usa camisa ciano e calça azul (antes
  tudo era verde), o pigman é rosado com calça marrom (antes tinha camisa
  azul), a ovelha tem rosto e pernas cor de pele e a vaca tem **manchas
  brancas** em blocos 3x3.

## O que ainda falta (comparado ao Beta 1.7.3)

Levantado no código nesta passada. Não é promessa de escopo, só o mapa do
que falta.

**Itens e blocos que não existem:** bússola, relógio, vara de pesca e peixe
(cru e assado), sela (montar o porco), mapa, cookie e cacau, bolsa de tinta e
o resto dos corantes, discos (a jukebox existe, mas não tem disco), pintura e
lã colorida como bloco (a lã tem uma cor só no pool de itens).

**Mobs que faltam:** lobo (domesticável com osso) e lula. O Gigante não
precisa, porque ele nunca nasce na era.

**Mundo:** masmorras — feitas no gerador v11 (salas de pedregulho com spawner,
mobs e baú de loot); ver `docs/DUNGEONS.md`. O resto do worldgen e dos biomas
está sendo auditado na sessão paralela de desempenho e geração.

**Mecânicas presentes, mas abaixo da era** (passe de fidelidade em
`docs/MECHANICS_PASS.md`; o que ficou aberto está lá):

* O baú continua com **18 slots**, e o da era tem 27 (54 no duplo). Não foi
  feito: o save grava o baú como memória bruta e ampliá-lo quebraria a leitura
  de todo save existente; o motivo completo está no passe.
* O pistão empurra **até 12** blocos em cadeia (feito).
* Areia e cascalho que caem sobre a cabeça causam dano por esmagamento (feito,
  regra do MineNano, não verificada contra o Beta), e a cama tem a regra de
  "obstruída" (feito).
* O fogo agora roda por registro de fogos vivos, com taxas de queima por
  material e cadência de ~2 s (feito; custo medido no passe).
* O kit inicial passou a **20 terra + 9 tábuas**: bancada (4) + gravetos (2) +
  picareta de madeira (3) fecham exatamente a cadeia, então o primeiro
  minuto é craft, não busca de árvore. `test_feel_pass` e o playtest
  (`first_run`, `craft`) fixam o número.

## Verificação

`tests/run.ps1` (fast) e `tests/run.ps1 -Deep` passam com todas as mudanças.
As capturas foram geradas com `tests/render-preview.ps1` (`craft`,
`craftmissing`, `craft-multi3`, `inventory`, `catalog`, `furnace`, `pause`,
`mainmenu`, `settings`, `worlds`, `health`, `forest`, `overlook`,
`cave-torch`, `beach`) e com `tests/mob3d_scene.c`. Tudo isso é host: o
aparelho RG Nano segue NOT VERIFIED.

## Acréscimo (mesmo dia): mais sprites e botões unificados

* **59 sprites de item**: as 16 peças de armadura (couro, ferro, ouro e
  diamante), o arco, o isqueiro, o carrinho, o barco, a maçã dourada e os três
  corantes. Antes essas coisas apareciam com o ícone de um bloco qualquer (o
  arco era o desenho do dispensador).
* **Uma linguagem de botão** em todas as telas de título: `draw_stone_button`
  (pedra, azul com moldura branca no hover, texto amarelo com sombra) agora é
  usado pelo menu principal, pela criação e pela exclusão de mundo.
* **Fornalha** com o ícone do item em cada slot.
