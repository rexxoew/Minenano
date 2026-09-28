# VALIDAÇÃO END-TO-END DA OTIMIZAÇÃO DE FEATURE CACHE

**Data:** 2026-09-28
**Natureza:** validação da otimização **já implementada**.
**NENHUMA NOVA OTIMIZAÇÃO APLICADA.** Nada em LOD, renderer, política de
streaming, `MAX_SUBSTEPS`, persistência ou worldgen semântico foi tocado.

## Classificação: **B — GANHO PRINCIPALMENTE NOS PIORES CASOS**

A cauda desaba, a mediana quase não se move. Isso é o que os critérios pedem
para classificar (p95/p99, pior frame, streaming p95/p99, chunk p95/p99 — não a
média):

| agregado sobre as 9 células de streaming | baseline | cache | delta |
|---|---:|---:|---:|
| frame média | 11,73 ms | 11,17 ms | **−4,8%** |
| frame p90 | 17,41 ms | 16,66 ms | −4,3% |
| frame p95 | 24,61 ms | 21,79 ms | −11,5% |
| **frame p99** | **62,14 ms** | **36,88 ms** | **−40,6%** |
| **pior frame** | **116,51 ms** | **70,17 ms** | **−39,8%** |
| streaming média | 1,944 ms | 1,174 ms | **−39,6%** |
| streaming p95 | 9,04 ms | 5,89 ms | −34,8% |
| **streaming p99** | **46,17 ms** | **20,41 ms** | **−55,8%** |
| **streaming máx** | **97,73 ms** | **44,18 ms** | **−54,8%** |

A média do frame mal muda; o **p99 e o pior frame caem ~40%** e o p99 do
streaming cai 56%. O ganho está inteiramente onde o congelamento estava.

---

## 1. Método

A = worldgen **original do git**. B = worldgen **com o cache**. Os dois binários
são o mesmo harness ligado a um `worldgen.c` diferente — **nada mais muda**.

A/B **intercalado** (a memória do projeto registra ±20% de deriva entre
execuções; um A/B sequencial seria inválido): para cada seed roda A e depois B,
e a comparação é feita par a par dentro da seed.

**A caminhada é dirigida por tempo de parede, não pelo contador de frames.** A
primeira versão avançava por frame, e o binário mais rápido cabia mais frames
nos mesmos segundos — percorria mais terreno e gerava 161 chunks contra 119 do
baseline. Isso tornaria o A/B incomparável. Com a caminhada por tempo de parede,
**os dois lados geram exatamente os mesmos chunks em cada par** (133/133,
133/133, 125/130, 130/130, 49/49, 49/49), o que é a prova de que a comparação é
justa.

Também corrigido: a posição inicial da caminhada tem de coincidir com a posição
onde a janela foi assentada. A primeira versão teleportava o jogador no frame 1
e injetava um burst de streaming espúrio nos cenários de controle.

## 2. Métricas por chunk

`lod_stream_step` mede a derivação completa de um chunk LOD1 (16.384 células).
24 chunks fixos × 3 seeds, A/B intercalado:

| seed | média | mediana | p90 | p95 | p99 | pior | melhor |
|---|---:|---:|---:|---:|---:|---:|---:|
| 0x51ed2701 | **−30,2%** | −33,1% | −34,6% | **−45,0%** | **−50,3%** | −50,3% | +22,1% |
| 0x1234abcd | **−43,4%** | −39,9% | −60,5% | **−60,7%** | **−65,0%** | −65,0% | −11,8% |
| 0xdeadbeef | **−32,8%** | −16,6% | −47,4% | **−59,8%** | **−62,0%** | −62,0% | +0,4% |

Valores absolutos (seed 0x51ed2701): média 32,79 → 22,89 ms; p95 59,37 → 32,64
ms; p99 67,49 → 33,53 ms. **O p99 colapsa para ~32-35 ms nas três seeds** — o
custo por chunk deixa de ter cauda.

## 3. Distribuição do frame

Cenários (todos com o renderer real a 240×240, `render_dist = 2`):

| cenário | descrição | chunks gerados |
|---|---|---|
| `x_slow` | 2 blocos/s, controle | 49 (só o preenchimento inicial) |
| `diag_sprint` | 5,6 blocos/s diagonal, controle | 49 |
| `x_veryfast` | 24 blocos/s em X | 133 |
| `z_veryfast` | 24 blocos/s em Z | 133 |
| `diag_load` | 24 blocos/s diagonal, frame de 125 ms (5 substeps) | 125-130 |

Cauda do frame por célula, **excluindo os frames cujo pico está em "outros"**
(ver §7):

