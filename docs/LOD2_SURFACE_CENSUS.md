# CENSO TÉCNICO — SURFACE/HORIZON LOD2

**Data:** 2026-09-28
**Escopo:** análise/medição apenas. Nenhuma linha de `src/` foi alterada.
LOD1 permanece congelado; LOD2 volumétrico continua não adotado; nenhuma
otimização, cache, máscara, heightfield ou formato novo foi implementado.
**Pergunta:** *quanto trabalho real do renderer atual pode ser eliminado sem
perder informação visual relevante?*

**Conclusão: NÃO PROMISSOR** — ver §9. O resumo é que a única configuração em
que a representação é fiel (raios quase verticais) é justamente a que **não
usa** o estágio distante, e a configuração que domina o estágio distante
(raios quase horizontais) é onde a fidelidade é pior (~30%).

---

## 1. Reconnaissance — fontes de verdade usadas

Todo o census é medido **contra o código existente**, sem segunda
implementação do worldgen.

| Papel | Função/estrutura existente | Por que é a fonte de verdade |
|---|---|---|
| Geometria voxel real | `worldgen_block_at(seed, version, x, y, z, *out)` | Oráculo completo (terreno, cavernas, árvores, ground cover, estruturas). Função pura de `(seed, version, x, y, z)` → independente da ordem de geração. É o mesmo predicado que `worldgen_generate_section` usa. |
| Superfície do terreno | `worldgen_surface_height(seed, version, x, z)` | O `surface_y` que uma heightfield armazenaria. |
| Tipo de terreno | `worldgen_biome_at(seed, version, x, z)` | Classificação de bioma. |
| Representação distante congelada | `lod1_derive_cell(seed, version, bx, by, bz)` | A célula 2×2×2 agregada do LOD1 shipping, usada para modelar o trabalho do estágio distante. |
| Geometria do DDA | `cast_impl` / `cast_lod1_impl` em `src/renderer/voxel_renderer.c` | Células 1 bloco (LOD0) e 2 blocos (LOD1), seções de ocupação 16³, orçamento `LOD1_MAX_STEPS` = 384, cap de fog `MAX_FOG` = 1.00. |
| Orçamento da cena | `render_dist_presets[]` (`voxel_renderer.c:486`) | Preset FAR = 240 passos / 96 blocos de fog; janela residente 5×5 chunks (`WORLD_CACHE_SIDE`). |

**O que NÃO foi usado, e por quê.** Existe instrumentação per-cell no renderer
(`voxel_renderer_set_cell_census`, `LodStats`), mas ela só mede o que a
*cena residente* visita: depende do atlas, da janela de streaming e da pose
exata. O census exige 100 seeds × posições globais × direções arbitrárias, com
independência da ordem de geração — o que essa instrumentação não fornece.
Por isso o harness **re-deriva a geometria do DDA** (mesmas células, mesmas
seções, mesmo orçamento, mesmo cap de fog) e lê o oráculo puro. Consequência
declarada nas limitações (§8): os passos LOD1 são a *geometria do algoritmo*,
não os contadores da função shipping (o skip de ocupação não é modelado).

Custo das primitivas no host (medido, orienta o desenho): `worldgen_block_at`
≈ **13,4 µs/chamada**, `lod1_derive_cell` ≈ 0,91 µs, `worldgen_surface_height`
≈ 0,09 µs, `worldgen_biome_at` ≈ 0,14 µs. O oráculo é 15× mais caro que tudo
o resto, então o experimento foi desenhado para minimizar chamadas ao oráculo
(perfis de coluna só em amostra limitada; heightfield sem oráculo).

## 2. Método

1. **Censo de raios (B).** Para cada (seed, origem, direção): marcha DDA de
   1 bloco sobre o oráculo até o primeiro não-ar (cap 96 blocos = fog do FAR),
   registrando células, cruzamentos por eixo e macro-células 4×4 horizontais.
   Se o raio sai da janela 5×5 chunks sem acertar, continua em espaço LOD1
   (DDA de 2 blocos, seções 16³, orçamento 384, cap de fog) — o mesmo
   handoff do renderer.
2. **Modelo Surface/Horizon (heightfield).** O mesmo raio é lançado contra a
   **superfície do terreno** como função-degrau por coluna
   (`worldgen_surface_height`), sem oráculo. O landing é comparado com o
   landing voxel.
   - Nota de correção: o bloco de superfície em altura `h` ocupa `[h, h+1)`.
     A primeira versão testava `y <= h` e deslocava o hit em um bloco; a
     condição correta é `y < h+1`. Corrigido antes da execução final.
