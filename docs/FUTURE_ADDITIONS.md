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
| Pederneira (flint-and-steel) | Ignição de fogo no bloco mirado e do portal | **feito em 2026-10-08**: `ITEM_FLINT_AND_STEEL` (silex + ferro), acende fogo na mira e o portal via `try_portal_ignite`, detona TNT (`tests/test_tnt.c`) | era o pré-requisito do portal do Nether, agora fechado |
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
| **Corte vertical de coluna** | `voxel_renderer.c` (passo do DDA) | **avaliado e recusado em 2026-10-08 (host Ryzen 7 2700X)**: o protótipo `lod0_vertical_skip` mede +15–23% de frame em 12 cenas lean com 4760 px de divergência no flat (zero skips disparados — overhead puro; `build/vskip-bench.csv`). O reprofile (`docs/DDA_POST_COLUMN_RANGE_PROFILE.md`) mostra o pool esgotado: 99,3% do ar restante é outband (caudas de 1 célula), só 0,7% é inband desconhecido. Direção registrada: baratear inspeções, não pular mais células; sem medição no Nano nada mais entra |
| Burst de streaming LOD1 (hitch de ~130 ms) | `lod.c` + `main.c` | desenho atual já orçamenta por frame: 1 unidade/frame ao vivo + até 2 de catch-up andando + `stream_conserve` em raias de atraso + mundo antes do LOD (`game_load_progress`, `main.c:404,471-490`). Medido no host em caminhada de 60 s (`tests/slice_hitch.c`): streaming p50 2,7 ms, p95 8,1 ms, max 27,9 ms numa chamada; frame max é renderer (82 ms), não streaming. Corte por wall-clock (preempção no meio da unidade) estacionado: taxa o hot path e só se justifica com número do Nano |
| LOD2+ | `lod2.c` (+ `test_lod2`, `test_lod34`) | **ligado em 2026-10-09**: fallback default ON (fatia/prune/ocioso-do-LOD1, derivação rápida pedra/ar/água, +2 ms host na pior cena); LOD3/LOD4 como derivação pura atrás de switch default OFF (medido ~350 ms na `far` por pixels que o fog satura); janela 7x7 como switch + A/B (`docs/WINDOW77_AB_REPORT.md`), default 5x5. Aparelho: NOT VERIFIED |
| Índice de mesas de oclusão / BVH | — | não existe; hoje é voto de 5 amostras de raio por mob. BVH sobre terreno voxel dinâmico é reescrita do raycaster: sem número do Nano não entra (regra 1 e 5 abaixo) |
| **Depth buffer por pixel (mob↔mundo)** | — | deliberadamente fora desta fase: a oclusão é amostragem de raios (ver `docs/MOB3D_COST_REPORT.md` §6); depth por pixel só entra se o Nano medir necessidade, nunca por "3D igual Minecraft" |

## C. Visual — o que ainda se vê errado

| o que é | onde vive | nota |
|---|---|---|
| **Geometria desenhada das formas parciais** | `face_uv_box` (`voxel_renderer.c:3280`), chamado em `:6278`; caixas em `src/game/shapes.c` | **feito (FASE shapes)**: o raio para na face da caixa (`ray_box_entry`), UV normalizado por caixa; gate `tests/shapes_image_gate.c` na suíte (diferença documentada 4873 px, controle 0 px, +2,8% host). Linha aposentada em 2026-10-08 |
| **Mobs sem textura** | `src/renderer/mob_model.c` | **feito em 2026-10-08**: hide procedural 8×8 determinístico por parte (2 tons + speckle, preshade por face, fetch+store no fill; olhos/detalhes seguem chapados; `mob_tile_for`); gate de grão em `test_mob_anim` (18 cores vs ≤8 chapado); raster ~15→~35 µs/mob host (`docs/MOB3D_COST_REPORT.md` §2b). Sem atlas, sem save, sem mudança de geometria |
| Água lavada | `WATER_BLEND` (`voxel_renderer.c`) | 64→48 no lote de água; avaliado em 2026-10-08: sem captura de referência da era no repo, qualquer saturação além disso é chute — estacionado até haver referência pareada + leitura no aparelho |
| Névoa de LONGE | `render_dist_presets` | LONG 15→28 e SHORT 9→12 já saíram; avaliado em 2026-10-08: só resta medir em aparelho (protocolo em `docs/DEVICE_UX_GATE.md`), nada a codificar no host |
| Fog sem textura no LOD1 distante | `lod1_post_fog_cap` | **decidido e embarcado**: default ON (`voxel_renderer.c:827`), 0 px em 12 cenas, gate `lod_post_fog_cap` na suíte (`docs/POST_FOG_CAP_REPORT.md`). Linha aposentada em 2026-10-08 |

## D. Áudio — existe, mas é 16 kHz mono sintetizado

