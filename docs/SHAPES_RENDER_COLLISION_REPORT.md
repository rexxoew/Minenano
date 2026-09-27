# Shapes / bloco parcial — auditoria, ray hit e colisão: **INTEGRADO** (2026-09-27)

**Objetivo da fase:** fazer o renderer e a colisão realmente usarem os shapes que
já existem, sem alterar a arquitetura do renderer além do necessário.

**Resultado em uma linha:** as três camadas usam a geometria parcial. O **ray hit**
acerta o shape (o raio atravessa a metade vazia de uma laje e acerta a face correta
na metade sólida), a **colisão** apoia o jogador no topo do volume (y+0.5 numa laje
inferior) e a **mira de gameplay** deixou de travar numa laje vista pela metade
vazia. `test_game` passa inteiro e `lod0_shapes` fecha 25/25. Nenhum shape novo foi
criado e nenhuma assinatura pública existente mudou.

---

## 1. Shapes existentes

`src/game/shapes.c` define 10 famílias sobre `BLOCK_COUNT` ids. O módulo nunca
aloca e nunca toca estado do mundo.

| Kind | Blocos | Caixas | Geometria |
|---|---|---|---|
| `SLAB` | `BLOCK_SLAB` | 1 | metade inferior; meta `0x8` seleciona a superior |
| `STAIRS` | `WOOD_STAIRS`, `COBBLESTONE_STAIRS` | 2 | laje cheia embaixo + meia laje em cima (independente de orientação) |
| `FENCE` | `BLOCK_FENCE` | 3 | poste central + barra em x + barra em z |
| `DOOR` | `WOOD_DOOR`, `IRON_DOOR` | 1 | painel de 3/16; meta `0x1` abre |
| `BED` | `BLOCK_BED` | 1 | caixa baixa, topo em 9/16 |
| `SNOW_LAYER` | `BLOCK_SNOW_LAYER` | 1 | altura = (meta & 7)+1 oitavos |
| `CAKE` | `BLOCK_CAKE` | 1 | topo em 1/2 |
| `TORCH` | `BLOCK_TORCH` | 1 | poste fino, **não-sólido** |
| `NONE` | ar, água, lava, muda, trilhos, teia, plantas, culturas, placas, escada de mão, alavanca, botões, cana | 0 | sem volume |
| `FULL` | todo o resto (default, inclui `DOUBLE_SLAB`) | 1 | cubo cheio |

## 2. O que a auditoria encontrou

1. **`shapes.c` não era usado por nada além do próprio `tests/test_shapes.c`.**
   Nenhuma chamada em `src/`. O módulo era uma descrição validada e não lida.
2. **`WorldColumnView` já expõe `meta`** (`world.h:140`, populado em `world.c:869`),
   com o mesmo layout de índice de `blocks`. Não houve lacuna de arquitetura a
   abrir: o renderer podia ler metadados sem nenhuma mudança no world layer.
3. **As duas noções de solidez concordam.** `game_block_is_solid()` lê
   `block_info[id].flags`, e `shape_is_solid()` lê a tabela de shapes; para todos os
   blocos com shape parcial as duas dizem a mesma coisa — em particular
   `BLOCK_TORCH` é **não-sólido nas duas**, então a tocha é atravessável pelo
   jogador e continua sendo.
4. **O defeito já está vivo no mundo gerado.** `worldgen.c` coloca `BLOCK_FENCE`
   (linha 927, vilarejos) e `BLOCK_TORCH` (864, 939, 1065). Uma cerca gerada
   renderizava e colidia como cubo cheio. A tocha já era desenhada corretamente
   pelo caminho de cutout (`block_is_torch` está na lista de cutout).
5. **A colisão já é float-based, então integrá-la é contido, não arquitetural.**
   `player_support_surface()` devolve `float`; a movimentação compara
   `new_floor >= cur_floor - 0.05f` e `step_up_diff <= 1.05f`. O modelo só é
   inteiro porque `ground_surface_at()` soma 1 ao índice da célula. Trocar esse
   "+1" pelo topo da caixa e condicionar `clear_player_at()` às caixas é uma
   mudança localizada, **não** uma reescrita da física.
6. **Custo de acoplamento medido:** o renderer passou a depender de `shapes.c`,
   que estava em `build.ps1` e `scripts/build.sh` mas **não** nas linhas de build
   dos testes. Foram inseridas referências em 11 scripts (`run.ps1` +8,
   `run.sh` +7, e 1 em cada um dos 9 restantes), sempre imediatamente antes de
   `voxel_renderer.c`, de modo que nenhum build que não liga o renderer foi
   tocado.

## 3. Ray intersection (INTEGRADO)

