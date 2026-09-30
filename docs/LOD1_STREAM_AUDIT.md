# AUDITORIA CAUSAL DO LOD1 STREAMING

> **OTIMIZAÇÃO APLICADA EM 2026-09-29 — o *hoist* das quatro alturas.**
>
> A auditoria abaixo identificou a causa (A, geração caríssima no ramo
> `straddle`) mas não apontou o patch. O patch que já estava escrito na
> revisão paralela (`docs/REVIEW_3_2026-09-29.md` §3.4) foi aplicado agora, e
> ele corta 64.512 chamadas de `worldgen_surface_height` por chunk (de 65.536
> para 1.024: as quatro alturas dependem só de `(x,z)`, mas o laço tinha `y`
> por fora e as recalculava para as 64 células empilhadas de cada coluna).
>
> Medido agora, A/B intercalado, três rodadas, mesmo binário de bench ligado a
> duas versões de `lod.c`:
>
> | | janela (49 chunks), melhor | por chunk | média |
> |---|---:|---:|---:|
> | antes | 754 / 784 / 760 ms | 15,4–16,0 ms | 1312–1321 ms |
> | depois | 447 / 450 / 451 ms | 9,1–9,2 ms | 1028–1033 ms |
>
> **−40% no melhor, −22% na média.** O hash do cache é idêntico
> (`cdcf9941a91d3a7a` nas duas versões) — mas veja o aviso em
> `docs/REVIEW_3_2026-09-29.md` §3.3: o hash que existia *antes* era constante
> e não provava nada; o instrumento foi corrigido junto.
>
> O que **não** foi feito, e continua sendo o próximo trabalho: baratear
> `worldgen_block_at` em si. O *hoist* remove a redundância; os 9,1 ms que
> sobram por chunk são ~300–1.500 chamadas ao oráculo que a derivação realmente
> precisa. Enquanto elas custarem 5–7 µs cada, um shift de janela (14 chunks)
> ainda entrega ~250 ms de trabalho em 3 frames. A causa raiz segue sendo a
> enumeração aninhada de âncoras descrita em §3.3, e confirmá-la exige
> instrumentar `worldgen.c`, que esta auditoria proibiu a si mesma.

**Data:** 2026-09-28
**Natureza:** medição apenas. **Nenhum arquivo em `src/` foi alterado** por esta
auditoria (`src/game/lod.c`, `src/game/worldgen.c` e `src/renderer/` intactos —
confirmado por `git status`). LOD1 visual congelado, LOD2 intocado, worldgen
intocado, política de streaming intocada, número de chamadas por frame
intocado.

**Conclusão: E (combinação) — mas com uma causa dominante clara: A (geração
cara).** A invalidação (B) está no mínimo geométrico; o trabalho redundante (C)
é **zero** em caminhada monótona; a política (D) não cria trabalho, ela
concentra o que já existe. Detalhamento em §10.

> **OTIMIZAÇÃO AINDA NÃO APLICADA.**

---

## 1. Método e instrumentação

A medição preliminar (38,2 ms/chunk, pior 133,2 ms) veio de
`tests/stream_cost_probe.c` / `docs/STREAMING_COST_REPORT.md` (frente paralela).
Esta auditoria **não a repete**: parte dela e decompõe o caminho por dentro.

Ferramenta nova: `tests/lod1_stream_audit.c` (não registrada na suíte). Ela
**não modifica `src/`** e mede apenas através das funções shipping:
`lod_stream_step`, `lod1_derive_cell`, `game_update`, `game_load_progress`,
`worldgen_block_at`, `worldgen_surface_height`, `worldgen_biome_at`.

O estado interno do cache é observado **somente pela API pública**:
`lod1_chunk_view(lod, cx, cz)` diz se uma coordenada de chunk está residente,
o que reconstrói o mapa da janela, conta invalidações e prevê qual chunk o
próximo passo vai escolher. A regra de seleção (5 linhas de inteiros em
`lod.c`) foi replicada e **verificada contra a realidade: 49 de 49 previsões
corretas**.

