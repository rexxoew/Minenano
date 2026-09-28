# CUSTO INTERNO DO ORÁCULO DO WORLDGEN (usado pelo LOD1)

**Data:** 2026-09-28
**Natureza:** diagnóstico. Nenhuma otimização foi aplicada, nenhuma regra de
geração foi alterada, nenhum resultado do worldgen mudou.

**Classificação: E — combinação, com C (feature) dominante e B (tree) como a
rota.** O oráculo gasta **57,1% do tempo amostrando a pegada de `feature_for_cell`**
(~25 `worldgen_surface_height` por candidato a estrutura), e **76% dessas
avaliações chegam pela via da árvore** (`tree_cell` → `tree_for_chunk` →
`tree_blocked_by_feature`). A hipótese tree/feature está **CONFIRMADA**, com
uma correção importante: `tree_cell` não é caro por si — ele é caro porque
dispara a enumeração de features.

> **DIAGNÓSTICO CONCLUÍDO — OTIMIZAÇÃO AINDA NÃO APLICADA.**

---

## 1. Reconnaissance — o caminho completo

```
lod_stream_step                     (lod.c)
  └─ generate_chunk                  (lod.c)   16.384 células
       └─ lod1_derive_cell           (lod.c)   4x worldgen_surface_height por célula
            └─ dominant_of_layer     (lod.c)   x1 ou x2, 4 blocos cada
                 └─ worldgen_block_at (worldgen.c)   <-- O ORÁCULO
```

Dentro de `worldgen_block_at`:

```
worldgen_block_at
 ├─ worldgen_surface_height      3x fbm2 (9x noise2)
 ├─ worldgen_biome_at            2x fbm2 + 1x worldgen_surface_height (mais 3x fbm2)
 ├─ column_surface_block         → snow_covered (hash3)
 ├─ column_frozen
 ├─ terrain_cell                 2x noise3 + hash3 + ore_at (5x hash3)
 ├─ tree_cell                    9x tree_for_chunk
 │    └─ tree_for_chunk          hash4 + worldgen_biome_at (+surface_height se passa)
 │         └─ tree_blocked_by_feature
 │              └─ feature_for_cell   x9
 │                   └─ amostragem da pegada: ~25x worldgen_surface_height
 ├─ plant_for_column             ground cover (+4x surface_height para cana)
 └─ feature_cell                 9x feature_for_cell
      └─ feature_for_cell        x9  (mesma amostragem de pegada)
```

## 2. Instrumentação (temporária, isolada, semanticamente neutra)

Adicionada em `src/game/worldgen.c` **inteiramente dentro de
`#ifdef MINENANO_WG_PROBE`**. Nenhum build script define o macro, então o
binário host shipping e o OPK ARM não contêm uma linha disto. O bloco apenas
conta e cronometra: não lê nem escreve estado do gerador, não muda valor,
ordem, decisão nem early-out.

Três cuidados que a medição exigiu:

- **Guarda de escopo (`wg_probe_depth`)**: só o trabalho feito **dentro de
  `worldgen_block_at`** é atribuído. Sem ela, as 4 chamadas diretas a
  `worldgen_surface_height` que a derivação LOD1 faz para cada uma das 16.384
  células cairiam no mesmo balde do oráculo, e o gerador de seção poluiria as
  contagens.
- **Relógio**: a primeira versão usava `QueryPerformanceCounter` em ~64 sítios
  por chamada do oráculo e **inflava um chunk de 48 ms para 119 ms (+147%)**.
  Trocado por TSC calibrado uma vez contra o relógio da plataforma.
- **Máscara de timing**: mesmo com TSC, cronometrar folhas chamadas 1 milhão de
  vezes por chunk custa mais que o medido. Cada passagem mede só os
  componentes cujos bits estão na máscara, e o custo do instrumento é
  reportado ao lado dos números (+3,1% na passagem de topo, +1,5% na cadeia
  aninhada, +11,5% na pegada).

**Prova de neutralidade semântica:** o harness tem um modo `neutral` que faz
hash do oráculo numa amostra grande **e** de 256 seções geradas
(`worldgen_generate_section`). Compilado com e sem o macro:

```
build/wg_audit/wg_ship.exe  neutral  ->  neutral_hash 28314c07b6a34aed
build/wg_audit/wg_probe.exe neutral  ->  neutral_hash 28314c07b6a34aed
```

Idênticos. A instrumentação não muda o mundo gerado.

## 3. Decomposição por componente

Unidade: **um chunk LOD1** (16.384 células, ~1.438 chamadas ao oráculo). Média
de 20 chunks, seed 0x51ed2701. Oráculo inteiro: **37,8 ms/chunk**.

### 3.1 Etapas de topo (dentro de `worldgen_block_at`)

