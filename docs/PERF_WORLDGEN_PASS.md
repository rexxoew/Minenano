# Passe de desempenho + fidelidade do worldgen (2026-10-16)

Branch `claude/perf-worldgen-e68bba`, base `cbd9314`. Três frentes:
geração/streaming, FPS do renderizador e fidelidade do terreno ao Beta 1.7.3.
**Todos os números são de host** (Ryzen, `zig cc -O2`, x86_64-windows-gnu).
Nenhum número de RG Nano foi medido aqui.

## TL;DR

| o que | antes | depois | prova |
|---|---:|---:|---|
| derivação LOD1, ms/chunk (7x7 x 3 seeds) | 108,7 | **5,28** (v9) / 4,27 (v10) | `lod_derive_bench`, hash idêntico no v9 |
| pior chunk LOD1 | 227 ms | 11 ms | idem |
| seção do mundo, ms | 0,193 | 0,137 | `worldgen_bench`, hash idêntico no v9 |
| CPU do carregamento de mundo novo | 1750 ms | 75 ms | `load_time_bench` |
| chamadas até o mundo pronto (1 por substep de 1/60 s) | 226 (≥ 3,77 s) | **8 (≥ 0,13 s)** | idem |
| suíte fast | 108 s | 48 s | `tests/run.ps1` |
| suíte deep | ~4–5 min | 2,9 min | `tests/run.ps1 -Deep` |
| minérios por chunk vs Beta | ferro 4,8 / redstone 4,2 / diamante 1,05 | 77,7 / 24,9 / 3,1 (Beta 77 / 24,8 / 3,1) | `terrain_census`, `test_worldgen_beta` |
| chunks com lava na superfície | 7,8% | ~1% (Beta ~0,2–1%) | idem |

O gerador mudou de versão (**`MINENANO_WORLDGEN_VERSION` 9 → 10**) por causa
das correções de fidelidade: **mundos v9 salvos são recusados**, como em todo
bump de terreno anterior. As otimizações em si não mudam nenhum byte (o v9
com memos tem o mesmo hash do v9 original).

---

## 1. Geração e streaming

### 1.1 Onde estava o tempo

`load_time_bench` (novo) reproduz o carregamento de mundo novo
(`game_load_progress` com `!world_ready`: uma fatia LOD + uma unidade do
mundo por chamada) com as duas metades cronometradas:

```
world units 225: total 54 ms      lod steps 226: total 1366 ms
```

**95% da CPU do carregamento era a derivação LOD1**, não o mundo. O probe do
oráculo (`tests/wg_oracle_probe.c component`, build `-DMINENANO_WG_PROBE`)
mostrou por chunk LOD1: 9.372 chamadas ao oráculo que geravam
**1,15 M avaliações de `feature_for_cell`, 84 k de `trees_for_chunk`,
939 k alturas de pegada e 2,1 M de `fbm2`** (47% do tempo). Quase tudo
recomputação das mesmas funções puras: cada célula do chunk refazia a lista
de árvores dos 9 chunks vizinhos e a varredura de estruturas das 9 células de
96 blocos ao redor. O cache por chamada (`WgFeatureCtx`) só deduplicava
dentro de uma célula.

### 1.2 O que entrou: três memos exatos (`src/game/worldgen.c`)

Mesmo esquema do memo de altura já adotado (FASE-1): chave completa
(seed, versão, coordenadas), função pura, um acerto devolve exatamente o
valor que a recomputação devolveria. Todos seguem `worldgen_memo_enable`, então
o braço OFF desliga todos de uma vez.

| memo | entradas | índice | custo |
|---|---:|---|---:|
| `worldgen_biome_at` | 512 | hash (como o de altura) | 10 KiB |
| `feature_for_cell` entre chamadas | 64 | posicional `(ax&7, az&7)` | 1,8 KiB |
| lista de árvores por chunk | 64 | posicional `(cx&7, cz&7)` | 6,5 KiB |

**Medido e descartado: índice por hash nos dois memos pequenos.** A primeira
versão usava o mesmo hash do memo de altura e dava 10,5% de miss em árvores e
15% em features (13,1 ms/chunk). Com 16 chaves vivas em 64 slots, cerca de
dois pares colidem, e um par dentro do mesmo 3x3 se despeja mutuamente a cada
chamada. O índice posicional 8x8 nunca põe duas chaves de uma vizinhança 3x3
(nem do alcance 4x4 de um chunk LOD1) no mesmo slot: 13,1 → 5,28 ms/chunk.