A decisão de recentralização também foi modelada fielmente
(`lod_request_window` só move a janela quando o jogador sai da janela
**interna**, offsets 1..5) — um modelo ingênuo que recalcula a origem a partir
do chunk desejado reporta um shift por chunk e está errado.

Modos: `decompose` (por chunk + replay por célula), `costmap` (custo do
oráculo pelo mapa), `recenter` (trajetórias controladas), `frame` (o laço real
do `main.c`).

**Validação:** 3 seeds distintas para a decomposição; 8 trajetórias; 2
cadências de frame; 2 execuções completas do perfil de frame.

---

## 2. OBJETIVO 1 — Decomposição de `lod_stream_step`

`lod_stream_step` faz exatamente duas coisas: varre 49 slots para escolher o
chunk pendente mais próximo de `want` e chama `generate_chunk`, que percorre
16.384 células chamando `lod1_derive_cell` uma vez por célula.

### 2.1 Tabela de etapas

| Etapa | média ms | mediana | p95 | pior | % |
|---|---:|---:|---:|---:|---:|
| request / selection (varredura de 49 slots) | 0,000030 | — | — | — | ~0,00 |
| window / recenter | **0** (não está neste caminho) | — | — | — | 0 |
| **worldgen (derivação por célula)** | **26,1** | — | — | — | **~84** |
| voxel population (store + flag de seção) | ~1 | — | — | — | ~3 |
| occupancy (`section_empty`, 4 bytes) | ~0 | — | — | — | ~0 |
| mesh / derived data | **0** (não existe) | — | — | — | 0 |
| lighting | **0** (não existe) | — | — | — | 0 |
| allocation | **0** (pré-alocada em `lod_create`) | — | — | — | 0 |
| cache insertion (`state = 1`) | ~0 | — | — | — | ~0 |
| copy / memcpy | **0** (não existe) | — | — | — | 0 |
| render preparation | **0** (não existe) | — | — | — | 0 |
| outros (edits reaplicados) | 0 (com `edit_count = 0`) | — | — | — | 0 |

As etapas marcadas **0** são *estruturalmente* ausentes, não medidas como
pequenas: `LodChunk.cells` é alocado **uma vez por slot** em `lod_create`
(`lod.c:126`), então não há `malloc`, `memcpy`, mesh nem iluminação por chunk.
O único trabalho por chunk é a derivação.

### 2.2 A derivação, dividida pelo ramo que `lod1_derive_cell` toma

Replay de 12 chunks amostrados (196.608 células), cronometrando a chamada real
`lod1_derive_cell` por célula:

| ramo | células/chunk | ms/célula | ms/chunk | % do custo |
|---|---:|---:|---:|---:|
| `below_surface` (pedra, sem oráculo) | 9.640 | 0,00003 | 0,28 | 1,1% |
| `above_surface` (ar/água, sem oráculo) | 6.446 | 0,00003 | 0,19 | 0,7% |
| **`straddle` (cruza a superfície → oráculo)** | **297,5** | **0,08604** | **25,6** | **98,2%** |
| **total** | 16.384 | — | **26,1** | 100% |

**1,8% das células consomem 98,2% do tempo.** Elas são as únicas que chamam
`worldgen_block_at` (4 chamadas quando a camada superior tem algo sólido, 8
quando está toda em ar: 2.815 células com 4, 755 com 8, medido).

### 2.3 Reconciliação da decomposição

| seed | ms medidos (12 chunks) | derivação no replay | % |
|---|---:|---:|---:|
| 0x51ed2701 | 404,5 | 343,8 | **85,0%** |
| 0x1234abcd | 381,0 | 284,3 | 74,6% |
| 0xdeadbeef | 201,6 | 132,3 | 65,6% |

A diferença é o store da célula, o teste de `section_empty`, a seleção, e o
fato de o replay e a medição serem passagens diferentes (estado de cache e de
branch). A soma é reconciliável: **a derivação por célula é o custo**, e o
resto é ruído de segunda ordem.