`src/renderer/voxel_renderer.c`. O DDA foi **preservado**: a célula continua sendo
encontrada pelo walk existente, e a geometria parcial é testada dentro dela.

- `ray_box_entry()` — entrada de um raio numa caixa por *slab method*. Devolve
  `t`, eixo e sinal do passo. A condição `t_in >= travelled` é o mesmo contrato
  que o ramo de cutout já usa para os seus quads, e é o que impede um raio de
  reentrar numa caixa em que já está.
- O ramo novo em `cast_impl` fica **depois** do ramo de cutout e **antes** do
  registro de cubo cheio. Se a caixa mais próxima é atingida dentro do passo da
  célula, o hit é registrado; **se o raio erra o shape, `solid = 0` e o DDA
  continua** — exatamente o contrato que o caminho de cutout já implementava.
- A tocha nunca chega nesse ramo: ela é cutout e foi resolvida antes.

## 4. Face / hit / UV (INTEGRADO)

- **Face:** o eixo e o sinal vêm da face da caixa que o raio cruzou, não da face
  da célula. Numa laje inferior atingida de lado, a face é a lateral do shape.
- **Distância:** `best_t`, o `t` de entrada na caixa — não o `t` de entrada na
  célula. É isso que faz a laje ter 0,5 de altura em vez de 1.
- **UV:** `face_uv_box()` normaliza a textura à extensão da própria caixa. Sem
  isso uma laje inferior mostraria a metade de cima do tile em vez do tile
  inteiro comprimido em meio bloco. Um cubo cheio é a caixa [0,1], então a versão
  normalizada é a forma geral da `face_uv` existente, e o caminho antigo continua
  sendo o `else`.
- `hit_shape_box()` reconstrói a caixa a partir de `world_get_meta()` só no
  shading de um hit, e só para blocos com shape parcial — nenhuma assinatura
  pública mudou e nenhum estado global foi introduzido.

## 5. Colisão — **INTEGRADA**

`src/game/game.c`. A colisão deixou de tratar todo bloco sólido como um cubo
cheio, sem trocar o modelo: a interface já era float-based, então a mudança ficou
em três pontos.

- **`block_volume_y()`** (novo) devolve a extensão vertical do volume de colisão
  de uma célula: um cubo cheio ocupa a célula inteira, um shape parcial ocupa as
  suas caixas (`y+0 .. y+0.5` para uma laje inferior). Lê metadados só para blocos
  que realmente têm shape parcial.
- **`ground_surface_at()`** passou a devolver o topo do volume em vez de
  `célula + 1`. O candidato é a primeira célula cujo volume **começa** em ou abaixo
  dos pés, e a superfície é o topo desse volume.
- **`clear_player_at()`** testa o AABB do corpo contra as caixas do shape em vez de
  perguntar `game_block_is_solid()` por célula. A porta de solidez continua sendo
  `game_block_is_solid()`, e é isso que **mantém a tocha atravessável**: ela não tem
  flag `SOLID` e por isso nunca chega ao teste de geometria.

**Um erro meu, encontrado e corrigido por medição.** A primeira versão condicionava
o apoio a `topo <= pés + 0.05`. Isso está errado no caso descendente: ao aterrissar
o pé ultrapassa o topo em até um passo de queda (v≈5,6 × dt 0,05 ≈ 0,28 bloco), a
célula do chão era rejeitada, e o jogador afundava uma célula por vez até o fundo.
O `test_game` pegou isso na asserção de pulo (`test_game.c:334`). A regra correta é
sobre o **fundo** do volume, não o topo — e com ela os dois casos saem certos: quem
ultrapassa a aterrissagem é apanhado pelo volume em que já está, e o corpo de 2
blocos nunca cabe na metade vazia de uma laje superior de qualquer forma.

**Limite conhecido, não corrigido:** `ground_support_y()` (`game.c:693`), que apoia
os itens dropados, continua devolvendo topo de célula inteira — um item largado
sobre uma laje flutua meio bloco. É o mesmo tipo de defeito, num caminho que a fase
não cobria, e fica registrado.

## 5b. Mira de gameplay — **INTEGRADA**

`game_ray_target()` (`game.c:2005`), o raio de minerar/colocar, agora pergunta a
geometria antes de deixar uma célula parar o raio. Ele passou a acompanhar a
distância de entrada na célula (`travelled`) e, quando o bloco não enche a célula,
chama `shape_ray_hits()` no intervalo da própria travessia; se o raio erra o shape,
ele segue. Consequência visível: **uma laje deixou de ser mirável pela metade
vazia**, e o bloco "anterior" (que decide onde colocar) também avança corretamente.