3. **Censo de macro-células (A).** Amostra de macro-células 4×4 (1600
   aleatórias por hash + 1593 visitadas por raios, deduplicadas e ordenadas
   para independência de ordem). Cada coluna é varrida verticalmente uma vez
   (128 sondagens) e classificada: runs sólidos, segunda superfície, ar abaixo
   do topo, objetos acima do terreno, água, bioma.
4. **Determinismo.** Sem RNG, sem relógio, sem estado global acumulado; toda a
   aleatoriedade vem de `mix64` (splitmix64) semeado por seed. O checksum é
   FNV-1a sobre o **texto exato** de cada linha do `raw.csv`.

## 3. Cobertura do experimento

- **100 seeds** distintas (`mix64(0x51ed2701 + i)`; a seed default do jogo está
  incluída na família).
- **7 origens por seed:** centro do mapa, 2 dispersas por hash, 1 representante
  de oceano, de montanha e de deserto (encontrados por varredura de bioma), e
  uma borda (8,8).
- **13 pitches × 6 yaws = 78 direções por origem** → **54.600 raios**.
  Faixas de `|ry|` cobertas: vertical (0,99), íngreme (0,80), média (0,50),
  baixa (0,20), quase horizontal (0,06 / 0,02) e horizontal (0,00), com os
  dois sinais (subindo e descendo).
- **51.088 colunas** perfiladas em **3.193 macro-células** (1.600 aleatórias +
  1.593 visitadas por raios) → 25.600 + 25.488 colunas.
- Cobertura por bioma (colunas da amostra aleatória): plains 8.679, forest
  3.546, ocean 3.401, taiga 3.440, savanna 2.223, jungle 1.384, desert 1.312,
  beach 1.154, mountains 381, swamp 80.
- **Bordas:** o mundo é finito (0..863); coordenadas negativas estão fora do
  mundo por construção, e o oráculo as rejeita com `WORLDGEN_INVALID_COORD`.
  A cobertura de borda usa origens a 8 blocos da margem (raios que saem do
  mundo) em vez de coordenadas negativas, que não existem no domínio.
- **Custo do próprio census:** 2 min 05 s, 8.895.138 chamadas ao oráculo,
  960.613 chamadas a `lod1_derive_cell`. Offline, nunca no hot path.

## 4. Métricas brutas

`raw.csv` — 54.600 linhas, 35 colunas (seed, origem, posição, direção, faixa,
landing voxel, `terr_y`, landing da heightfield, categoria de divergência,
contagem de células/macro-células, estágio LOD1, silhueta, profundidade útil).

Totais:

| métrica | valor |
|---|---|
| raios | 54.600 (21.000 subindo, 12.600 nivelados, 21.000 descendo) |
| acertos voxel | 30.618 (56,1%) |
| horizonte / miss | 23.982 (43,9%) — dominado por raios que sobem ao céu |
| acertos da heightfield do terreno | 28.088 (51,4%) |

Taxonomia de divergência (todos os raios):

| categoria | n | % |
|---|---|---|
| `same` (mesma célula e mesma altura) | 10.664 | 19,53 |
| `cell_diff` (célula diferente) | 8.723 | 15,98 |
| `above_surface` (mesma célula, acima) | 1.297 | 2,38 |
| `below_surface` (mesma célula, abaixo) | 1.197 | 2,19 |
| `water` (primeiro hit é água) | 5.002 | 9,16 |
| `vox_hit_hf_miss` (voxel acerta, heightfield não) | 3.735 | 6,84 |
| `vox_miss_hf_hit` (heightfield acerta, voxel não = boca de caverna) | 1.640 | 3,00 |
| `both_miss` | 22.342 | 40,92 |

Objetos acima do terreno no raio que acertou: **vegetação 21,69%**,
árvores 2,65%, estruturas 0,10%.

## 5. Métricas agregadas

**Macro-células** (`macrocell.csv`), amostra aleatória de 1.600 células:

| métrica | valor |
|---|---|
| superfície única OK (incluindo ground cover) | 0,06% |
| superfície única OK (só terreno, ignorando vegetação) | 1,06% |
| **precisa de um 2º corpo sólido** | **98,19%** |
| 2ª superfície "rasa" (teto ≤ 4 abaixo do topo) | 33,94% |
| ar abaixo do topo sólido | 98,19% |
| algo acima do terreno | 93,31% |
| macro-células com água | 16,00% |
| spread médio de altura (topo − base) | 1,80 blocos (máx 17) |
| gap médio até a 2ª superfície | 8,69 blocos |
| profundidade média da água | 5,17 blocos |