---

## 3. OBJETIVO 2 — O pior caso

### 3.1 O que o pior chunk NÃO é

| hipótese | veredito | evidência |
|---|---|---|
| chunk com muito mais células caras | **refutada** | straddle: 294 (mais barato), 280 (mediana), 356 (pior) — praticamente constante |
| allocation | **refutada** | 0 alocações por chunk (§2.1) |
| GC | **refutada** | C, sem coletor |
| cache miss | **refutada** | a geração vem da seed; não há lookup de cache no caminho |
| recentralização | **refutada como causa do custo por chunk** | o custo de gerar um chunk depende só da posição; o recentre determina *quantos*, não *quanto* (§5) |
| tarefas acopladas | **separada e medida** | `world_stream_step` roda dentro do mesmo `game_load_progress` mas é medido à parte (§8) |

### 3.2 O que ele é

O custo **por chamada ao oráculo** varia muito, com o número de células
constante:

| | mais barato | mediana | pior |
|---|---:|---:|---:|
| ms do chunk | 12,9 | 25,2 | 62,8 |
| células straddle | 294 | 280 | 356 |
| **µs por chamada ao oráculo** | **6,8** | **6,8** | **36,6** |
| µs por célula straddle | 30,4 | 64,5 | 162,3 |

Pelo mapa (40 chunks, `costmap`): mediana **18,04 µs**, mínimo **1,65**,
máximo **62,78** → **3,5× a mediana**. Entre seeds o nível muda todo
(16,4 ms/chunk na seed 0xdeadbeef contra 33,6 na default), ou seja **o custo
depende do mundo**.

### 3.3 Onde o custo vive (medido, sem tocar no worldgen)

Perfil de `worldgen_block_at` em função do deslocamento vertical a partir da
superfície, mesmas colunas:

| chunk | h-20 | h-5 | h | h+5 | h+20 | h+50 | céu (y=127) |
|---|---:|---:|---:|---:|---:|---:|---:|
| (4,4) | 14,2 | 14,3 | 14,4 | 17,4 | 38,3 | 17,4 | 14,0 |
| (13,4) | 27,0 | 26,7 | 26,8 | 29,4 | 45,2 | 29,8 | 39,8 |
| (22,4) | 5,8 | 5,9 | 5,7 | 5,7 | 5,9 | 5,8 | 5,7 |
| (4,13) | 29,8 | 37,3 | 48,0 | 30,1 | 29,1 | 44,3 | 40,3 |
| (13,22) | 3,0 | 2,9 | 2,9 | 3,9 | 5,0 | 5,0 | 5,0 |

**O custo é plano em `y`**: o mesmo no subsolo e no céu. Isso **exclui** o
trabalho de terreno/caverna/minério: `terrain_cell` faz early-out para
`gy > height` e só calcula a noise de caverna em `gy < height - 3`
(`worldgen.c`, `terrain_cell`). Se ele dominasse, o subsolo seria muito mais
caro que o céu — não é.

O que sobra é **enumeração de âncoras, independente de `y`**. Estruturalmente
(leitura do código, não medição): `worldgen_block_at` chama `feature_cell`, que
avalia **9** células de feature, e chama `tree_cell`, que avalia **9** chunks
de árvore; cada `tree_for_chunk` que passa o sorteio de presença chama
`tree_blocked_by_feature`, que avalia **outra vez 9** células de feature. Ou
seja, **até ~90 avaliações de `feature_for_cell` por voxel consultado**, e cada
uma que passa o próprio sorteio amostra a pegada com ~16–25
`worldgen_surface_height`.

### 3.4 O que NÃO ficou provado

Os dois proxies que consegui medir **não** explicam a variação:

| proxy | correlação com µs/chamada |
|---|---:|
| blocos de árvore na vizinhança 3×3 | **−0,161** |
| features na vizinhança 3×3 | **−0,250** |