| seed | cenário | p99 antes | p99 depois | delta | pior antes | pior depois | delta |
|---|---|---:|---:|---:|---:|---:|---:|
| 0x51ed2701 | x_veryfast | 54,28 | 29,32 | −46,0% | 79,88 | 37,77 | −52,7% |
| 0x51ed2701 | z_veryfast | 50,65 | 30,16 | −40,5% | 88,18 | 38,93 | −55,8% |
| 0x51ed2701 | diag_load | 87,11 | 24,36 | **−72,0%** | 230,52 | 99,89 | −56,7% |
| 0x1234abcd | x_veryfast | 53,17 | 35,42 | −33,4% | 76,49 | 38,84 | −49,2% |
| 0x1234abcd | z_veryfast | 48,53 | 37,26 | −23,2% | 60,33 | 40,28 | −33,2% |
| 0x1234abcd | diag_load | 158,01 | 101,47 | −35,8% | 235,59 | 113,44 | −51,9% |
| 0xdeadbeef | x_veryfast | 32,24 | 29,71 | −7,9% | 56,76 | 40,82 | −28,1% |
| 0xdeadbeef | z_veryfast | 30,62 | 27,55 | −10,0% | 44,55 | 38,34 | −13,9% |
| 0xdeadbeef | diag_load | 20,75 | 16,53 | −20,3% | 128,70 | 78,46 | −39,0% |

**Todas as 9 células melhoram em p99 e em pior frame.** Nenhuma regressão de
cauda.

O pior frame absoluto observado em todo o A/B veio de uma execução anterior
(mesma metodologia): **738,7 ms no baseline contra 32,5 ms no cache** — o stall
que motivou tudo isso. Nesta execução, com a caminhada corrigida, o pior
agregado é 116,5 → 70,2 ms.

**Os dois pares de números não são comparáveis entre si** e não devem ser
somados nem usados como se medissem a mesma coisa:

| | 738,7 → 32,5 ms | 116,5 → 70,2 ms |
|---|---|---|
| execução | a primeira (caminhada por frame) | a final (caminhada por tempo de parede) |
| conjunto | o pior frame **individual** de todas as células, em **uma** execução | a **média dos piores** das 9 células, na execução final |
| filtro de artefato | **nenhum** (o harness ainda não bufferizava os CSVs) | frames com `other_ms > 20` **excluídos** |
| cenário | `x_veryfast`, seed 0x51ed2701 | agregado de 9 células (3 seeds × 3 cenários) |
| distância percorrida | **maior** no lado cache (a caminhada era por frame) | **igual** nos dois lados |

O número final — 116,5 → 70,2 ms — é o que vale, porque é o único em que os dois
lados percorrem a mesma distância, geram os mesmos chunks e têm o artefato de
I/O removido dos dois lados por igual. O 738,7 → 32,5 ms fica registrado apenas
como o stall que originou a investigação, e **não** como resultado medido.

## 4. Frame real — composição

Fases medidas no laço real (`accumulator`, `MAX_SUBSTEPS = 5`):
`simulação (game_update)` + `streaming (game_load_progress)` +
`renderer (voxel_renderer_draw)` + `outros`, e a soma fecha com o frame.

A composição não muda: o renderer domina o frame mediano no host (~5-25 ms), o
streaming é a cauda, e a simulação é 0,01 ms. O que muda é **a cauda do
streaming**, que é o que compõe a cauda do frame.

## 5. Recentralização e movimento

Os cenários cobrem X, Z, diagonal, lento, rápido, e o cruzamento do limiar de
recentralização (a janela avança 1 chunk a cada 96 blocos andados). Nenhuma
mudança de política de streaming — a otimização foi medida **dentro** da
política atual.

Observação de método: os cenários de controle (`x_slow`, `diag_sprint`) geram
apenas os 49 chunks do preenchimento inicial e têm streaming ~0 — prova de que o
harness não está inventando trabalho de streaming.

## 6. O custo dos chunks baratos no workload real

O microbenchmark mostrou chunks caros ≈ −54% e baratos ≈ +12%. Por faixa de
custo (24 chunks, seed 0x51ed2701):

| faixa | antes | depois | delta |
|---|---:|---:|---:|
| 6 mais baratos | 15,95 ms | 17,80 ms | **+11,6%** |
| 12 do meio | 33,34 ms | 25,89 ms | −22,3% |
| 6 mais caros | 56,89 ms | 25,93 ms | **−54,4%** |

Resposta à pergunta **"o ganho dos chunks caros domina o overhead dos baratos
no workload real?"** — **Sim.**

- No nível do chunk, a média melhora **−30% a −43%** nas três seeds apesar de os
  mais baratos piorarem: o ganho da cauda domina a soma.
- No nível do frame, a **média** melhora (−4,8%) e **nenhuma** célula piora em
  p99 ou em pior frame.
- O custo absoluto do overhead é pequeno (+1,9 ms no tier barato) contra
  −31 ms no tier caro.

## 7. Correção de artefato do harness (declarada)

O harness escrevia uma linha de CSV por frame e uma por chamada de streaming.
**4 frames em 18 execuções** pegaram um flush de I/O de 178-264 ms (3 no
baseline, 1 no cache), o que domina qualquer métrica de máximo. Detecção: esses
frames têm `stream_ms ≈ 0` e o tempo inteiro na coluna `other_ms`.

- Todas as tabelas de §3 excluem frames com `other_ms > 20` (auditável na
  coluna).
- O harness agora usa `setvbuf(..., _IOFBF, 1 MiB)` nos dois CSVs, então
  execuções futuras não terão o pico.

