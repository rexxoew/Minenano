# LOD0 column skip — hipótese, prova, e decisão: **NOT PROVEN / STOP** (2026-09-27)

**Pergunta que a fase tinha de responder:** podemos transformar grandes regiões de
AR acima/abaixo da ocupação de uma coluna num salto barato e seguro, sem modificar
a imagem?

**Resposta em uma linha:** o AR existe e está exatamente onde se esperava — **99,9%
das células de ar visitadas ficam acima do topo da própria coluna** — mas o salto
que o alcançaria é um salto para um plano Y, e **não existe forma fechada bit-exata
para esse salto**: 95,5% das amostras divergem nos floats e **0,4% mudam a própria
célula de destino**. A fase para aqui, conforme a regra de parada acordada. Nenhum
protótipo foi escrito, nenhuma estrutura do world layer foi alterada.

Toda afirmação abaixo é marcada **MEDIDO** ou **NÃO ALCANÇADO**. Não há terceira
categoria.

---

## 1. Problema

O perfil de release concluiu que o trabalho restante do renderer está no volume de
traversal LOD0, e que a travessia é ~73% do quadro no aparelho (mínimo ~46%). O
cast percorre enormes quantidades de AR. O `section skip` remove seções 16³
totalmente vazias; o `conditional section-entry vertical` remove regiões verticais
comprovadamente vazias dentro de seções, decidindo **uma vez por entrada de seção**.
O candidato seguinte era um skip por coluna/altura.

## 2. World model

- `WorldChunkColumn` (`world.h:36-80`): 864x128x864 = 54x54 colunas de 16x16, 8
  seções de 16³, `blocks` 32768 B + `meta` 32768 B; 25 colunas residentes.
- Índice: `(y>>4)*4096 + (y&15)*256 + (z&15)*16 + (x&15)` (`world.c:752-755`).
- Metadado existente: `section_empty[8]`, `section_min[8]`, `section_max[8]`
  (`world.h:53,65-66`) — granularidade de seção, união sobre os 256 (x,z).
  Derivado em `update_section_empty` (`world.c:287-313`), expandido e **nunca
  encolhido** em `world_set_block` (`world.c:802-813`), nunca persistido.
- **Não existe metadado por (x,z)** e não existe heightmap.
- Ocupação = qualquer id não-ar (`world.c:293`), então água, folhas e plantas
  contam como ocupado e mantêm a faixa larga.
- Geometria real: cavernas 3D (`worldgen.c:321-329`) produzem overhangs e sólido
  acima de vazio; árvores (`393-439`); vegetação (`617-673`); estruturas
  (`949-1104`). Minério flutuante é defeito documentado
  (`WORLDGEN_INTEGRITY.md:91-118`).

## 3. Metadado escolhido — **NÃO ESCOLHIDO** (a fase parou antes)

O dono decidiu **censo antes da escolha**. O censo foi feito (abaixo), mas a F3
reprovou a execução, então a escolha entre A/B/C/D nunca chegou a ser feita. As
quatro candidatas ficam registradas com o que a fase conseguiu estabelecer sobre
elas:

| ID | Estrutura | Bytes (25 colunas) | Situação após a fase |
|---|---|---|---|
| A | `min[256]`+`max[256]` por (x,z) | 12.800 | Segura como certificado; update cabe na política existente |
| B | `max[256]` só topo | 6.400 | Segura só como "acima do topo é vazio"; **insuficiente**: 0 de 7.024.987 células estão abaixo do min |
| C | bitset 128 bits Y por (x,z) | 102.400 | Exata, mas exige clear-on-remove real (não existe hoje) |
| D | máscara 8 bits (1 por seção) | 6.400 | Redundante com `section_empty` |

## 4. Segurança do metadado — **MEDIDO** (`tests/column_metadata_safety.c`)

O que a faixa pode e não pode afirmar, por asserção exaustiva sobre sequências
determinísticas de edição:

| # | Afirmação testada | Resultado |
|---|---|---|
| 1 | Política nunca-encolhe preserva o certificado | 99.995 places, 100.005 removes, **0 violações** |
| 2 | `y <= max` **não** é ocupação | faixa [5,60] em coluna com caverna: **53 das 56 células são AR** |
| 3 | Encolher exige checagem | recuar um passo → band [10,70], 0 violações; recuar sem checar → band [10,69], **1 violação** |
| 4 | Custo de precisão de nunca encolher | faixa mantida **98,9 células** contra verdade **0,0** em 2.000 ciclos construir/minerar |