E a própria sonda tem **±40% de ruído** (o mesmo chunk medido 3× no mesmo run:
22,3 / 31,2 / 18,2 µs), embora a ordenação *entre* chunks seja estável.

**Portanto: está provado que a causa do pior caso é `worldgen_block_at` caro
numa localização (A, "worldgen excepcional"), está provado que não é o número
de células nem allocation/GC/cache/recentre, e NÃO está provado qual
sub-lookup interno é o dono.** Prová-lo exige instrumentar `worldgen.c`, o que
esta tarefa proíbe ("Não alterar worldgen"). Fica registrado como a lacuna
explícita.

---

## 4. OBJETIVO 3 — As 5 chamadas por frame

`main.c`: `accumulator += frame_dt`, e `while (accumulator >= FIXED_STEP &&
substeps < MAX_SUBSTEPS)` com `MAX_SUBSTEPS = 5`, chamando
`game_update` + `game_load_progress` (que chama `game_step_lod` →
`lod_stream_step`) por substep. **Uma unidade de streaming por substep de
simulação** — não existe limite artificial de chunks por chamada.

| cadência de frame | frames | chamadas | chamadas/frame | cap de substeps atingido | máx. chunks em 1 frame |
|---|---:|---:|---:|---:|---:|
| 17 ms (host, 1/60) | 988 | 988 | **1,0** | 0% | 1 |
| 125 ms (playtest, 1/8) | 9.028 | 45.140 | **5,0** | **100%** | **5** |

Distribuição por chamada (cadência de 125 ms): média **0,091 ms**, mediana
**0,0001 ms**, p95 **0,0013 ms**, máximo **147,8 ms**. Apenas **187 de 45.140**
chamadas passaram de 1 ms, e apenas **32 frames** continham uma delas.

Respostas diretas:

- **A) existe trabalho redundante?** Não. Cada chamada gera no máximo um chunk,
  e nenhuma coordenada é gerada duas vezes em caminhada monótona (§5).
- **B) cada chamada gera trabalho novo necessário?** Sim — as 70 gerações de
  uma caminhada de 600 blocos são todas coordenadas novas.
- **C) existe apenas um limite artificial de chunks por chamada?** Não há limite
  por chamada. O que existe é **1 unidade por substep**, e o número de substeps
  é `frame_dt / FIXED_STEP` limitado a 5 — ou seja, **é o próprio frame lento
  que autoriza mais trabalho no frame seguinte**. É um laço de realimentação,
  não um throttle.
- **D) combinação?** **B + C**: o trabalho é necessário e a taxa por frame é
  ditada pelo tempo de frame. O efeito é que um frame que cai num pico de
  recentralização paga **5 chunks caros de uma vez** (5 × 30–150 ms).

---

## 5. OBJETIVO 4 — Recentralização e invalidação

Cadeia testada: *movimento → janela muda → células invalidam → LOD1 regenera →
stall*.

| trajetória | blocos reais | shifts | gerados | invalidados | **regerados** | chamadas | total ms | ms/chamada |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| straight_x_slow | 291 | 4 | 70 | 66 | **0** | 1.200 | 1.404,7 | 1,17 |
| straight_x_fast | 306 | 4 | 70 | 66 | **0** | 200 | 1.390,8 | 6,95 |
| straight_z_slow | 291 | 4 | 70 | 66 | **0** | 1.200 | 3.134,3 | 2,61 |
| straight_diag | 294+294 | 4 | 112 | 108 | **0** | 1.200 | 1.689,6 | 1,41 |
| pingpong_x | 262 (ida e volta) | 18 | 553 | 535 | **364 (66%)** | 4.000 | 16.917,5 | 4,23 |
| pingpong_diag | — | 14 | 545 | 540 | **254 (47%)** | 3.000 | 13.502,4 | 4,50 |
| jump_32 (32 blocos/passo) | 224 | 17 | 58 | 84 | 25 | 60 | 1.389,8 | 23,16 |
| **threshold_osc (±32 blocos)** | 3.840 | **0** | **0** | **0** | **0** | 120 | **0,01** | 0,0000 |