Por bioma (`by_biome.csv`, contagem por **coluna**):

| bioma | 2º corpo sólido | 2ª rasa | acima do terreno | água |
|---|---|---|---|---|
| plains | 94,7% | 15,3% | 30,9% | 0% |
| forest | 92,6% | 11,4% | 32,6% | 0% |
| desert | 92,5% | 21,0% | 8,7% | 0% |
| taiga | 91,7% | 17,1% | 13,7% | 0% |
| savanna | 91,4% | 15,4% | 33,9% | 0% |
| jungle | 92,1% | 16,0% | 60,3% | 0% |
| mountains | 98,2% | 24,2% | 0,0% | 0% |
| ocean | 86,7% | 18,7% | 100,0% (a água) | 100% |
| beach | 81,2% | 13,8% | 42,2% | 38,7% |

Por origem (`by_origin.csv`), compatibilidade = % dos **acertos**:

| origem | acertos | mesma célula | célula+altura | vegetação | água |
|---|---|---|---|---|---|
| mountains | 42,7% | **82,3%** | 81,3% | 3,4% | 0% |
| desert | 61,1% | 51,3% | 47,5% | 29,5% | 0,2% |
| edge | 51,1% | 40,9% | 31,4% | 26,1% | 6,3% |
| ocean | 57,6% | 40,4% | 11,6% | 4,9% | **35,1%** |
| center | 59,4% | 38,6% | 26,5% | 25,5% | 11,5% |
| scatter | 60,3% | 38,1% | 28,6% | 31,2% | 5,5% |

Montanha (relevo íngreme, quase sem vegetação) é o **melhor** caso; oceano o
pior (a água domina o primeiro hit).

## 6. Resultados por inclinação

Tabela crítica (`by_slope.csv`; percentagens de compatibilidade são sobre os
**acertos** da faixa):

| faixa `\|ry\|` | raios | acertos | mesma célula | célula+altura | vegetação | abaixo da superf. | água | macro-cél. /raio | passos LOD1 /raio | Y-share LOD1 | redução teórica de passos | **% do trabalho LOD1** |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| vertical (0,99) | 8.400 | 51,6% | **85,1%** | 54,1% | 9,4% | 0,1% | 12,6% | 2,29 | — | — | — | **0,0%** |
| íngreme (0,80) | 8.400 | 52,2% | 63,8% | 52,8% | 9,7% | 0,2% | 12,7% | 5,81 | 6,18 | 61,8% | 67,6% | **0,5%** |
| média (0,50) | 8.400 | 55,1% | 50,4% | 42,5% | 14,7% | 1,2% | 12,7% | 6,74 | 31,93 | 33,9% | 64,4% | **9,7%** |
| baixa (0,20) | 8.400 | 62,0% | 31,5% | 24,9% | 27,0% | 3,2% | 12,2% | 6,68 | 101,47 | 14,7% | 56,8% | **26,6%** |
| quase horiz. (0,06/0,02) | 16.800 | 60,2% | **29,9%** | 24,1% | 33,0% | 3,5% | 4,7% | 7,42 | 113,50 | **3,3%** | 51,5% | **59,4%** |
| horizontal (0,00) | 4.200 | 46,4% | **26,6%** | 15,4% | 28,5% | 5,2% | 0% | 9,09 | 21,36 | 0,0% | 49,2% | **3,8%** |

Divisão por direção em `by_slope_dir.csv` (18 linhas). Os números que importam:

- **Descendo**, a compatibilidade posicional cai de **87,7%** (vertical) para
  **66,1%** (íngreme), **52,6%** (média), **31,2%** (baixa), **26,5%**
  (quase horizontal) e **26,6%** (nivelado horizontal).
- **Subindo**, os raios ou acertam logo (a compatibilidade é irrelevante,
  poucos acertos) ou saem para o céu. O estágio LOD1 vive quase todo aqui:
  quase-horizontal/subindo = 1.826 raios × **165,0 passos LOD1** cada;
  baixa/subindo = 2.394 × 106,0; média/subindo = 2.931 × 31,9.