**Conclusão (é a conclusão que o dono já considerava correta):** `min/max` é seguro
apenas como **certificado de vazio FORA da faixa**, nunca como mapa de ocupação. Um
mecanismo que lesse a faixa como ocupação pararia o raio em pleno ar. E a política
nunca-encolhe, embora segura por construção, **decaí para ~99 células** depois de
minerar uma coluna — uma faixa dessa largura não prova nada. Um metadado útil
precisaria encolher, e encolher precisa de checagem.

## 5. Atualização — **NÃO ALCANÇADO**

Nenhum caminho de atualização foi implementado: não houve protótipo e
`WorldChunkColumn`/`world.c` **não foram tocados**, como exigido. O que a F2
estabeleceu sobre o desenho: place expande; remover exige ou não encolher (seguro,
mas decai) ou encolher com checagem.

## 6. Matemática — **MEDIDO, e é a razão da parada** (`tests/lod0_column_skip_math.c`)

O salto útil é para o plano `y = max(x,z)+1` — a fronteira onde o AR acaba. A
aritmética de referência é a do próprio `cast_impl` (init em `2071-2089`, passo em
`2994-3021`, cópia literal). A forma fechada é a do protótipo morto:
`t = (plano - py) * ddy`, célula por `floor`, `tx/ty/tz` reconstruídos pelo padrão
de `2574-2579`.

115.517 amostras (8 posições em escala de mundo × 12 direções, cada cruzamento de Y):

| Métrica | Valor |
|---|---|
| amostras | 115.517 |
| floats divergem | **110.289 (95,5%)** |
| **célula de destino diverge** | **481 (0,4%)** |
| pior delta de `travelled` | 24,9114017 vs 24,9114056 |

Exemplos de divergência de célula: `ref (1,6,1)` vs `closed (2,6,1)`;
`ref (2,9,1)` vs `closed (3,9,2)`; `ref (3,12,2)` vs `closed (4,12,2)`.

Uma célula de destino diferente significa **um bloco diferente inspecionado** — ou
seja, um pixel diferente. Isto não é uma questão de tolerância: é a mesma falha que
o comentário `DIVISION PROTOTYPE DISABLED` (`2718-2722`) registrou como um flip
estável de texel, agora medida independentemente e quantificada.

**Veredito: NÃO existe forma fechada bit-exata para um salto a plano Y.**

### Por que o `section skip` adotado escapa disto

Ele usa a mesma divisão pela origem e reconstrói `tx/ty/tz` por divisão
(`2526-2531`, `2574-2579`) e é byte-idêntico — mas só dispara numa seção **totalmente
vazia**. Ali não há nada para acertar, então 1 ulp em `travelled` não tem
consequência. A única forma fechada segura que existe é essa: destino numa **face de
seção**, com tudo o que se pula comprovadamente AR. E essa é exatamente a condição
que o `conditional section-entry vertical` já explora.

## 7–9. Testes sintéticos, 100+ seeds, image diff — **NÃO ALCANÇADOS**

Não houve protótipo, logo não há o que submeter aos 20 casos sintéticos, às 100+
seeds nem ao gate de 0 px. Nada disto foi executado.

## 10–15. Benchmark, células economizadas, custo do teste, cenas, presets, resoluções — **NÃO ALCANÇADOS**

Nenhuma medição de frame foi feita para o mecanismo, porque não há mecanismo.

## 11. Células economizadas — o pool, medido, não o ganho

O censo F1 (`tests/column_census.c`) mede o pool que existiria **se** um salto
seguro existisse. Configuração shipping: FAR, 240x240, seed `0x51ed2701`, com
`section skip`, `section-entry vertical` e `water resume` ligados — portanto o pool
é o **residual** depois de todos os mecanismos já embarcados.