Resultado, bytes idênticos (hash de 800 seções `13fe0179a9b1caf6` e de 147
chunks LOD1 `67b50eb473fb0bfb` iguais antes e depois):

* LOD1: **108,7 → 5,28 ms/chunk (20,6x)**, pior chunk 227 → 11 ms;
* seção do mundo: 0,193 → 0,137 ms (1,4x), pior seção 0,99 → 0,48 ms;
* efeito colateral: a suíte fast caiu de 108 s para 48 s (`slice_equiv`
  52,7 → <8 s, `shade_gate` 44 → 8,8 s).

Gate: `tests/test_worldgen_memo.c` (fast) gera seções, células LOD1 e células
do oráculo com memo OFF e ON numa ordem embaralhada que despeja e reabastece
entradas entre 6 seeds e as bordas do mapa, e exige igualdade byte a byte.
Mutação verificada: tirar a seed da chave do memo de árvores reprova o teste
("section differs: seed 12345 chunk 0,53").

### 1.3 Carregamento por orçamento de relógio (`src/game/game.c`)

Com a CPU do par (fatia + unidade) em ~0,5 ms, o carregamento passou a ser
limitado pelo ritmo do loop: `main.c` chama `game_load_progress` uma vez por
substep de 1/60 s, então 226 pares = **3,77 s de tela de carregamento** num
host que gasta 75 ms de CPU. Agora, com `!world_ready`, a chamada repete o
par até `GAME_LOAD_BUDGET_NS` (10 ms) de relógio. O laço sempre roda ao menos
uma vez, então um aparelho lento continua com um par por chamada; um rápido
carrega na velocidade da CPU. Os mesmos pares na mesma ordem: o mundo, a
quantidade de chunks LOD prontos no fim (14) e todo byte ficam iguais.

| | antes | depois |
|---|---:|---:|
| chamadas até pronto | 226 | 8 |
| piso de tela de carregamento (chamadas/60) | 3,77 s | 0,13 s |
| CPU total | 1750 ms | 75 ms |
| pior chamada | 13 ms | 10,4 ms |

O caminho ao vivo (`world_ready`) não mudou: uma unidade por chamada,
`stream_budget_ms` e o relógio roteirizado de `test_stream_budget` intactos.

**No aparelho** (estimativa, não medição): se o A7 for ~10–15x mais lento por
unidade, a CPU do carregamento vai de ~17–26 s para ~1 s, e o laço por
orçamento tira o piso de 60 pares/s.

### 1.4 Streaming durante o jogo

A fatia LOD1 ao vivo era ~6,8 ms no host ("até ~21 ms" nos docs antigos) e
agora é ~0,27–0,33 ms; a seção ~0,14 ms. O termo de *refill* que
`docs/FRAME_PROFILE_AB_INVESTIGATION.md` §5 deixou aberto (derivação do
worldgen v6 menos o memo de altura) é exatamente o que caiu — ver §2.

---

## 2. FPS do renderizador

**Nenhuma mudança no raycaster entrou neste passe.** O que se mediu foi o
efeito do resto (streaming + gerador v10) no frame, com o `frame_profile`
(120 quadros por linha, `lod_on`, todos os presets), base `cbd9314` contra
esta branch, duas duplas intercaladas, médias em ms:

| linha | render base | render branch | stream base | stream branch |
|---|---:|---:|---:|---:|
| nostream far | 25,8 / 25,2 | 24,9 / 22,4 | 0 | 0 |
| sprint far | 23,0 / 21,1 | 18,3 / 18,2 | 0 | 0 |
| recenter far | 17,5 / 16,8 | 14,6 / 13,8 | 1,08 / 0,98 | 0,42 / 0,41 |
| recenter normal | 11,5 / 11,7 | 12,1 / 11,5 | 1,00 / 1,04 | 0,39 / 0,35 |
| nostream/sprint short, normal | 12,8–16,9 | 12,2–15,7 | 0 | 0 |