- **O Y-share do LOD1 é 61,8% na faixa íngreme e 3,3% na quase horizontal.**
  Isto é, exatamente onde o trabalho distante se concentra, remover o eixo Y
  quase não remove nada: o traversal em X/Z domina.

**O cruzamento que decide** (§9): 89,8% dos passos LOD1 estão nas faixas
baixa + quase-horizontal + horizontal, onde a compatibilidade posicional é
**26–32%**; as faixas onde a superfície é fiel (vertical + íngreme, 85% e 64%)
carregam **0,5%** do trabalho LOD1.

## 7. Casos problemáticos (`by_category.csv`, `depth_hist.csv`)

**Profundidade útil** (distância abaixo/acima da superfície do terreno até a
informação que o raio realmente precisou), 14.664 raios:

| bucket | n | % |
|---|---|---|
| 1–2 | 11.115 | 75,80 |
| 2–4 | 1.969 | 13,43 |
| 4–8 | 1.076 | 7,34 |
| 8–16 | 497 | 3,39 |
| 16–32 | 7 | 0,05 |

A distribuição é **bimodal**, e é essencial não lê-la errado:

- **1 bloco** (a maioria): é *ground cover* — tall grass, flores, cogumelos,
  que ficam em `terr_y + 1`. Não é geometria subterrânea. `cell_diff` tem
  profundidade média 1,23; `above_surface` 1,03; `vox_hit_hf_miss` 2,04.
  Uma heightfield de **silhueta** (guardando o topo da coluna) recuperaria
  essa classe — e só ela.
- **4–16 blocos** (a cauda): é geometria subterrânea de verdade.
  `below_surface` tem profundidade média **5,92**, com buckets
  1–2: 106, 2–4: 269, 4–8: 441, 8–16: 375, 16+: 6. Isso **não** é um ajuste
  raso: é uma segunda superfície ~5–10 blocos abaixo, ou nada.
- **8+ blocos**: copas de árvores (123 raios em `cell_diff`/`above_surface`/
  `vox_hit_hf_miss` com profundidade ≥ 8).

Categorização explícita dos casos que quebram `surface_y + material + flags`:

| caso | n | % dos raios | o que exigiria |
|---|---|---|---|
| vegetação acima do terreno (1 bloco) | 11.842 | 21,69 | um *top* de silhueta, não o `surface_y` |
| árvores acima do terreno | 1.447 | 2,65 | topo de coluna + material, ou geometria |
| estruturas acima do terreno | 57 | 0,10 | idem (raro) |
| água (primeiro hit) | 5.002 | 9,16 | plano de água separado + fundo (translúcido) |
| abaixo da superfície (cavernas/overhangs) | 1.197 | 2,19 | 2ª superfície a ~6 blocos |
| boca de caverna (heightfield acerta, voxel passa) | 1.640 | 3,00 | 2ª superfície / abertura |
| célula diferente (o raio passa sob a superfície) | 8.723 | 15,98 | traversal + geometria (é o caso composto) |

**Água** (métrica 5): 5.002 raios (9,16%) têm a água como primeiro hit; em
4.569 o re-cast encontra um fundo sólido a **15,60 blocos** de distância média.
Profundidade média água→terreno na amostra de colunas: 5,17 blocos. Um plano
de água simples *posiciona* a superfície corretamente, mas perde o fundo, que
é visível porque a água é translúcida (o renderer faz re-cast exatamente por
isso).

**Segunda superfície** (métrica 2): a leitura estrutural e a leitura visual
divergem, e é preciso manter as duas:

- **Estrutural:** 98,19% das macro-células (e 81–98% das colunas por bioma)
  têm ≥ 2 corpos sólidos separados por ar. Cavernas são ubíquas no gerador —
  isto sozinho condenaria a ideia, mas é um número **não acionável**.
- **Visual (alcançado por raios):** apenas **2,19%** dos raios acertam abaixo
  da superfície, + **3,00%** são bocas de caverna em que a heightfield acerta
  e o voxel passa. A amostra de macro-células *visitadas por raios* confirma
  a mesma estrutura (98,31%), mas a coluna "reached by a ray" mostra que a
  maioria dessas células não é vista por nenhum raio de teste.

## 8. Potencial de trabalho LOD1 removível (métrica 8)

> **POTENCIAL TEÓRICO ≠ GANHO REAL DE PERFORMANCE.** Nada abaixo é medição de
> performance. Nenhum timing de frame foi tomado; o renderer shipping não foi
> executado para isto.