| o que é | onde vive | nota |
|---|---|---|
| **Amostras reais** (passos, quebra, água, explosão, mobs) | `src/platform/rg_nano/audio.c` | **geração embarcada em 2026-10-09**: tons harmônicos + ruído filtrado determinístico a 16 kHz, 20 vozes (SPLASH/PORTAL/FUSE novos), `.bss` ~46 KiB, fills verificados no host (`test_audio`); amostras **gravadas** seguem pendentes (precisam de gravação) |
| Som por bloco para pedaços/granido de queda, explosão de creeper, flecha, gado | enum `MINENANO_SOUND_*` (`game.h:1368–1399`) | **feito em 2026-10-08**: `EXPLODE` (creeper), `SHOOT` (arco/esqueleto/dispenser), `MOB_HURT` (corpo-a-corpo + flechada); **2026-10-09**: `SPLASH`, `PORTAL`, `FUSE` (pavio via observer); vocabulário pinado em 20 no `test_audio` |
| Áudio por distância/mudo ao longe | `game_audio_at` (`game.c`), `minenano_audio_event_vol` (`audio.c`) | **feito em 2026-10-08**: cheio até 8 blocos, queda linear até 24, mudo além; sem mixer, sem panning; cai para chamada cheia sem callback de volume (harness segue silencioso) |

## E. Mundo e entidades — peças grandes, fora do lote

| o que é | onde vive | nota |
|---|---|---|
| **Nether** (portal, dimensão 8:1, Ghast, Zombie Pigmen) | `docs/NETHER_ROADMAP.md` + `tests/test_nether.c` | **ligado em 2026-10-09**: rede de 16 links (reutiliza/adota, cauda no save); moldura 4x5 + pederneira acende 2x3; travessia 4 s a 8:1 com plataforma de chegada; geração própria (bedrock/lagos de lava/areia das almas/glowstone/ruínas de fortaleza, versão 110, mesmos arquivos por carimbo); Ghast (0-2 sulphur + 0-1 lágrima) + Pigman com barganha; céu/nevoeiro vermelhos; save com dimensão + retorno + links |
| Pathfinding por grafo | `mob_move_with_detour` (`mobs.c:404`) | **feito em 2026-10-08**: BFS limitado (grade 21×21, 12 waypoints, sem alloc) para CHASE cego >1,5 s; guloso segue para o resto; teste do bolso-U (engaja, cruza, nunca entra na parede) em `test_mobs` |
| Aparição/desaparecimento por luz e bioma | `mobs.c` | **feito em 2026-10-08**: hostis exigem luz ≤7 (tochas protegem), animais ≥9 em pasto (sem ocean/deserto/gelo/montanha), queima solar por skylight ≥13; callbacks `MobLightFn`/`MobBiomeFn` (NULL = legado); casos em `test_mobs` |
| Bebê/mudança de estação | — | fora do escopo Beta 1.7.3 |
| Queda de bloco como entidade animada | `trigger_sand_gravel_fall` (`game.c:3388`) | **feito em 2026-10-08**: areia/cascalho viram `FallingBlock` (pool de 16, gravidade, desenho mini-cubo com oclusão, pouso ou drop; teleport só com pool cheio); `game_save` assenta antes de escrever; caso em `test_survival_pass` |
| Fome (Beta 1.8) | `game->food` | **fora do escopo**: o jogo é Beta 1.7.3 e a fome é 1.8 |
| Multiplayer | — | fora de alcance em 64 MB |
| Mobs com caixa de colisão por forma parcial | `game_mob_box_free` (`game.c`) | **feito em 2026-10-08 (dano de queda)**: `fall_peak` por mob, mesma graça de 3 blocos do jogador, morte com loot pelo observer; casos em `test_mobs` |

## F. Ferramenta e infraestrutura

| o que é | onde vive | nota |
|---|---|---|
| Teste no **RG Nano físico** | `docs/DEVICE_UX_GATE.md` | protocolo pronto, **nunca executado**: framebuffer, botões, escrita no SD |
| Gate de desempenho no aparelho | `tests/device_hardening.c` | não rodou em hardware; gate de custo de mob/drop/inventário aberto |
| Medição do custo do edit→commit em frame | `docs/FULL_FRAME_PROFILE.md` | **medido** (`docs/EDIT_COMMIT_HITCH_REPORT.md`, harness `tests/edit_commit_hitch.c`; revalidado na árvore atual em 2026-10-08: edit ≈ controle, mutação ~0,01 ms): frame de edit custa o normal; o commit é 1 sync dominado pelo SO — sem correção que se qualifique |
| CI com suíte Deep | `.github` / `tests/run.sh --deep` | **feito em 2026-10-08**: `run.sh` com tiers (default fast; `DEEP=1`/`AUDIT=1` espelhando o ps1) + job Deep no CI (semanal + manual); PR segue só fast |
| Renderizador com GPU / renderer em SIMD | — | fora de alcance: o alvo é framebuffer direto |
| `tests/mob3d_bench.c` no dispositivo | `tests/mob3d_bench.c` | o custo de ~17–23 µs/mob é host-only (Ryzen 7 2700X); falta o número do Nano |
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