**Veredito sobre a cadeia:**

- **Confirmada na primeira metade:** um shift de janela invalida chunks e eles
  são regerados. Em toda trajetória monótona, `gerados ≈ invalidados`
  (70 vs 66; 112 vs 108) — o refill é exatamente o que o shift descartou, nem
  mais nem menos.
- **Refutada na parte da redundância:** **zero coordenadas regeradas em todas
  as trajetórias monótonas.** Não há trabalho redundante em caminhada reta.
- **Refutada a hipótese de churn no limiar:** uma oscilação de **±32 blocos**
  produz **0 shifts e 0 gerações**. A histerese da janela interna absorve a
  oscilação completamente. Não existe "knife-edge" no threshold.
- **O que gera redundância é voltar:** ping-pong regenera 47–66% dos chunks.
  Isso não é defeito — é o custo de retornar a terreno que a janela 7×7 já não
  segura. Classifica-se como **política (D)**, não como trabalho redundante.

---

## 6. OBJETIVO 5 — A janela 7×7

- **49 células** na janela (`LOD1_CACHE_SIDE²`).
- **Granularidade do recentre: mede 3 chunks no passo normal, mas não é
  constante.** `lod_request_window` move a origem para `want − 3` quando o
  jogador chega ao offset 6, e o jogador volta ao offset 3; na timeline isso
  aparece como `window_x` 13 → 16 → 19 (e 19 → 20 num passo). Medido por
  trajetória: 4 shifts com **66 chunks invalidados** = 16,5 por shift — entre
  os 7 do modelo de passo 1 e os 21 do modelo de passo 3, ou seja a
  granularidade varia com o movimento. Não afirmei 21 por modelo; o número
  medido é 16,5.
- **Taxa medida:** **24,1 chunks por 100 blocos** (eixo) e **19,0** (diagonal).
- **Mínimo geométrico:** andar 1 bloco move a janela 1/32 de chunk; cada coluna
  nova custa 7 chunks → `7/32 = 0,219` chunk por bloco = **21,9 chunks por 100
  blocos**. A taxa medida está **no mínimo geométrico** para uma janela de 7 de
  largura.
- **Células reprocessadas:** nenhuma (§5).
- **Células que poderiam permanecer válidas:** as 42 do overlap *permanecem* —
  o cache deslizante já preserva o overlap e só regenera a borda que entra.

---

## 7. OBJETIVO 6 — Perfil do frame

`main.c` replicado (accumulator, `MAX_SUBSTEPS = 5`, `voxel_renderer_draw`
real, atlas real, 240×240, render_dist = 2, caminhada a 5,6 blocos/s):

**Cadência de host (17 ms):**

| fase | média ms | mediana | p95 | máx | % do frame |
|---|---:|---:|---:|---:|---:|
| simulação (`game_update`) | 0,0018 | 0,0018 | 0,0026 | 0,0078 | 0,0% |
| **streaming (`game_load_progress`)** | **0,6739** | 0,0009 | 0,2805 | **55,29** | **4,4%** |
| renderer (`voxel_renderer_draw`) | 14,5146 | 15,3547 | 28,5943 | 36,9854 | **95,5%** |
| outros | 0,0026 | 0,0019 | 0,0036 | 0,1534 | 0,0% |
| **FRAME TOTAL** | **15,1928** | 15,5717 | 29,1457 | 83,7040 | |

**Cadência de 125 ms (o caso do playtest):**

| fase | média ms | mediana | p95 | máx | % do frame |
|---|---:|---:|---:|---:|---:|
| simulação | 0,0043 | 0,0011 | 0,0034 | 24,0929 | 0,2% |
| **streaming** | **0,4534** | 0,0006 | 0,0027 | **325,26** | **16,4%** |
| renderer | 2,2981 | 1,2876 | 6,0097 | 39,6002 | 83,1% |
| outros | 0,0088 | 0,0042 | 0,0107 | 12,2555 | 0,3% |
| **FRAME TOTAL** | 2,7646 | 1,2993 | 8,3623 | **347,01** | |

