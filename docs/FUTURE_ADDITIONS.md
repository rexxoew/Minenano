# Catálogo de adições futuras (Minenano)

Catálogo explícito do que **não está no jogo hoje** e pode entrar depois: o que
foi fechado nesta etapa, o que ficou deliberadamente de fora, e onde cada item
vive no código. Nada aqui é uma promessa de escopo; é o mapa do que falta, com
o custo real de cada peça, para que a próxima pessoa não precise reler as
cinco auditorias para decidir o que fazer.

Feito no lote de 2026-10-08. O que **já entrou** (baú, armadura, baldes, arco,
mobs, fluidos, fogo, redstone, gravidade, decaimento de folha, cama, flash,
ícones, fog) está em `docs/CHANGELOG.md`; o que **está pendente por decisão**
(Nether) está em `docs/NETHER_ROADMAP.md`. Este documento é o resto.

---

## A. O teto do lote de sobrevivência — peças faltantes em mecânicas já criadas

Pequenas, baratas e na mesma área de código do lote. Cada uma fecha uma frase
da LIMITATIONS.

| item | o que é | onde vive | custo |
|---|---|---|---|
| Double chest | Dois baús lado a lado viram 36 slots | `CHEST_SLOT_COUNT` (`src/game/game.h:740`), `chest_view_slot` (`src/game/game.c:4628`) | baixo: a busca de vizinhança + o cursor já são genéricos |
| Durabilidade de armadura | Peça vestida gasta ao receber golpe | `game_armor_defense_total` (`game.c:3548`), o verbo de uso em `game.c:4558`, save v6 | baixo: `InvSlot.durability` já existe; falta o campo no slot de armadura |
| Pederneira (flint-and-steel) | Ignição de fogo no bloco mirado e do portal | `ITEM_FLINT` só entra na receita de flecha (`game.c:214`); o verbo de uso de item está em `game_item_is_hand_item` (`game.c:3518`) | baixo; é o pré-requisito do portal do Nether |
| Repetidor como atraso | Repetidor atrasa o sinal em vez de ser fonte | `cell_is_powered` (`world_sim.c:94`) e `redstone_tick` (`world_sim.c:275`) | médio: precisa de um contador por célula no meta/estado |
| Porta, pistão e dispenser acionados | Bloco acionável reage a fio ligado | `redstone_tick` (só fio e tocha hoje); `BLOCK_PISTON` é só catálogo (`game.c:548`) | médio/alto: porta precisa de caixa de colisão dinâmica, pistão de mover-bloco |
| Balde dentro de dispenser/fornalha | Fluxo de item do baú para outro bloco | `furnace_tick`, `ChestEntity` | médio |
| Cofre portátil / baú em donkey | Baú em entidade viva | — | alto; fora do escopo Beta puro |
| Recolhimento de flecha do chão | Flecha cravada vira item (hoje some) | `ArrowEntity` (`game.c:763`) | baixo |

## B. Desempenho do raycaster — o maior gargalo conhecido

Auditoria e `NANO_PERFORMANCE_PROFILE.md` mediram **70–88% do tempo de CPU
marchando raios pelo ar vazio acima do terreno** no aparelho (10,5–14,9 FPS a
240×240 com LOD). O que já existe e o que resta:

| o que é | onde vive | nota |
|---|---|---|
| Pulo de seção vazia por preset | `apply_render_dist` (`voxel_renderer.c:838`) | já no FAR; ganha ~19 ms no dispositivo |
| **Corte vertical de coluna** | `voxel_renderer.c` (passo do DDA) | abrir mão de marchar o vazio acima do relevo: subir do topo da coluna residente em vez do chão da janela. É a peça que ataca os 70–88% e **não existe** |
| Burst de streaming LOD1 (hitch de ~130 ms) | `lod.c` | picos em 3 frames consecutivos ao andar rápido; resolver exige orçamento por frame com corte, não só limite total |
| LOD2+ | `lod2.c` (protótipo, default OFF) | parado por acordo |
| Índice de mesas de oclusão / BVH | — | não existe; hoje é 2 raios de oclusão por mob |

## C. Visual — o que ainda se vê errado

| o que é | onde vive | nota |
|---|---|---|
| **Geometria desenhada das formas parciais** | `face_uv_box` (`voxel_renderer.c:2055`), chamado em `:4740`; caixas em `src/game/shapes.c` | colisão e mira já são por caixa; **o desenho ainda é o cubo inteiro** — a laje de baixo pinta o topo em y+1, não y+0.5. É o item visual mais citado das auditorias |
| **Mobs sem textura** | `src/renderer/mob_model.c` | cores chapadas, sem atlas; parece protótipo ao lado do mundo texturizado |
| Água lavada | `WATER_BLEND` (`voxel_renderer.c`) | 64→48 no lote de água; a era clássica é mais saturada ainda — calibrar contra captura de referência |
| Névoa de LONGE | `render_dist_presets` | LONG 15→28 e SHORT 9→12 já saíram; falta medir em aparelho |
| Fog sem textura no LOD1 distante | `lod1_post_fog_cap` | gate existe (`tint_ao_gate`, post-fog cap); falta decidir se vira shipping |

