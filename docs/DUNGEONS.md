# Masmorras (monster dungeons) — gerador v11

Branch `claude/dungeons-1f21d6`, base `main`. Gerador **v10 → v11**
(`MINENANO_WORLDGEN_VERSION`): mundos v10 salvos são recusados, como em todo
bump de terreno. Todos os números abaixo são **medidos no host** (zig cc
`-O2`, x86_64-windows-gnu). Nenhum número de RG Nano foi medido aqui.

## O que foi feito

| parte | onde | o que faz |
|---|---|---|
| sala no subsolo | `src/game/worldgen.c` (`dungeon_*`) | sala de pedregulho cavada na rocha, com manto de musgo em ~25% do piso |
| spawner | `worldgen.c` + `mobs.c` (`mob_dungeon_tick`) | um spawner no centro; gera zumbi, esqueleto ou aranha (um tipo por spawner, pela posição) |
| baú de loot | `game.c` (`game_dungeon_loot`, `game_chest_at`) | 1 ou 2 baús nas paredes; ao criar o registro, 8 rolagens de loot da era |
| ativação | `game.c` (`game_update_dungeon_spawners`) | varre os 3x3 chunks ao redor do jogador ao trocar de chunk |
| persistência | `game.h` (`CHEST_ENTITY_LIMIT` 16 → 48), `save.c` (inalterado) | o baú usa o mesmo registro e o mesmo save dos outros baús |
| testes | `tests/test_dungeons.c`, `run.ps1`, `run.sh` | suíte fast (`test_dungeons`, ~5 s) |
| cena | `tests/preview_scenes.c` (`dungeon`), `tests/render-preview.ps1` | captura `-Overlay dungeon` |

## Regras de geração

Determinístico por `(seed, versão, chunk)`. Para cada chunk, **8 tentativas**
(como o populador da era). Uma tentativa vira masmorra quando:

- o centro cai dentro do próprio chunk e a caixa cabe no mundo;
- o piso e o teto (camadas `cy-1` e `cy+3`) são rocha natural sob toda a
  pegada, incluindo as paredes; nenhuma água ou lava toca a sala;
- 1 a 5 células de parede no nível do piso são ar de caverna (aberturas);
- nenhuma tentativa **anterior e válida** (ordem `(chunk z, chunk x, tentativa)`)
  se sobrepõe a ela (caixas separadas por 1 célula de margem).

Tamanho: meio-lado interno 2 ou 3 → interior 5x5 a 7x7, casca de 1 bloco →
7x7 a 9x9 (a casca é a pegada). Altura interna 3 (`cy..cy+2`). Centro do
spawner em `cy` entre y 6 e 65 (`6 + h % 60`). Paredes e teto são pedregulho;
piso é pedregulho com ~25% de musgo. Baús: até 2, três tentativas cada, em
células da parede interna cuja célula externa é rocha (não nos cantos).

A validade lê só a função de terreno, nunca outro bloco gerado. Por isso a
seção (`worldgen_generate_section`, que carimba as caixas dos 3x3 chunks
vizinhos cortadas à seção) e o oráculo por célula (`worldgen_block_at`) dão o
mesmo resultado, qualquer que seja a ordem de geração. Um memo direto de 256
entradas guarda o veredito de terreno de cada tentativa.

## Números medidos

| medida | valor | onde |
|---|---:|---|
| masmorras por chunk, mundo inteiro (54x54), 3 seeds | **0,042 / 0,041 / 0,046** | `build/dg/census.exe` (seeds 12345, 1374496513, 777) |
| masmorras, seed do teste `0x51ed2701` | 0,041 (120 em 2 916 chunks) | `test_dungeons` |
| salas medidas (24 spawners) | 24 de 24 válidas; pegada 49–81 células | `test_dungeons` |
| baús por sala | 44 baús em 24 salas (≈1,8) | `test_dungeons` |
| células de sala: seção == oráculo | **7 585 de 7 585** | `test_dungeons` |
| loot por baú | 8,00 pilhas em média (8 rolagens caíram em slots distintos) | `test_dungeons`, 200 baús |
| tipos de item distintos no loot | 13 | idem |
| maçã dourada | 17 em 1 600 rolagens (1,06%; peso 1/101 = 0,99%) | idem |
| mob: primeira ativação (1 teste) | 1 corpo a 5 blocos, 0 antes de 10 s | `test_dungeons` |
| mob: tipo por spawner, 400 posições | zumbi 213 / esqueleto 102 / aranha 85 (alvo 2:1:1 = 200/100/100) | idem |
| custo, seção (`worldgen_generate_section`) | **0,29–0,32 ms (v10) → 0,33–0,35 ms (v11)**, ~+10% | `build/dg/bench_*.exe`, 6 144 seções, com a suíte deep rodando ao lado |
| custo, oráculo (`worldgen_block_at`) | **0,0008 ms/célula (v10) → 0,0014–0,0018 ms/célula (v11)**, ~2x | `build/dg/b2_*.exe`, 142 400 células |

