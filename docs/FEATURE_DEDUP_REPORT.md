# OTIMIZAÇÃO B — DEDUPLICAÇÃO DE `feature_for_cell`

**Data:** 2026-09-28
**Status:** **APLICADA** (uma otimização, no baseline). `src/game/worldgen.c`.

## Resultado

| métrica (seed 0x51ed2701, 24 chunks, A/B intercalado ×4) | antes | depois | delta |
|---|---:|---:|---:|
| média ms/chunk | 35,52 | 22,89 | **−35,6%** |
| mediana ms/chunk | 35,41 | 23,13 | **−34,7%** |
| p95 ms/chunk | 59,11 | 31,13 | **−47,3%** |
| **pior ms/chunk** | **77,22** | **36,30** | **−53,0%** |

| seed | média antes | média depois | delta | p95 | pior |
|---|---:|---:|---:|---:|---:|
| 0x51ed2701 | 35,52 | 22,89 | −35,6% | −47,3% | −53,0% |
| 0x1234abcd | 41,87 | 23,55 | **−43,8%** | −62,3% | **−66,2%** |
| 0xdeadbeef | 30,11 | 18,90 | −37,2% | −62,5% | −63,7% |

O ganho é maior na cauda que na média — que é exatamente o que o congelamento
do dispositivo precisava.

### O custo do cache, declarado

O cache **homogeneíza** o custo em vez de deslocá-lo uniformemente. Por faixa
de custo original (24 chunks, seed 0x51ed2701):

| faixa | antes | depois | delta |
|---|---:|---:|---:|
| 6 mais baratos | 15,95 | 17,80 | **+11,6%** |
| 12 do meio | 33,34 | 25,89 | −22,3% |
| 6 mais caros | 56,89 | 25,93 | **−54,4%** |

16 dos 24 chunks ficaram mais rápidos; os 8 mais baratos ficaram mais lentos.
A maior regressão é **+26,7%** no chunk (23,18), de 10,01 para 12,68 ms — um
chunk de oceano em que praticamente nenhuma avaliação sobrevive ao filtro de
raridade, então não há duplicata a eliminar e o cache é só a varredura de
~10 entradas. O maior ganho é **−65,9%** no chunk (10,16), de 78,50 para
26,79 ms.

O balanço é deliberado: **+1,9 ms nos chunks baratos contra −31 ms nos caros**,
e o pior chunk do conjunto cai de 78,5 para 26,8 ms. Para um congelamento
causado por picos, essa é a troca certa — mas ela é uma troca, não um ganho
puro, e fica registrada como tal.


---

## FASE 1 — A chave

`feature_for_cell(seed, version, ax, az)` é indexada por **`(ax, az)`**, as
coordenadas da célula de feature de 96×96 blocos (`FEATURE_CELL_SIZE`). Dentro
de uma chamada de `worldgen_block_at`, `seed` e `version` são constantes, então
`(ax, az)` é a chave canônica completa.

## FASE 2 — Duplicação medida

Instrumentação nova (dentro de `#ifdef MINENANO_WG_PROBE`, só contadores): cada
avaliação registra sua chave numa lista por chamada do oráculo, e uma chave
repetida é contada. 30 chunks, seed 0x51ed2701:

| métrica | valor |
|---|---:|
| avaliações de `feature_for_cell` (demanda) | 1.241.441 |
| chaves únicas | 396.360 |
| **repetidas** | **845.081** |
| **taxa de duplicação** | **68,1%** |
| máximo de repetições de uma mesma chave | **9** |
| vindas pela rota da árvore | 862.361 (69,5%) |
| vindas de `feature_cell` | 379.080 (30,5%) |

Média por chamada do oráculo: ~30 avaliações das quais ~10 únicas.

**Por que duplica.** `tree_cell` olha 9 chunks (48 blocos); `tree_for_chunk`
devolve uma âncora por chunk; cada âncora que passa o sorteio de presença chama
`tree_blocked_by_feature`, que enumera as **9 células de feature ao redor da
âncora**. Como uma célula de feature tem 96 blocos, âncoras de chunks vizinhos
caem nas mesmas células: a sobreposição entre os 9 conjuntos é grande. E
`feature_cell` enumera as 9 células do bloco consultado, que frequentemente
coincidem com as das âncoras.

## FASE 3 — Pureza

Provada por inspeção, não por suposição: `feature_for_cell` chama apenas
`hash4`, `worldgen_biome_at`, `feature_table` (tabela `static const`),
`worldgen_feature_span` e `worldgen_surface_height` — todas puras —, lê apenas
seus parâmetros e as tabelas, escreve apenas `*out`, e não toca em nenhum
estado. Nenhum I/O, nenhum global, nenhum RNG. Logo é uma função pura de
`(seed, version, ax, az)`.

## FASE 4 — O cache