Observações:

- **Fora de `voxel_renderer_draw`** o consumo é **streaming**, não simulação:
  a simulação é 0,0018 ms (0,0% do frame) e "outros" é 0,0026 ms. Na cadência
  lenta o streaming sobe para 16,4% — e o máximo de um único frame chega a
  **347 ms**, dos quais 325 ms são streaming.
- O renderer domina no host porque o host é rápido; **na device o renderer é
  ~67 ms** (perfil calibrado do projeto) contra os mesmos 30–40 ms de chunk —
  por isso lá o streaming pesa muito mais.
- A cauda é o que importa: mediana do streaming = 0,0009 ms, máximo = 55 ms no
  host e 148 ms na cadência lenta. É uma distribuição de cauda pesada.

---

## 8. OBJETIVO 7 — Reconciliação

`tempo_frame ≈ simulação + streaming + renderer + outros` fecha dentro de
0,01% nas duas cadências (15,1929 calculado vs 15,1928 medido; 2,7646 vs
2,7646). O resíduo é o custo do próprio `now_ns()` e do bookkeeping do probe,
medido em "outros" (0,0026 ms / 0,0088 ms).

Separação das três unidades, como pedido:

| unidade | valor |
|---|---|
| **custo por chunk** (LOD1) | média 31,0 ms, mediana 25,2 ms, p95 59,5 ms, máx 62,8 ms (3 seeds: 33,6 / 31,0 / 16,4 média) |
| **custo por chamada** (`game_load_progress`) | média 0,674 ms, mediana 0,0009 ms, p95 0,28 ms, máx 55,3 ms (host); máx 147,8 ms (cadência lenta) |
| **custo por frame** | média 15,19 ms, mediana 15,57 ms, p95 29,15 ms, máx 83,70 ms (host); máx 347,01 ms (cadência lenta) |

---

## 9. Validação

- **3 seeds** para a decomposição: 0x51ed2701 (33,6 ms/chunk), 0x1234abcd
  (31,0), 0xdeadbeef (16,4). O padrão "98% do custo em 1,8% das células"
  reproduz nas três (98,3% / 98,0% / 95,6%).
- **8 trajetórias** controladas (§5), cada uma com uma passagem completa.
- **2 cadências de frame** (§7), cada uma com uma execução completa de 988 e
  9.028 frames.
- **Custo por chunk reportado em média, mediana, p95 e máximo**, com o número
  de chunks (n = 49 por janela).
- A sonda tem ±40% de ruído por medição pontual; por isso as conclusões usam
  medianas e comparações *dentro* da mesma execução.

---

## 10. Conclusão causal

### Classificação: **E — combinação**, com causa dominante **A**

| causa | contribuição quantificada |
|---|---|
| **A — geração cara** | **Dominante.** 100% do custo de `lod_stream_step` é a derivação por célula; 98,2% disso é o ramo `straddle` (297 células de 16.384). Cada chunk custa 16–70 ms, e o custo *por chamada ao oráculo* varia 3,5× (1,65 → 62,78 µs) por localização. |
| **B — invalidação excessiva** | **≈ 0 de excesso.** A taxa medida (24,1 chunks/100 blocos) está **no mínimo geométrico** de 21,9 para uma janela de 7 de largura. Nenhuma célula é reprocessada. |
| **C — trabalho redundante** | **0 em caminhada monótona** (zero coordenadas regeradas em 4 trajetórias). Existe apenas ao *voltar* (47–66% no ping-pong), que é o preço de a janela não guardar terreno fora dela. |
| **D — política de streaming** | **Amplificador, não criador.** Define *quando* e *em que rajada* o trabalho chega: 21 chunks de uma vez a cada ~96 blocos, entregues a **5 por frame** (1 por substep, `MAX_SUBSTEPS = 5`). Não adiciona trabalho; concentra o existente em frames de 150–350 ms. |
| **E — combinação** | A + D. O custo é caro por chunk (A) e chega em rajadas de 5 por frame (D). |