| Componente | chamadas/chunk | ms/chunk | µs/chamada | % do oráculo |
|---|---:|---:|---:|---:|
| surface_height | 1.438,4 | 0,168 | 0,117 | 0,44% |
| biome | 1.438,4 | 0,264 | 0,184 | 0,70% |
| surface_block | 1.438,4 | 0,015 | 0,011 | 0,04% |
| column_frozen | 1.438,4 | 0,014 | 0,010 | 0,04% |
| terrain (caverna/minério) | 1.438,4 | 0,019 | 0,013 | 0,05% |
| **tree (`tree_cell`)** | 1.438,4 | **26,497** | 18,421 | **70,08%** |
| ground_cover | 1.438,4 | 0,032 | 0,022 | 0,08% |
| **feature (`feature_cell`)** | 1.438,4 | **9,041** | 6,285 | **23,91%** |
| **soma** | | **36,05** | | **95,4%** |

O resíduo de 4,6% é a aritmética própria do oráculo (hashes, seleção do bloco
vencedor). **`terrain_cell` — a noise de caverna e o minério — custa 0,05%.**

### 3.2 Cadeia aninhada

| Componente | chamadas/chunk | rejeitadas | ms/chunk | µs/chamada | % do oráculo |
|---|---:|---:|---:|---:|---:|
| `tree_for_chunk` | 12.945,6 | 8.625,0 | 26,98 | 2,084 | 70,3% |
| `tree_blocked_by_feature` | 4.562,9 | 0,6 | 25,58 | 5,605 | 66,6% |
| **`feature_for_cell`** | **53.810,8** | 44.478,9 | **33,42** | 0,621 | **87,0%** |
| `footprint_surface_height` | **223.729,8** | 0 | **23,73** | 0,106 | **57,1%** |

*(Os aninhados se sobrepõem aos pais; o denominador é sempre o oráculo inteiro,
medido diretamente — por isso `feature_for_cell` aparece com 87%.)*

### 3.3 Quem chama `feature_for_cell`

| origem | chamadas/chunk | fração |
|---|---:|---:|
| `feature_cell` (topo) | 1.438 × 9 = 12.942 | **24,1%** |
| `tree_blocked_by_feature` (dentro de `tree_cell`) | 4.563 × 9 = 41.067 | **75,9%** |

**Três quartos da enumeração de features chegam pela via da árvore.**

### 3.4 Contagens de folhas (só contagem — o tempo delas é instável)

| Componente | chamadas/chunk |
|---|---:|
| `hash3` | 12.370.330 |
| `noise2` | 3.092.057 |
| `fbm2` | 1.030.686 |
| `noise3` | 19,6 |
| `ore` | 8,4 |

Onde os 1,03 M de `fbm2` por chunk vivem: **65,1% na amostragem da pegada**
(223.730 × 3), **33,2% em `worldgen_biome_at`** (68.392 chamadas × 5, porque
`biome_at` chama `surface_height` internamente), 1,7% no resto. O oráculo é,
em volume de trabalho aritmético, uma máquina de `fbm2` a serviço da
enumeração de features.

## 4. Variação entre chunks — a resposta

120 chunks varridos, 60 medidos com o probe (20 baratos + 20 medianos + 20
caros), 3 seeds.

| grupo | straddles | chamadas ao oráculo | **chamadas de pegada** | ms/chunk | µs/chamada ao oráculo |
|---|---:|---:|---:|---:|---:|
| baratos | 283 | 1.139 | **21.325** | 20,6 | 18,4 |
| medianos | 288 | 1.341 | **155.182** | 61,0 | 45,5 |
| caros | 297 | 1.484 | **506.157** | 151,6 | 102,1 |

**O número de straddles é praticamente constante (283/288/297, razão 1,05×)
enquanto as chamadas de pegada variam 24× e o custo varia 7,4×.** As
correlações, por seed:

| seed | corr(ms, chamadas de pegada) | corr(ms, straddles) | faixa de straddles | faixa de pegada |
|---|---:|---:|---|---|
| 0x51ed2701 | **+0,987** | +0,423 | 274–321 | 1.144–650.945 |
| 0x1234abcd | **+0,991** | −0,025 | 276–351 | 0–986.300 |
| 0xdeadbeef | **+0,982** | −0,124 | 268–362 | 0–470.620 |

Resposta: **dois chunks com o mesmo número de straddles custam diferente
porque o número de candidatos a estrutura que passam o sorteio de raridade e
amostram a pegada depende do bioma dos 9 feature-cells ao redor e dos hashes
— não do número de células que consultam o oráculo.**

## 5. Controle por Y

Mesmas 256 colunas, seis deslocamentos a partir da superfície (µs/chamada):