| Cena | ar | células | acima | abaixo | na faixa | certificado |
|---|---:|---:|---:|---:|---:|---:|
| down | 662.212 | 726.303 | 662.212 | 0 | 0 | 100,0% |
| sky | 499.052 | 499.052 | 499.052 | 0 | 0 | 100,0% |
| flat | 1.076.179 | 1.124.610 | 1.072.012 | 0 | 4.167 | 99,6% |
| low | 622.760 | 656.198 | 622.760 | 0 | 0 | 100,0% |
| far | 245.285 | 245.285 | 245.285 | 0 | 0 | 100,0% |
| high | 392.353 | 396.821 | 392.353 | 0 | 0 | 100,0% |
| water | 362.465 | 1.483.214 | 362.465 | 0 | 0 | 100,0% |
| seam | 666.961 | 725.773 | 666.854 | 0 | 107 | 100,0% |
| region | 533.582 | 628.847 | 533.582 | 0 | 0 | 100,0% |
| worldgen | 587.020 | 632.478 | 587.020 | 0 | 0 | 100,0% |
| border | 642.340 | 669.732 | 642.008 | 0 | 332 | 99,9% |
| descending | 734.778 | 802.066 | 734.778 | 0 | 0 | 100,0% |
| **TOTAL** | **7.024.987** | **8.590.379** | **7.020.381** | **0** | **4.606** | **99,9%** |

- **Ar é 81,8% de toda a travessia LOD0** (7.024.987 de 8.590.379 células).
- **99,9% do ar visitado está acima do topo da própria coluna** (7.020.381 de
  7.024.987 classificadas). `abaixo do min` é **zero em todas as 12 cenas** — o
  walk nunca vai abaixo do bloco mais baixo de uma coluna, o que elimina a metade
  "min" da candidata B.
- Só 4.606 células (0,07%) estão **dentro** da faixa — o interior da faixa é
  praticamente irrelevante para este walk, o que é o argumento mais forte contra
  pagar 100 KiB por um bitmap exato (candidata C).
- Por direção: **descendentes 4.996.451**, nivelados 1.429, ascendentes 2.027.107.
  A assimetria prevista no plano se confirma: o grosso do pool está nos raios que
  descem, que são exatamente os que exigem o salto a plano Y — o salto que a F3
  reprovou.

## 16–17. Persistência e streaming — **NÃO ALCANÇADOS**

Nada foi persistido e o formato MNR2 não foi tocado.

## 18. ARM / QEMU — **NÃO ALCANÇADO**

Nenhuma medição ARM ou no aparelho foi feita para o mecanismo. O build ARM shipping
foi recompilado e passou (`build.ps1`, exit 0), o que prova apenas que a
instrumentação de censo não vaza para o binário de produção.

## 19. Decisão — **NOT PROVEN → STOP**

Pela regra de parada acordada com o dono:

> Se o salto não puder ser bit-exato em forma fechada → NOT PROVEN + STOP, sem
> protótipo.

A F3 mediu exatamente isso: **95,5% de divergência de float e 0,4% de divergência
da célula de destino** para o salto a plano Y, que é o único salto que alcança os
99,9% de ar que o censo encontrou. Não houve segunda técnica, não houve protótipo,
e `src/game/world.h` e `src/game/world.c` **não foram alterados**.

A fase responde à pergunta final assim:

> **Não.** O AR está lá e está medido, mas transformá-lo num salto barato exige um
> destino de plano Y, e nenhuma forma fechada reproduz o estado do DDA bit a bit
> para esse destino. A única forma fechada segura que existe — destino numa face de
> seção com tudo o que se pula comprovadamente AR — é a que o mecanismo
> `section-entry` já usa.

## 20. Regressão

**Superfície da mudança.** A edição toca `voxel_renderer.h` (um `typedef` e um setter,
sob `MINENANO_TESTING`) e `voxel_renderer.c` (o hook, o setter, e a chamada dentro do
bloco de contadores que já existe). Nenhuma estrutura, nenhum caminho de decisão e
nenhum valor do caminho shipping muda. O que precisa ser revalidado é todo binário que
compila `voxel_renderer.c` com `MINENANO_TESTING`.

| Verificação | Resultado |
|---|---|
| `build.ps1` (ARMv7 static, **sem** `MINENANO_TESTING`) | **exit 0** — rodado antes e depois da restauração do hook |
| `test_lod_complete` | exit 0 |
| `test_lod_transition` | exit 0 |
| `test_renderer` | exit 0 |
| `test_lod_post_fog_cap` (12 cenas) | exit 0 |
| `section_entry_ab` (gate de 0 px do skip adotado) | exit 0, **todas as cenas `identical`** |
| `sky_probe` | **exit 6** — ver abaixo |
| `tests/column_census.c` | build limpo, exit 0, roda depois da restauração |
| `tests/column_metadata_safety.c` | build limpo, exit 0 |
| `tests/lod0_column_skip_math.c` | build limpo; exit 1 **por desenho** (o veredito dele é "não existe forma fechada") |