A geometria ficou num lugar só: `shape_box_entry()` e `shape_ray_hits()` foram para
`src/game/shapes.c`, o dono canônico dos shapes. O renderer mantém a sua própria
`ray_box_entry` porque precisa também do eixo e do sinal da face, que o alvo de
gameplay não usa.

## 6. Testes

`tests/lod0_shapes.c` — **18 asserções, 0 falhas**, contra o raycaster real
(`voxel_renderer_debug_cast`), não uma reimplementação:

| Grupo | O que prova |
|---|---|
| cubo cheio (controle) | topo em y+1; a metade de cima também é sólida |
| laje inferior | topo em **y+0.5**, face −Y, célula própria |
| laje inferior, lado | **a metade vazia é atravessada**; a sólida acerta a lateral em t=0,5, face +X |
| laje superior | espelho: topo em y+1, metade de cima sólida, metade de baixo aberta |
| cerca | poste atingido pelo centro; o canto da célula abaixo das barras fica aberto |
| tocha | `shape_is_solid` = 0 e `shape_is_passable` = 1 |
| colisão / laje inferior | o jogador **repousa em y+0.5**, não em y+1 |
| colisão / laje superior | repousa em y+1, meio bloco acima da inferior |
| colisão / tocha | não sustenta o jogador: ele atravessa a célula |

O caso "a metade vazia é atravessada" é o que define a fase: sem ele, um bloco
parcial seria apenas um cubo com outra textura. As três asserções de colisão usam o
laço real de `game_update` (gravidade e apoio), não um atalho.

Além disso, `test_game` — que contém as seis cenas de colisão do projeto — passa
inteiro: **`all game logic, world and collision checks passed successfully!`**

## 7. Image gate — **FEITO** (`tests/shapes_image_gate.c`)

O gate desta fase não é "0 px": a camada de shapes **deve** mudar a imagem, e mudá-la
corretamente. O que se exige são as duas pontas, e as duas foram medidas com um
toggle test-only (`voxel_renderer_set_shape_hit`, default ON, OFF = renderer
pré-shapes):

| Cena | Pixels diferentes | Leitura |
|---|---:|---|
| **controle** — sem nenhum bloco parcial | **0 / 57.600 (0,00%)** | a camada de shapes é um no-op onde não há shapes: este é o 0 px |
| **shapes** — laje inferior, laje superior, cerca, escada, tocha, camada de neve | **4.912 / 57.600 (8,53%)** | a imagem muda, e de forma reprodutível |

Primeiro pixel divergente: (79, 111), antes `#edf7fe` depois `#84ac81`.

BEFORE / AFTER / DIFF escritos em `build/shapes-gate-{before,after,diff}.ppm`.

**Checagem visual — feita** (as três imagens, convertidas para PNG e olhadas):

- **BEFORE** (camada de shapes off): a fileira aparece como **cubos cheios** — os dois
  blocos de pedra ocupam a célula inteira e a cerca é um cubo maciço.
- **AFTER** (shapes on): os mesmos blocos são **lajes de meia altura**, a cerca é um
  **poste com duas barras** e a tocha é um sprite fino.
- **DIFF**: as manchas cobrem **exatamente o volume que o cubo ocupava e o shape
  deixa vazio** — a metade de cima das lajes e os cantos da célula da cerca. O céu, o
  horizonte, a grama e o terreno atrás estão **pretos**, ou seja intocados.

Isto é a assinatura correta: o que mudou é o que o bloco deixou de ocupar, e o que
apareceu no lugar é o que estava atrás. **Nada fora das células com shape mudou.**
Com isso o gate está fechado nas duas pontas: 0 px onde não há shapes, e uma
diferença cuja localização e conteúdo batem com a geometria.

## 8. Performance — **MEDIDA E AJUSTADA** (host, A/B intercalado)

Mesmo harness, A B A B …, 9 repetições × 8 quadros, 240×240, na cena de shapes:

| | delta ON−OFF |
|---|---:|
| primeira medição | **+3,358 ms (+16,7%)** |
| depois do ajuste | **+0,985 ms (+4,9%)** |

**Números de host; nenhuma alegação de RG Nano.** E é a cena mais desfavorável que
existe: *todos* os blocos visíveis são parciais, quando no mundo real eles são uma
minoria — então o custo por quadro no jogo real é proporcionalmente menor.

**De onde vinha, e o que foi feito.** O metadado era lido de duas formas com preços
muito diferentes: no DDA saía de `view.meta[index]` (o payload já resolvido, custo de
um índice), mas no shading `hit_shape_box` chamava `world_get_meta()` — bounds +
resolve de coluna + leitura — **por pixel com shape**, e era aí que estavam os 16,7%.