| chunk | profundo (−40) | raso (−10) | perto (−3) | superfície | acima (+10) | alto (+40) |
|---|---:|---:|---:|---:|---:|---:|
| (4,4) PLAINS | 16,93 | 22,09 | 16,59 | 16,32 | 16,52 | 16,80 |
| (7,7) FOREST | 25,50 | 23,90 | 24,69 | 24,00 | 23,90 | — |
| (10,10) | 19,31 | 18,73 | 18,75 | 18,58 | 18,55 | 18,62 |
| (13,13) | 33,26 | 34,75 | 33,27 | 32,96 | 32,95 | 33,12 |
| (16,16) | 9,17 | 9,14 | 9,10 | 9,09 | 9,14 | 9,09 |

**Confirmado quantitativamente: o custo é plano em Y** (variação < 5% dentro de
um chunk, contra 3,6× entre chunks). A exceção é o ponto "raso" (−10) em alguns
chunks (22,09 vs 16,59 no PLAINS), onde a coluna ainda está em `gy < height-3`
e `terrain_cell` executa a noise de caverna — mas essa componente é 0,05% do
oráculo, então não move nada. Nenhuma componente *quebra* a planura de forma
relevante.

## 6. Autópsia do pior caso

Par escolhido pelo harness: o chunk mais caro e o mais barato com contagem de
straddles dentro de 10% dele.

| Métrica | barato (23,18) | caro (9,15) | razão |
|---|---:|---:|---:|
| straddles | 286 | 299 | **1,05×** |
| chamadas ao oráculo | 1.144 | 1.560 | 1,36× |
| **ms do chunk** | **21,06** | **181,55** | **8,62×** |
| **µs por chamada ao oráculo** | **18,41** | **116,38** | **6,32×** |
| `tree` (µs/chamada) | 3.895 | 88.472 | **22,7×** |
| `feature` (µs/chamada) | 4.260 | 16.887 | 4,0× |
| `surface_height` | 242,5 | 201,6 | 0,83× |
| `biome` | 392,9 | 327,3 | 0,83× |
| `terrain` | 23,1 | 58,8 | 2,5× |
| `ground_cover` | 23,1 | 34,7 | 1,5× |

Explicação quantitativa: as duas chamadas fazem praticamente o mesmo número de
consultas ao oráculo (1.144 vs 1.560, +36%), mas a chamada caríssima é **6,3×
mais cara por consulta**, porque o `tree_cell` dela é **22,7× mais caro** — e
`tree_cell` é caro exatamente na proporção em que ele dispara
`tree_blocked_by_feature` → `feature_for_cell` → amostragem de pegada. O chunk
barato é oceano puro (10.296 avaliações de `feature_for_cell`, todas
rejeitadas na tabela de bioma antes de amostrar); o caro está numa vizinhança
de 3×3 feature-cells com biomas que carregam estruturas.

## 7. Estabilidade

| seed | chunks medidos | ms (min..max) | corr(ms, pegada) | corr(ms, straddles) |
|---|---:|---|---:|---:|
| 0x51ed2701 | 60 | 15,8..198,1 | **+0,987** | +0,423 |
| 0x1234abcd | 60 | 20,3..277,2 | **+0,991** | −0,025 |
| 0xdeadbeef | 60 | 17,8..145,7 | **+0,982** | −0,124 |

O mecanismo reaparece nas três seeds com a mesma força. A decomposição por
componente também: `tree` 70,08% / `feature` 23,91% na seed default, com
`terrain` abaixo de 0,1% em todas.

## 8. Classificação e contribuições

| código | causa | contribuição estimada |
|---|---|---:|
| A | terrain/cave | **~1,2%** (`terrain` 0,05% + `biome` do próprio oráculo 0,70% + `surface_height` do próprio oráculo 0,44%) |
| B | tree | **~43%** — não pela geração de árvore em si, mas porque 75,9% das avaliações de `feature_for_cell` chegam por `tree_blocked_by_feature` |
| C | feature | **57,1%** — a amostragem da pegada em `feature_for_cell` (223.730 `worldgen_surface_height` por chunk, ~25 por candidato) |
| D | structure | **= C** — a pegada *é* a validação do sítio da estrutura (rejeita água e declive). Não é um custo separado. |
| E | combinação | **B + C**, com C dominante e B como rota |
| F | outra causa | nada acima de 1,2% sobrou: `ground_cover` 0,08%, `surface_block` 0,04%, `column_frozen` 0,04% |

**Resposta às perguntas de sucesso:**

- **A) que funções consomem o tempo:** `feature_for_cell` (amostragem de
  pegada) — 57,1% do oráculo; o resto da cadeia é enumeração (biome/hash) e
  contabilidade.
- **B) que funções explicam a variação entre chunks:** o número de chamadas de
  `feature_for_cell` que passam o sorteio de raridade, medido como
  `footprint_surface_height`. Correlação **+0,98 a +0,99** com o custo do
  chunk, enquanto os straddles ficam em −0,12 a +0,42.