**`sky_probe` falha, e é pré-existente.** A asserção é `worst_inconsistent == 0`
(`sky_probe.c:559-561`): 1 pixel discorda de um re-cast do mesmo raio. Provado por A/B,
não por argumento: com a chamada do hook **removida** da fonte e o binário reconstruído,
a falha é **idêntica** — mesma linha, mesma contagem de 1 pixel, exit 6; com o hook
presente, idem. O próprio repositório já registra a dívida em
`docs/LOD1_PERFORMANCE.md` §10.6: um pixel que difere no caminho occupancy-skip/LOD1,
determinístico, "presente com o cap OFF; fora de escopo nesta fase". **Não é causado
por esta fase e não foi corrigido por ela.**

**A suíte completa (`tests/run.ps1`) não foi concluída.** Foi executada e cancelada por
duração (passou de 12 min). A parte que rodou estava verde — atlas, `test_shapes`,
`test_mobs`, `test_game`, `test_world`, `test_light`, `test_cave_light`,
`test_region_store`, `test_persistence`, `test_worldgen`, `test_lod*`,
`test_worldgen_integrity`, `test_floating_structures`, `test_streaming_order`,
`test_lod_temporal` — e os testes ligados ao renderer, que são os únicos que a edição
pode afetar, foram cobertos pela verificação direcionada acima. **Isto fica registrado
como pendência, não como aprovação:** falta um `run.ps1` completo antes de qualquer
release.

## 21. Próximo gargalo

O censo deixou um número que sobrevive à decisão e que vale para qualquer trabalho
futuro: **81,8% das células que o walk LOD0 visita são AR, e 99,9% desse ar está
acima do topo da coluna**. A travessia é ~73% do quadro no aparelho. Então o teto
teórico de qualquer mecanismo que consiga pular esse ar é enorme — e o que bloqueia
não é encontrá-lo, é **executá-lo sem mudar a imagem**.

Isso desloca a próxima pergunta de "que estrutura de dados" para "que execução":

1. **Estágios de quadro diferenciais** (o que o gate do LOD1 já pede e ainda está
   aberto): medir o quadro com shading forçado off, com texturas off, em resolução
   menor, na pose do próprio aparelho. É o que transforma a atribuição de ~73% de
   uma estimativa por modelo numa medição.
2. **Um salto NÃO bit-exato, atrás do gate de imagem.** A fase provou que o caminho
   bit-exato não existe para plano Y. O que não foi testado — e é a única porta que
   resta para este pool — é aceitar a divergência de 1 ulp e provar 0 px por
   medição, como o `section skip` faz para a sua própria divergência de grazing.
   Isso muda o contrato: deixa de ser "bit-exato por construção" e passa a ser
   "0 px medido em 12 cenas". É uma decisão de produto, não técnica.
3. **Resolução**, que continua sendo a alavanca direta e já medida (~33 ms em
   176x176, ~27 ms em 160x160, contra 67 ms hoje).

## Arquivos

**Modificados (instrumentação, test-only):**
- `src/renderer/voxel_renderer.h` — `VoxelCellCensusFn` + setter, sob `MINENANO_TESTING`.
- `src/renderer/voxel_renderer.c` — o hook, o setter, e a chamada no bloco de
  classificação de material já existente.

**Criados (harnesses, manuais — como `section_entry_ab.c` e `pose_sweep.c`):**
- `tests/column_census.c` — o censo F1.
- `tests/column_metadata_safety.c` — as asserções F2.
- `tests/lod0_column_skip_math.c` — a porta matemática F3.

**NÃO modificados:** `src/game/world.h`, `src/game/world.c`, `src/game/worldgen.c`,
`src/renderer/voxel_renderer.c` (caminho shipping), formato MNR2, e qualquer um dos
mecanismos existentes (section skip, section-entry, water resume, post-fog cap,
frame-column cache, LOD1).