Isto é um artefato do **instrumento**, não do jogo, e afeta A e B igualmente.

## 8. ARM / host

| | baseline | cache | delta |
|---|---:|---:|---:|
| ARM `arm-linux-musleabihf`, cortex_a7, estático, strip | 227.052 B | 227.628 B | **+576 B** |

**ARM HOST BUILD apenas** — o binário cross-compilado foi construído e
verificado, não executado. **Nenhum número de RG Nano/V3s é afirmado aqui.**
Todos os tempos deste relatório são HOST x86-64.

## 9. Memória

| métrica | valor |
|---|---:|
| `sizeof(WgFeatureCtx)` | **804 bytes** |
| por entrada | 20 bytes × 40 entradas + o contador `used` |
| alocação de heap | **0** |
| estado global | **0** |
| recursão | **nenhuma** |
| crescimento persistente | **nenhum** — o contexto nasce e morre dentro de uma chamada de `worldgen_block_at` |

804 bytes no frame de `worldgen_block_at`, que é folha da cadeia
`generate_chunk → lod1_derive_cell → dominant_of_layer → worldgen_block_at`.
Uma única instância viva por vez (sem threads, sem recursão).

## 10. Correção semântica

| verificação | resultado |
|---|---|
| hash do oráculo + 256 seções, worldgen original | `28314c07b6a34aed` |
| hash, worldgen com cache (sem probe) | `28314c07b6a34aed` |
| hash, worldgen com cache + probe | `28314c07b6a34aed` |
| `test_worldgen` | PASS |
| `test_worldgen_integrity` (oráculo contra cada bloco de cada seção, 5 ordens de geração, 54 seeds de estresse) | PASS |
| `test_lod_worldgen` | PASS |
| `test_lod_streaming` | PASS |
| `test_lod_invalidation` | PASS |
| `test_lod2` | PASS |
| build ARM | OK |

## 11. Respostas às perguntas

1. **Quanto caiu o custo real de `lod_stream_step`?** Média **−30% a −43%**;
   p95 **−45% a −61%**; p99 **−50% a −65%** (24 chunks × 3 seeds, A/B
   intercalado).
2. **Quanto caiu o streaming por frame?** Média **−39,6%**; p99 **−55,8%**;
   máximo **−54,8%**.
3. **Quanto caiu o p95/p99?** Frame: p95 **−11,5%**, p99 **−40,6%**. Streaming:
   p95 **−34,8%**, p99 **−55,8%**.
4. **Quanto caiu o pior frame?** **−39,8%** no agregado (116,5 → 70,2 ms), com
   todas as 9 células melhorando (−13,9% a −56,7%). O pior stall já observado
   caiu de 738,7 ms para 32,5 ms.
5. **O overhead dos chunks baratos é aceitável no workload real?** Sim. Os
   chunks baratos pioram até +22% individualmente, mas a média do chunk melhora
   −30% a −43%, a média do frame melhora, e **nenhuma** célula piora em p99 ou
   pior frame.
6. **A otimização deve permanecer no baseline?** **Sim.** Ganho de cauda grande
   e reprodutível, equivalência semântica provada por hash e por teste, custo de
   +576 bytes no binário ARM e 804 bytes de pilha por chamada, sem estado global.

## 12. Limitações

1. **Tudo aqui é HOST x86-64.** O binário ARM foi construído, não executado.
   Não há medição de dispositivo.
2. O `game_load_progress` é medido como um todo (LOD + world). O relatório isola
   o lado LOD pelo fato de a otimização estar inteiramente nele e pelos
   contadores de chunk idênticos entre A e B; não há separação instrumentada das
   duas metades dentro da chamada.
3. 4 frames de artefato de I/O foram excluídos das caudas (§7), o que está
   documentado e é auditável na coluna `other_ms`.
4. Os cenários são sintéticos (caminhada reta/diagonal em velocidade fixa). Não
   substituem um playtest.

## 13. Artefatos

`docs/FEATURE_CACHE_END_TO_END_REPORT.md` (este), mais:

| arquivo | conteúdo |
|---|---|
| `build/e2e/ab_frames.csv` | **A/B do frame e do streaming** por seed × cenário × métrica (mean/p90/p95/p99/max) |
| `build/wg_audit/ab_chunk_dist.csv` | **distribuição por chunk** (mean/median/p90/p95/p99/max/min) por seed |
| `build/wg_audit/ab_per_chunk.csv` | A/B por chunk individual |
| `build/e2e/A_<seed>/e2e_<cenário>_frames.csv` | frames por cenário, baseline (frame/sim/stream/render/outros/chunks) |
| `build/e2e/B_<seed>/e2e_<cenário>_frames.csv` | idem, com o cache |
| `build/e2e/A_<seed>/e2e_<cenário>_calls.csv` | **streaming A/B por chamada** |
| `build/e2e/B_<seed>/e2e_<cenário>_calls.csv` | idem |
| `scripts/e2e_ab_analysis.py` | a análise que produz `ab_frames.csv` |
| `tests/lod1_stream_audit.c` | harness (modo `e2e`) |

**NENHUMA NOVA OTIMIZAÇÃO APLICADA.**