- **C) que mecanismo explica o pior caso:** uma vizinhança de feature-cells
  cujos biomas carregam estruturas faz `tree_cell` disparar 9
  `tree_blocked_by_feature`, cada um avaliando 9 `feature_for_cell`, cada um
  amostrando ~25 alturas. O chunk caro tem `tree_cell` 22,7× mais caro com
  apenas 36% mais consultas ao oráculo.
- **D) quanto cada mecanismo contribui:** tabela acima.
- **E) a hipótese tree/feature é confirmada ou refutada?** **Confirmada**, com
  a correção de que o custo não está em gerar árvores: está na enumeração de
  features que o caminho da árvore dispara.

**Custo teórico por chamada, agora medido (não estimado):** ~19 µs no chunk
mediano, dos quais ~13 µs são `tree_cell` + `feature_cell`, e dentro deles
~11 µs são a amostragem de pegada. O exemplo do enunciado
(`feature_for_cell 51 µs / tree_cell 23 µs`) não se confirmou nessa forma: o
que existe é `tree_cell` 18,4 µs + `feature_cell` 6,3 µs por chamada, com a
pegada respondendo por 16,5 µs dentro deles.

## 9. Limitações

1. **A instrumentação continua no arquivo** (guardada por `#ifdef`, inerte para
   todo build shipping). Foi uma escolha deliberada para que os números sejam
   auditáveis; removê-la é apagar um bloco contíguo e as ~20 inserções
   `WG_*`, todas marcadas. O build ARM não a compila.
2. As passagens com máscara têm custo de instrumento de +3,1% / +1,5% / +11,5%.
   As porcentagens são relativas ao oráculo **medido naquela passagem**, não ao
   tempo de parede.
3. `fbm2`, `noise2` e `hash3` são reportados **só por contagem**: cronometrá-los
   individualmente custa mais que o medido (1 M de chamadas por chunk).
4. O `early` da sonda significa "retornou 0", o que inclui avaliações que
   **amostraram a pegada e depois rejeitaram** (água/declive). Foi o que
   esclareceu a aparente contradição "0 aprovados, 1.144 amostras" no chunk de
   oceano.
5. Medições em host x86-64. Nenhum número de RG Nano é implicado.

## 10. Artefatos

Sonda: `tests/wg_oracle_probe.c`. Instrumentação: `src/game/worldgen.c`, bloco
`MINENANO_WG_PROBE`.

```
# binário com o probe
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_WG_PROBE \
  -I src/game tests/wg_oracle_probe.c src/game/worldgen.c src/game/lod.c -lm \
  -o build/wg_audit/wg_probe.exe
# binário sem o probe (prova de neutralidade)
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra \
  -I src/game tests/wg_oracle_probe.c src/game/worldgen.c src/game/lod.c -lm \
  -o build/wg_audit/wg_ship.exe
./build/wg_audit/wg_ship.exe  neutral     # -> 28314c07b6a34aed
./build/wg_audit/wg_probe.exe neutral     # -> 28314c07b6a34aed
./build/wg_audit/wg_probe.exe component build/wg_audit
./build/wg_audit/wg_probe.exe chunks    build/wg_audit
./build/wg_audit/wg_probe.exe y         build/wg_audit
./build/wg_audit/wg_probe.exe worst     build/wg_audit
```

| arquivo | conteúdo |
|---|---|
| `build/wg_audit/component.csv` | **CSV agregado por componente**, com a passagem e o escopo |
| `build/wg_audit/per_chunk.csv` | **CSV agregado por chunk** (60 chunks: 20+20+20) com straddles, chamadas, pegada e bioma |
| `build/wg_audit/per_component_group.csv` | componentes agregados por grupo barato/mediano/caro |
| `build/wg_audit/cheap_vs_expensive.csv` | **tabela barato vs caro** por métrica e por componente |
| `build/wg_audit/s0x.../by_y.csv` | **tabela por Y** (6 deslocamentos × 6 chunks) |
| `build/wg_audit/s0x.../per_chunk.csv` | as 3 seeds, para a tabela por seed |
| `build/wg_audit/s0x.../per_component_group.csv` | idem por componente |

Não existe um "CSV bruto por chamada": 1.438 chamadas ao oráculo por chunk × 60
chunks com ~20 contadores cada seria ~1,7 M de linhas sem ganho de auditoria —
a contagem por chunk já é exata e o `component.csv` traz o agregado. Os
contadores brutos de qualquer chunk único podem ser obtidos com
`wg_probe.exe debug build/wg_audit 0x51ed2701 <cx> <cz>`.

---

**DIAGNÓSTICO CONCLUÍDO — OTIMIZAÇÃO AINDA NÃO APLICADA.**