Leitura: o termo de *refill* (`recenter` stream) caiu ~2,5x, o que fecha a
regressão que `FRAME_PROFILE_AB_INVESTIGATION.md` §5 deixou aberta; em far o
render ficou 3–4 ms menor, o que **não** é ganho do raycaster: o v10 tem
menos árvores (planície/tundra/savana sem copa) e portanto menos células
densas para o DDA atravessar. short/normal ficam dentro do ruído do host
(±1 ms entre as duas duplas). `postload` renderiza 1 ms → 12–20 ms por quadro
porque o carregamento agora termina em poucas chamadas e o quadro passa a ser
um quadro real, não de tela de carregamento. Um `stream_max` de 198 ms numa
linha (`recenter short`, 1ª dupla) não repetiu na 2ª (25 ms): ruído do host.

**Alavancas de FPS reavaliadas e não tentadas**, com o motivo:

* corte vertical de coluna / salto de ar do topo de coluna: recusados por
  medição (`FUTURE_ADDITIONS` §B, `DDA_POST_COLUMN_RANGE_PROFILE`: o ar
  restante é 99,3% "caudas de 1 célula" fora de banda, sem pool para saltar);
* aritmética por célula, `-O3`/unroll: dentro do piso de ruído, duas rejeições
  já registradas (`FPS_OPPORTUNITIES` §D);
* teste de ocupação condicional: já adotado (`OCCUPANCY_CACHE_REPORT`);
* caminho do céu: 0,4–1,3 ms por cena, rejeitado como prioridade
  (`SKY_PIXEL_PROFILE`);
* o degrau "+10–16% de custo LOD1 em far" apontava para o commit `bc5ea30`,
  que não existe mais no histórico, então não há como bisectar; sem medição
  não entra, e a regra "mudança no renderer exige 0 px" não foi acionada.
  `voxel_renderer.c` não foi tocado (a outra sessão refaz a UI lá).

Resolução de render segue sendo a única alavanca com caminho medido até 30 FPS
(`FPS_OPPORTUNITIES` §2.A), e depende de números do aparelho.

---

## 3. Fidelidade ao Beta 1.7.3 (gerador v10)

### 3.1 Método

`tests/terrain_census.c` (novo, relatório) gera colunas inteiras de 600
chunks (6 seeds, amostra espalhada pelo mapa) e conta: fatia de cada bioma,
bloco de superfície e subsolo por bioma, troncos por chunk por bioma e
espécie, cobertura do solo, minérios por chunk com faixa de y, perfil do
bedrock, ar de caverna, lava e lagos.

Referências do Beta 1.7.3 (código de `ChunkProviderGenerate.populate`,
`MapGenCaves`, `WorldGenLakes`, `BiomeGenBase.getRandomWorldGenForTrees`, e as
médias de minério por chunk da era pré-1.13 que esse populate produz):

| regra Beta | valor |
|---|---|
| bedrock | y0 sempre; y1–4 com chance (5−y)/5 por célula |
| carvão | 20 veios de 16, y 0–127 → ~142/chunk |
| ferro | 20 veios de 8, y 0–63 → ~77/chunk |
| ouro | 2 veios de 8, y 0–31 → ~8,2/chunk |
| redstone | 8 veios de 7, y 0–15 → ~24,8/chunk |
| diamante | 1 veio de 7, y 0–15 → ~3,1/chunk |
| lápis | 1 veio de 6, y em torno de 16 (0–30) → ~3,4/chunk |
| cavernas | célula escavada em y < 11 vira lava |
| lago de lava | 1 em 8 chunks tenta; y = rand(rand(120)+8); acima do mar só 1 vez em 10 → quase sempre subterrâneo |
| árvores por chunk | floresta/floresta tropical/taiga base+5; floresta sazonal base+2; planície/deserto/tundra −20 (nenhuma); demais só o bônus de 1 em 10 |
| espécies | floresta: 1/5 bétula, 1/3 do resto carvalho grande; tropical: 1/3 grande; taiga: abeto; padrão: carvalho, 1/10 grande; sem acácia nem arbusto |
| arbusto morto | 2 tentativas por chunk, só no deserto |

### 3.2 O que o censo achou no v9 e o que o v10 faz