## D. Áudio — existe, mas é 8 kHz mono sintetizado

| o que é | onde vive | nota |
|---|---|---|
| **Amostras reais** (passos, quebra, água, explosão, mobs) | `src/platform/rg_nano/audio.c` | hoje é sintetizador mono 8 kHz em `/dev/dsp`, **off por padrão** por falta de amostras de qualidade. Gravar/gerar amostras e subir para 16 kHz é a peça que falta |
| Som por bloco para pedaços/granido de queda, explosão de creeper, flecha, gado | enum `MINENANO_SOUND_*` (`game.h:1270–1288`) | as 4 classes de som por material já existem (pedra/madeira/areia/grama); faltam os eventos de mob/explosão |
| Áudio por distância/mudo ao longe | — | não existe |

## E. Mundo e entidades — peças grandes, fora do lote

| o que é | onde vive | nota |
|---|---|---|
| **Nether** (portal, dimensão 8:1, Ghast, Zombie Pigmen) | `docs/NETHER_ROADMAP.md` | pendência decidida; §0 já lista os pré-requisitos que existem hoje (obsidiana produzida pelo jogo) |
| Pathfinding por grafo | `mob_move_with_detour` (`mobs.c:404`) | hoje é **detour guloso** — contorna obstáculo, não resolve labirinto. Testado (`tests/test_mobs.c:445`) |
| Aparição/desaparecimento por luz e bioma | `mobs.c` | spawn é por horário/hostilidade; não há regra de luz nem de bioma |
| Bebê/mudança de estação | — | fora do escopo Beta 1.7.3 |
| Queda de bloco como entidade animada | `trigger_sand_gravel_fall` (`game.c:3388`) | areia/cascalho hoje teleportam até o primeiro apoio em um passo; sem animação e sem dano de queda |
| Fome (Beta 1.8) | `game->food` | **fora do escopo**: o jogo é Beta 1.7.3 e a fome é 1.8 |
| Multiplayer | — | fora de alcance em 64 MB |
| Mobs com caixa de colisão por forma parcial | `game_mob_box_free` (`game.c`) | já lê as caixas de `shapes.c`; falta agravidade de mob caindo de altura |

## F. Ferramenta e infraestrutura

| o que é | onde vive | nota |
|---|---|---|
| Teste no **RG Nano físico** | `docs/DEVICE_UX_GATE.md` | protocolo pronto, **nunca executado**: framebuffer, botões, escrita no SD |
| Gate de desempenho no aparelho | `tests/device_hardening.c` | não rodou em hardware; gate de custo de mob/drop/inventário aberto |
| Medição do custo do edit→commit em frame | `docs/FULL_FRAME_PROFILE.md` | o número 94–125 ms foi aposentado; a medição atual é tarefa aberta |
| CI com suíte Deep | `.github` / `tests/run.sh -Deep` | suíte lenta (270 s de testes paralelos + 260 s de fast); rodar em PR só para fast |
| Renderizador com GPU / renderer em SIMD | — | fora de alcance: o alvo é framebuffer direto |
| `tests/mob3d_bench.c` no dispositivo | `tests/mob3d_bench.c` | o custo de 11–25 µs/mob é host-only; falta o número do Nano |
| Salvv em microSD no aparelho | `save.c`, `region_store.c` | `MINENANO_SAVE_DIR` existe; qual diretório da firmware escreve fica por confirmar |

---

## Como decidir o próximo item

1. **Custo de frame primeiro.** Se o item mexe no DDA ou no LOD, medir com a
   ferramenta do projeto antes e depois (`tests/benchmark-renderer.ps1`,
   `tests/lod-benchmark.ps1`, `run-performance-suite.ps1`) — sem medição não
   entra.
2. **Bit-exatidão antes de beleza.** Qualquer mudança de renderizador precisa de
   gate 0 px (A/B byte-idêntico) quando a intenção é cosmética, ou de uma
   captura novininha quando a intenção é mudar a imagem.
3. **Zero alocação no loop.** Tudo que for entidade nova usa pool fixa, como
   `ArrowEntity` e a pool de mobs. Nenhum `malloc` por frame.
4. **Um save de cada vez.** Mudança de layout de save = bump de versão +
   recusa explícita de versões antigas, como já é o padrão (`v5` e `v6`).
5. **Teste no aparelho antes de prometer.** Nenhum número de RG Nano neste
   repositório é medido; é a pendência que destrava o resto.