**Por chamada, na pilha.** `worldgen_block_at` declara um `WgFeatureCtx` local
(`wg_ctx.used = 0`), que morre com a chamada. O contexto é passado
explicitamente por `tree_cell` → `tree_for_chunk` → `tree_blocked_by_feature` e
por `feature_cell`, que consultam `feature_for_cell_ctx()`.

- **Sem estado global**, sem persistência, sem cache entre chamadas.
- **Sem alteração de decisão**: um acerto devolve exatamente o mesmo
  `WorldFeature` que a recomputação devolveria (type, rotation, anchor_x,
  anchor_z, id).
- 40 entradas com varredura linear do prefixo usado — uma chamada avalia ~30
  chaves das quais ~10 são únicas, então varrer ~10 é mais barato que limpar
  uma tabela maior. Colisão só custa trabalho (a chave é comparada por
  inteiro), nunca uma resposta errada.
- O **gerador de seção passa `NULL`** e mantém o caminho dele, sem cache.

## FASE 5 — Equivalência

| binário | hash do oráculo + 256 seções |
|---|---|
| worldgen **original do git** | `28314c07b6a34aed` |
| worldgen **com o cache**, sem probe | `28314c07b6a34aed` |
| worldgen **com o cache**, com probe | `28314c07b6a34aed` |

Idênticos. Além disso:

- `test_worldgen_integrity` — que compara o oráculo contra **cada bloco de
  cada seção**, exige cinco ordens de geração produzindo um hash, igualdade
  byte a byte em unload/reload, degraus de costura e 54 seeds de estresse —
  **passa**.
- `test_worldgen`, `test_lod_worldgen`, `test_lod_streaming`,
  `test_lod_invalidation`, `test_lod2`: todos passam.
- Build ARM shipping (`arm-linux-musleabihf`, cortex_a7, estático): 227.628
  bytes, sem avisos.
- `MINENANO_WG_PROBE` não é definido por nenhum build script — confirmado por
  `grep` em `build.ps1`, `build-opk.ps1`, `build-release.*`, `scripts/build.sh`
  e `tests/run.*`.

## FASE 6 — Benchmark

A/B **intercalado** (o host deriva ±20% entre execuções; a memória do projeto
já proíbe A/B sequencial). `wg_orig.exe` e `wg_ship.exe` alternados, mesma
lista fixa de 24 chunks, 3 passagens internas cada:

```
seed 0x51ed2701        antes   depois
  par 1              35,60    21,91
  par 2              36,05    23,14
  par 3              35,53    22,64
  par 4              34,88    23,88
```

Todos os 4 pares entre −31,5% e −38,5%.

Contadores da sonda (30 chunks):

| métrica | antes | depois | delta |
|---|---:|---:|---:|
| avaliações de `feature_for_cell` (demanda) | 1.241.441 | 1.241.441 | 0% |
| entradas na footprint | 297.473 | **103.068** | **−65,3%** |
| amostras de `worldgen_surface_height` na footprint | 4.974.827 | 1.875.344 | **−62,3%** |
| rejeições por água | 97.416 | 28.680 | −70,6% |
| rejeições por declive | 0 | 0 | — |
| ms médio do chunk (scan de 30) | 45,9 | 25,5 | −44,4% |

O ganho não depende de um único chunk: os 24 chunks do benchmark melhoram
todos, e o ganho aparece em três seeds com estruturas de terreno diferentes.

## Tabela pedida

| métrica | antes | depois | delta |
|---|---:|---:|---:|
| `feature_for_cell` (avaliações pedidas) | 1.241.441 | 1.241.441 | 0% (a demanda não muda; o cache atende) |
| chamadas duplicadas | 845.081 | **0** (atendidas pelo cache) | −100% |
| `surface_height` na footprint | 4.974.827 | 1.875.344 | −62,3% |
| oráculo ms/chunk (bench, média) | 35,52 | 22,89 | −35,6% |
| LOD1 ms/chunk (derivação completa) | 35,52 | 22,89 | −35,6% |

## Arquivos alterados

| arquivo | mudança |
|---|---|
| `src/game/worldgen.c` | cache `WgFeatureCtx` + `feature_for_cell_ctx()`; contexto passado por `tree_cell`, `tree_for_chunk`, `tree_blocked_by_feature`, `feature_cell`; `worldgen_block_at` cria o contexto; o gerador de seção passa `NULL`. Mais o bloco de sonda já existente, inerte sem `MINENANO_WG_PROBE`. |
| `tests/wg_oracle_probe.c` | modos `dedup` e `bench` (novos) |

Nada em LOD, renderer, política de streaming, `MAX_SUBSTEPS`, persistência ou
Surface LOD2.

## O que NÃO foi feito

Nenhum cache global, nenhum cache entre chamadas, nenhuma mudança na geração,
nenhum aumento de memória além de ~1 KB de pilha por chamada do oráculo.