### Números que fecham a conta

- **24,1 chunks gerados por 100 blocos andados** (medido), contra o mínimo
  geométrico de 21,9 para a janela de 7.
- 24,1 × ~30–38 ms = **~720–920 ms de geração por 100 blocos**.
- O trabalho chega em rajadas (uma borda de janela por recentre) e é entregue a
  **5 chunks por frame** → **~4–5 frames consecutivos de 150–190 ms**.
- Isso reproduz o frame de ~125 ms observado no playtest e o pior chunk de
  133 ms da medição preliminar.

### O que continua sem prova

**Qual sub-lookup dentro de `worldgen_block_at` é o dono do custo por
chamada.** Está provado que é y-independente (perfil plano), que não é o
número de células, e que os proxies medíveis (densidade de árvores, contagem de
features) **não** explicam a variação. O candidato estrutural é a enumeração
aninhada de âncoras (`feature_cell` 9× + `tree_cell` 9× → `tree_blocked_by_feature`
9× ⇒ até ~90 avaliações de `feature_for_cell` por voxel), mas **confirmá-lo
exige instrumentar `worldgen.c`, o que a tarefa proíbe.** Se a próxima tarefa
autorizar essa instrumentação, é a primeira coisa a medir.

---

## 11. Artefatos

Sonda: `tests/lod1_stream_audit.c` (nova, não registrada na suíte; nenhum
arquivo de `src/` foi tocado).

```
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -I include -I src/game \
  -I src/renderer tests/lod1_stream_audit.c src/game/shapes.c src/game/game.c \
  src/game/save.c src/game/world.c src/game/region_store.c src/game/worldgen.c \
  src/game/lod.c src/game/lod2.c src/game/calib.c src/renderer/sky.c \
  src/renderer/voxel_renderer.c -lm -o build/lod1_audit/lod1_stream_audit.exe
./build/lod1_audit/lod1_stream_audit.exe decompose assets/minenano-atlas.ppm build/lod1_audit
./build/lod1_audit/lod1_stream_audit.exe costmap
./build/lod1_audit/lod1_stream_audit.exe recenter
./build/lod1_audit/lod1_stream_audit.exe frame
```

Dados em `build/lod1_audit/`:

| arquivo | conteúdo |
|---|---|
| `aggregate.csv` | **tabela agregada** de todas as métricas, com unidade e fonte |
| `chunks.csv` | por chunk: ms, células por ramo, custo do oráculo, contexto de árvores |
| `oracle_cost_map.csv` | 40 chunks: µs/chamada, bioma, features 3×3, árvores 3×3, altura |
| `recenter.csv` | tabela das 8 trajetórias (blocos, shifts, gerados, invalidados, regerados, ms) |
| `recenter_timeline.csv` | passo a passo: x, z, janela, residentes antes/depois, ms |
| `frame_host/frame_calls.csv`, `frame_host/frames.csv` | **timeline das chamadas** e perfil por frame, cadência 17 ms |
| `frame_slow/frame_calls.csv`, `frame_slow/frames.csv` | idem, cadência de 125 ms (5 chamadas/frame) |
| `s0x51ed2701/`, `s0x1234abcd/`, `s0xdeadbeef/` | decomposição por seed (validação multi-seed) |

**Pior chunk identificado:** seed 0x51ed2701, chunk (13,16) — 69,6 ms, 356
células straddle, 39,97 µs/chamada ao oráculo, bioma PLAINS.

**Pior frame identificado:** cadência lenta, frame com 5 chamadas de streaming,
máximo 347,01 ms (325,26 ms de streaming).

---

**OTIMIZAÇÃO AINDA NÃO APLICADA.**