A densidade fica perto da da era: o Beta 1.7.3 tenta 8 vezes por chunk e uma
masmorra cai em uma fração dos chunks; 0,04 por chunk é a mesma ordem de
grandeza. Não foi medida contra o Beta em si; o número é do gerador deste
projeto.

## Mobs

- Ativação só com o jogador a até **16 blocos** do spawner (distância ao
  centro do spawner).
- A cada **10–30 s** (intervalo sorteado a cada ativação, por spawner).
- Uma ativação gera **1 a 4** corpos do tipo do spawner, a até **4 blocos** do
  centro, em piso sólido com espaço para o corpo.
- No máximo **6** corpos de masmorra vivos a até 8 blocos do spawner
  (`MOB_DUNGEON_NEARBY_MAX`), e o pool respeita `MOB_LIMIT` (24).
- **Sem exigir escuridão** e sem pedir luz; em dificuldade PACÍFICO não nasce
  nada; no Nether o spawner não ativa.
- Corpos de masmorra **não somem com o dia** (a sala é subterrânea) e somem
  só ao passar de 128 blocos, como qualquer mob.
- Tipo: `mob_dungeon_kind` = zumbi (2/4), esqueleto (1/4), aranha (1/4), pela
  posição e a seed. Um tipo por spawner.

## Loot

Pool ponderado, 8 rolagens por baú, cada pilha em slot livre (sorteado; se
ocupado, avança):

| item | peso | quantidade |
|---|---:|---|
| pão | 10 | 1 |
| trigo | 10 | 1–4 |
| ferro (lingote) | 10 | 1–4 |
| redstone (pó) | 10 | 1–4 |
| pólvora (`ITEM_SULPHUR`) | 10 | 1–4 |
| linha | 10 | 1–4 |
| osso | 10 | 1–4 |
| balde | 10 | 1 |
| semente | 10 | 1–4 |
| ouro (lingote) | 5 | 1–4 |
| ovo | 5 | 1–2 |
| carvão | 5 | 1–4 |
| maçã dourada | 1 | 1 |

Todo item do pool existe em `src/game/game.h`; o teste confere que o id é
menor que `ITEM_COUNT`, que o tipo é material e que a pilha está no limite.
O loot é puro em `(seed, x, y, z)`: a mesma posição sempre rola o mesmo baú.

O loot é aplicado **quando o registro do baú é criado** (ao abrir pela
primeira vez). O registro depois persiste como qualquer baú: `save.c` já o
grava e o lê, e o teste recarrega o mundo e confere o conteúdo byte a byte.

## Ficou de fora (e por quê)

- **Sela, disco e outros itens do loot do Beta.** Sela e disco de música não
  existem neste jogo; o pool só usa itens que existem.
- **Tipo do mob sorteado a cada ativação.** O Beta sorteia um tipo a cada
  spawn; aqui é um tipo fixo por spawner, como pedido.
- **Intervalo e lote exatos do Beta.** Usamos 10–30 s e 1–4 corpos, como
  pedido; o Beta usa um atraso sorteado e uma contagem de vizinhança própria.
- **Corpos de masmorra não são salvos.** Como todos os mobs, são estado de
  sessão; o spawner volta ao reabrir o mundo, e o baú não.
- **Limite de 48 registros de baú.** Cada baú aberto (de qualquer origem)
  ocupa um registro. Ao esgotar, abrir um baú novo falha com
  `STATUS_INVENTORY_FULL`. Subir o limite aumenta o tamanho do save.
- **Luz da sala.** Sem tochas de origem, a sala é escura; a cena de prévia
  acende uma tocha no piso.
- **Água na sala.** Lagos rodam depois das masmorras e podem inundar uma sala
  que está ao nível da água. Não foi tratado.
- **Custo do oráculo.** `worldgen_block_at` ficou ~2x mais lento por célula
  (tabela de 72 tentativas por chamada). A seção só ~10%. O oráculo é usado
  pelo LOD, por fallback de blocos não residentes e por testes; se virar
  gargalo, o próximo passo é memoizar as tentativas por chunk.
- **Mundo real não verificado.** Não há medição no RG Nano.

## Verificação

- `tests/run.ps1` (fast): **56 execuções, passou**, 31,7 s (EXIT 0).
- `tests/run.ps1 -Deep`: **75 execuções, passou**, 242,8 s (EXIT 0),
  incluindo `test_worldgen_integrity` (54 seeds, 0 blocos flutuantes),
  `test_floating_structures`, `test_worldgen_beta`, `test_worldgen_memo` e
  `slice_equiv`.
- Prévia: `tests/render-preview.ps1 -Overlay dungeon`. A sala aparece com o
  piso e as paredes de pedregulho, o spawner ao centro e um baú na parede, mas
  escura (a tocha fica fora do quadro). É uma verificação visual parcial.