| métrica | valor |
|---|---|
| raios que chegam ao estágio LOD1 | 12.928 (23,7% de todos) |
| passos LOD1 (células 2×2×2) | 960.613 |
| macro-células 4×4 percorridas no estágio LOD1 | 440.610 |
| parcela de passos no eixo Y | 9,5% |
| **redução teórica de passos** se um modelo de superfície substituísse a marcha 3D | **54,1%** |
| passos LOD0 (1 bloco) para comparação | 1.714.516 |

Interpretação: uma Surface LOD2 trocaria ~1 passo 3D de 2 blocos por ~1
consulta de superfície a cada 4 blocos horizontais, o que **corta cerca de
metade** dos passos do estágio distante. É um potencial real, mas:

1. Ele só existe nas faixas quase-horizontais (59,4% do trabalho LOD1 está na
   quase horizontal; 86,0% em baixa + quase horizontal).
2. Nessas mesmas faixas a compatibilidade posicional é de **26–32%** (§6).
3. Onde a superfície é fiel (vertical/íngreme), o estágio LOD1 quase não roda:
   0,0% e 0,5% do trabalho.

Ou seja, o ganho teórico e a perda de informação **coincidem** — não há faixa
de inclinação em que os dois critérios sejam satisfeitos ao mesmo tempo.
Além disso, o `Y-share` de 9,5% mostra que "eliminar o eixo Y" isoladamente
removeria muito pouco: o custo do estágio distante é X/Z, como o relatório
externo suspeitava.

## 9. Precisão / determinismo

- Sem RNG de biblioteca, sem tempo, sem estado acumulado entre raios. Todas as
  posições/direções vêm de aritmética determinística; a amostra de
  macro-células é ordenada (`qsort`) antes do subsample, para não depender da
  ordem de visita.
- **Verificação de repetibilidade executada:** duas execuções completas de 5
  seeds produziram o mesmo checksum (`f001aab02943d035`) e `raw.csv`
  **byte-idêntico** (SHA-256
  `9e3d4804b2dc9e6e3470584ae7430d462a6c599562203504b32d8683c5c3bf2f`).
- A execução de 100 seeds é reproduzível: checksum
  `75d8c4c91b7d2575` em 54.600 registros.
- Independência de ordem de geração: garantida pela pureza de
  `worldgen_block_at`/`worldgen_surface_height`/`lod1_derive_cell` — nenhum
  valor depende de qual chunk foi gerado antes.

## 10. Limitações (o que ficou sem prova)

1. **O DDA é re-derivado, não o código shipping.** As contagens de passos LOD1
   refletem a *geometria do algoritmo* (célula 2 blocos, seção 16³, orçamento
   384, cap de fog), não os contadores de `cast_lod1_impl`. O **skip de
   ocupação não é modelado**, então os passos LOD1 são um **limite superior**
   do trabalho real; a parcela removível pode ser menor (o skip já remove
   parte do céu). Isto *reforça* a conclusão, mas é uma aproximação declarada.
2. **A distribuição de raios é uma sonda, não o frame.** O leque foi desenhado
   para cobrir as faixas de `|dy|` (e sobre-amostra quase-horizontal de
   propósito). A "% do trabalho LOD1" por faixa vale **sob este leque**; a
   distribuição real do frame precisaria dos contadores do próprio renderer,
   que não foram usados. Os números **por raio** (113,5 passos para
   quase-horizontal vs 6,2 para íngreme) são independentes da amostragem.
3. **O modelo testado é a superfície do terreno.** A variante generosa — uma
   heightfield de **silhueta** (topo da coluna, incluindo vegetação) — foi
   medida só como métrica exploratória (`pct_sil_compat`: o hit coincide com o
   topo da própria coluna **e** a heightfield do terreno cai na célula certa).
   Ela **não** é uma re-simulação da travessia da silhueta, então não é um
   resultado de compatibilidade completo: é um indício. Ela melhora
   vertical/íngreme (~+10 pontos) e **não** melhora quase-horizontal (onde
   passa a ser pior que a do terreno, porque o raio raso acerta a lateral
   abaixo do topo da coluna).
4. **Segunda superfície não foi implementada nem simulada** (proibido pelo
   escopo). A métrica 2 mede a *necessidade*, não a viabilidade.
5. **Nada de performance.** Nenhum frame foi cronometrado. O "potencial" de
   §8 não é ganho.