O ajuste é o padrão que o projeto já aplicou ao `blocks`: o `cast_impl` agora leva a
célula e o seu metadado para fora com o hit (`last_shape_meta` + a célula), e o
shading usa esse valor em vez de re-resolver. **A célula viaja junto e é conferida**,
então um hit que não veio pelo ramo de shapes — um sprite de cutout, o re-cast da
água — cai no lookup em vez de herdar um valor velho. Redução de 3,4× no delta.

**Uma correção que a medição desmentiu.** Ao fazer o ajuste eu também bloqueei a
normalização de UV para blocos de cutout, convencido de que a tocha (desenhada como
quad próprio, com o tile inteiro) estava sendo encolhida para dentro da caixa de
colisão. **A medição não sustenta isso:** o gate continua em 4.912 px e o mesmo
primeiro pixel, ou seja o guard não mudou um único pixel. Fica como defesa para um
cutout futuro com shape, não como conserto de um defeito observado.

## 9. Regressão

| Verificação | Resultado |
|---|---|
| `build.ps1` (ARMv7, sem `MINENANO_TESTING`) | **exit 0** |
| `build.ps1` (ARMv7, sem `MINENANO_TESTING`) | **exit 0** |
| `tests/lod0_shapes.c` | build limpo (`-Wall -Wextra`, 0 warnings), **exit 0**, **25/25** |
| `tests/shapes_image_gate.c` | build limpo, **exit 0** — 0 px no controle, 4.912 px na cena de shapes |
| `test_game` (seis cenas de colisão) | **exit 0**, `all game logic, world and collision checks passed` |
| `test_renderer` (fonte atual) | **exit 0** — ver abaixo |
| demais testes ligados ao renderer | **não reexecutados nesta passagem** |

**Correção de uma conclusão intermediária desta fase.** Durante a execução, o
`test_renderer` falhou com exit 14 (`LOD landing cell mismatch: hit (676,124,544)
expected (700,124,508) axis 2`, `test_renderer.c:614-616`), e numa primeira leitura
atribuí a falha à entrada de `shapes.c` no link, por sensibilidade de layout. **Isso
estava errado.** O que aconteceu foi concorrência: outro agente estava editando
`src/renderer/voxel_renderer.c` e `voxel_renderer.h` na mesma janela (mtimes 12:02 e
12:13), e a falha foi um estado transitório daquele arquivo no meio do trabalho dele.
Recompilado contra a fonte atual, o `test_renderer` **passa com exit 0**.

O que o A/B daquela investigação provou e continua valendo: com a ramificação de
shapes desativada na fonte, a falha era idêntica — portanto **não era desta fase**.
A conclusão que não se sustentou foi só a *causa* atribuída.

**Nota de operação:** este repositório teve dois agentes escrevendo nos mesmos
arquivos ao mesmo tempo nesta janela. Antes de qualquer verificação de regressão
aqui, confirmar que ninguém mais está editando `src/renderer/` — caso contrário o
resultado mede o estado do arquivo, não o da mudança.

## 10. Shapes ainda não integrados

- **Linha de visão dos mobs** (`game_line_of_sight`): usa `ray_stops_at()` por
  amostra, então um mob enxerga através de uma cerca.
- **`ground_support_y()` — FECHADA.** Apoio de itens dropados passou a usar
  `ground_support_surface()` (float, topo do volume de colisão), então um item largado
  numa laje repousa em **y+0.5** em vez de flutuar em y+1. O wrapper inteiro
  `ground_support_y()` continua existindo para o callback de mobs, que devolve `int`,
  e usa `ceilf` — o que preserva **exatamente** o comportamento anterior dos mobs
  (topo de cubo cheio já é inteiro; laje e neve continuam reportando a célula acima).
- **Porta de dois blocos — FECHADA.** A colocação põe a metade de cima com
  `SHAPE_META_DOOR_UPPER` quando há espaço (uma porta com bloco em cima fica de uma
  célula, como era antes), e `remove_door_pair()` limpa as duas metades **nos dois
  caminhos de quebra** — quebrar qualquer metade leva a outra junto, então uma porta
  quebrada nunca deixa painel pendurado no ar.

## 11. Próximo passo

1. **Checagem visual** das imagens do gate (`build/shapes-gate-*.ppm`) — é o único
   passo do §7 que falta.
2. **`ground_support_y()`** e **`game_line_of_sight()`**, os dois caminhos que ainda
   tratam a célula como cubo.
3. **Orientação de escada e porta** — desenhar o degrau virado exige ler os bits de
   `meta` no renderer.
4. **Reexecutar a suíte completa**, com ninguém mais escrevendo em `src/renderer/`
   (§9).