| item | v9 | v10 | Beta |
|---|---:|---:|---:|
| carvão/chunk | 85 | 138 | ~142 |
| ferro/chunk (topo y) | 4,8 (32) | 77,7 (63) | ~77 (63) |
| ouro/chunk (topo y) | 3,4 (24) | 8,2 (31) | ~8,2 (31) |
| redstone/chunk | 4,2 | 24,9 | ~24,8 |
| diamante/chunk (topo y) | 1,05 (12) | 3,1 (15) | ~3,1 (15) |
| lápis/chunk | 3,0 | 3,3 | ~3,4 |
| caverna em y ≤ 10 | ar | lava | lava |
| chunks com lava na superfície | 7,8% | ~1% | ~0,2–1% |
| árvores/chunk planície | 0,10 | 0 | 0 |
| árvores/chunk tundra | (3% dos chunks) | 0 | 0 |
| savana/arbustal/pântano | 0,8 / 0,18 / 1,5 | ~0,1 | ~0,1 |
| floresta (bétula) | 3,4 (26%) | 3,8 (21%) | 5–8 (20%) |
| acácia, arbustos | sim | não | não |
| arbusto morto no deserto | ~16/chunk | ~2,6 | ~2 |
| bedrock y0..y4 | 100/80/60/40/20% | igual | igual |
| deserto: areia sobre arenito | sim | sim | sim |

Os minérios agora são veios: o patch 3x2x3 de antes é afinado por um hash por
célula (~metade das células), então um veio lê como bolha de ~9 blocos e não
como caixa; o carvão entrou no mesmo esquema (era célula única espalhada).
Efeito colateral medido: no censo de estruturas flutuantes de 100 seeds,
**componentes flutuantes caíram de 1999 para 234** (1341 → 3 isolados) — o
carvão de célula única pendurado no vazio das cavernas era a maior parte.

A floresta continua abaixo do Beta (3,8 contra 5–8 árvores por chunk) porque
cada chunk tem só quatro candidatos no layout congelado; subir isso mexeria nas
posições, e `WORLDGEN_LAYOUT_VERSION` fica em 6 de propósito. Presença maior
(96%) foi o que deu para fazer sem mover nada.

Gate: `tests/test_worldgen_beta.c` (fast, ~1,6 s) fixa as faixas de y, as
contagens dentro de ±30% do Beta, o perfil do bedrock, a lava das cavernas,
a raridade da lava na superfície, as árvores por bioma (troncos com copa —
toras de casa de vila não contam), a fatia de bétula, o deserto e o chão
frio. **Passa no v10 e reprova o v9.**

Cena de preview nova: `tests/render-preview.ps1 -Overlay deep-cave` (bolsão
logo acima do piso de lava).

### 3.3 Desvios que ficaram, com motivo

* **Cavernas são de ruído 3D, não as "minhocas" do `MapGenCaves`.** Ocupam
  ~16% do subsolo, mais que o Beta, então o piso de lava em y ≤ 10 forma lagos
  grandes. Trocar o escavador é reescrita do gerador (e das fases de LOD que
  não resolvem cavernas); fica como item aberto.
* **Neve é bloco de neve na superfície**, não grama + camada de neve como no
  Beta. A troca precisa da textura de lateral de grama com neve, que é da
  frente de texturas (`scripts/generate_texture_atlas.py`), fora deste passe.
* **Biomas são a tabela do projeto**, não a do Beta (há OCEAN, BEACH,
  MOUNTAINS como classes de altura; JUNGLE faz o papel da floresta tropical).
  Mantido: renomear ou reclassificar mexe em tint, LOD, mobs e saves.
* **Lagos de água** seguem em 24% dos chunks (Beta ~11% na superfície). Dentro
  de 2x e visualmente benignos; não mexidos.
* **Abóboras** 1 chunk em 4 (Beta 1 em 32): escolha documentada do projeto
  "para o mapa mostrá-las".
* Formas `TREE_ACACIA` e `TREE_BUSH` ficaram no código (predicados de copa),
  sem uso no v10.

---

## 4. Ferramentas novas

| arquivo | tier | o que faz |
|---|---|---|
| `tests/worldgen_bench.c` | audit | ms por seção por faixa de y + hash dos bytes |
| `tests/lod_derive_bench.c` | audit | ms por chunk LOD1 + hash das células |
| `tests/load_time_bench.c` | audit | CPU e chamadas do carregamento de mundo novo |
| `tests/terrain_census.c` | (manual) | censo de terreno para comparar com o Beta |
| `tests/test_worldgen_memo.c` | fast | memo ON == OFF |
| `tests/test_worldgen_beta.c` | fast | regras v10 contra o Beta |

Reproduzir o A/B do worldgen (as fontes de `src/` mais um bench):

```text
zig cc -target x86_64-windows-gnu -O2 -I include -I src/game tests/worldgen_bench.c src/game/worldgen.c -o build/wgb.exe
./build/wgb.exe 5 3      # hash + ms/seção
```