6. Classificação de objetos por id de bloco + posição (acima do `terr_y`), sem
   usar `worldgen_features_for_chunk` para desambiguar estrutura vs terreno;
   a ambiguidade relevante (arenito de pirâmide vs arenito de deserto) não
   entra nos totais porque a classificação é posicional.
7. O mundo é finito 0..863; "coordenadas negativas" não existem no domínio e
   foram substituídas por cobertura de borda.

## 11. Critérios de triagem do relatório externo

| heurística de triagem | medido | veredito |
|---|---|---|
| > 90% de compatibilidade com a top surface seria sinal forte | 85,1% na vertical; **29,9%** na quase horizontal; 34,8% entre os acertos no total | **não atingida** em nenhuma faixa que use o LOD1 |
| second-surface < 1–2% seria favorável | 2,19% dos raios acertam abaixo da superfície (+3,00% bocas de caverna) → ~5,2% dos raios; **98,19%** das macro-células têm 2º corpo sólido (estrutural) | **ambíguo**: visualmente na borda (2,2%), estruturalmente muito acima |

Ambos os números foram tratados como heurísticas, não como prova — a conclusão
vem do cruzamento de §6.

## 12. Conclusão

**NÃO PROMISSOR** (para uma Surface/Horizon LOD2 de superfície única substituir
a marcha 3D do estágio distante).

O argumento decisivo não é "a maioria das células parece um heightfield", e
também não é "as cavernas são ubíquas". É este:

1. **O trabalho que a ideia removeria está concentrado onde ela é pior.**
   89,8% dos passos LOD1 vivem nas faixas baixa/quase-horizontal/horizontal,
   onde a compatibilidade posicional é de 26–32%. As faixas onde a superfície
   é fiel (vertical/íngreme: 85%/64%) carregam 0,5% do trabalho LOD1 — nelas o
   estágio distante praticamente não roda.
2. **"Eliminar o eixo Y" remove pouco.** O Y-share dos passos LOD1 é 9,5% no
   total e 3,3% na quase horizontal. O custo distante é X/Z, como o relatório
   externo suspeitava.
3. **A redução teórica de passos (54,1%) exige descartar o que os raios
   acertam.** Os raios que dominam o estágio distante batem em vegetação
   (21,7%), água (9,2%), árvores (2,7%) e geometria subterrânea (~5,2%) —
   exatamente as classes que `surface_y + material + flags` não representa.
4. **A profundidade útil é bimodal e hostil a um ajuste pequeno:** 1 bloco
   (ground cover, recuperável só por uma silhueta) ou 4–16 blocos (cavernas,
   que exigem uma segunda superfície, não um ajuste).

O único sinal favorável é que a cauda subterrânea é *rasa* (média 5,9 blocos;
99,5% < 16), o que — se algum dia se quiser reabrir a linha — aponta para uma
**segunda superfície rasa**, não para um LOD2 volumétrico. Isso é um follow-up
possível, não uma conclusão deste census, e não foi testado.

Nada foi implementado. LOD1 permanece congelado e shipping.

## 13. Artefatos

Harness (novo, não registrado na suíte):
`tests/lod2_surface_census.c` — liga apenas `worldgen.c` e `lod.c`.

```
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -I src/game \
  tests/lod2_surface_census.c src/game/worldgen.c src/game/lod.c -lm \
  -o build/lod2_census/lod2_surface_census.exe
./build/lod2_census/lod2_surface_census.exe build/lod2_census --seeds 100
python scripts/lod2_census_charts.py build/lod2_census
```

Dados (em `build/lod2_census/`):

| arquivo | conteúdo |
|---|---|
| `raw.csv` | 54.600 raios, 35 colunas — auditoria completa |
| `by_slope.csv` | agregado por faixa de inclinação (6 linhas) |
| `by_slope_dir.csv` | agregado por inclinação × direção (18 linhas) |
| `by_origin.csv` | agregado por cena/pose/origem (6 linhas) |
| `by_biome.csv` | agregado por bioma, por coluna (10 linhas) |
| `by_category.csv` | taxonomia de divergência (12 linhas) |
| `depth_hist.csv` | histograma de profundidade útil (8 linhas) |
| `macrocell.csv` | censo de macro-células (2 amostras) |
| `summary.txt` | o resumo impresso, com o checksum |
| `chart_*.svg` | 7 gráficos (compatibilidade, quebras, Y-share, macro-células, profundidade, categorias) |
| `verify/final1.csv`, `verify/final2.csv` | prova de repetibilidade (byte-idênticos) |
