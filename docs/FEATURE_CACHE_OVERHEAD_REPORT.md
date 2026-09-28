# AUTÓPSIA DO OVERHEAD DO FEATURE CACHE

**Data:** 2026-09-28
**Natureza:** diagnóstico. **NENHUMA NOVA OTIMIZAÇÃO APLICADA.**
Nada em worldgen semântico, ordem de geração, LOD1, renderer, streaming
policy, `MAX_SUBSTEPS` ou persistência foi tocado. O único arquivo alterado
é o harness (`tests/wg_oracle_probe.c`, modo `autopsy` novo + override
`WG_MODE` no modo `bench`); nenhum `.c` de shipping mudou.

## Respostas (as 6 perguntas da tarefa)

| # | Pergunta | Resposta |
|---|----------|----------|
| 1 | Qual é o custo fixo do cache? | **≈ +0,12 ms/chunk médio, +0,71 ms pior caso**, medido nos 6 chunks com **zero** duplicatas (único lugar onde o fixo aparece puro). Por chamada de `worldgen_block_at` (~1.300/chunk): **≤ ~0,5 µs, típico ~0,1 µs**. A criação/inicialização (`used = 0` + bump de SP para 804 B) é **1 store** — ~1 ns, comum aos 4 modos, removida por diferença. |
| 2 | Qual é o custo de hit? | **Não resolvido pelo relógio; consistente com zero.** Um hit = varredura média de ~4,8 comparações de 8 bytes + cópia de ~20 B. Limite superior honesto: **≤ ~4 ns/comparação**. A economia que o hit entrega é **0,6–1,0 µs** — 150–1000× maior que seu custo. |
| 3 | Qual é o custo de miss? | Miss = varredura sem match + **recomputação (que pagaria de qualquer jeito)** + store. Store: **consistente com zero, ≤ ~60 ns** (limite superior). Ou seja, miss ≈ custo que já existia. |
| 4 | Qual é a taxa de hits nos chunks baratos? | **8,6% / 44,9% / 39,9%** (seeds 1/2/3). Só a seed 1 tem chunks de oceano puro com ~0 reutilização; nas outras, "barato" ainda tem **4–8 mil duplicatas/chunk**. A premissa "barato = sem duplicação" só vale para oceano puro. |
| 5 | Quantas duplicações para compensar? | **< ~10³/chunk, na prática ≈ 0.** Chunks com 0 dupes: +0,12 ms. Com 932 dupes: −1,49 ms. Com ≥4 mil: −0,4 a −84 ms. O estimador global degenera (fixo ≈ 0 → divisão por ~zero), o que **é** a resposta: não há custo a compensar. |
| 6 | Existe estratégia adaptativa simples e segura? | **Desnecessária.** O fixo (≤ +0,7 ms pior caso, típico +0,1 ms) é 30–300× menor que o ganho típico (−13 a −72 ms/chunk). Qualquer gate adaptativo custaria branches no caminho quente para economizar algo já indistinguível de zero. Recomendação: **não implementar gate; manter o cache incondicional.** |

---

## 1. Método

Quatro modos do **mesmo binário** sobre os **mesmos 30 chunks** (10 baratos /
10 médios / 10 caros, classificados pelo custo baseline sem-cache), timers
desligados (só contadores — overhead de sonda idêntico nos 4 modos), 5
repetições por chunk/modo com **ordem rotacionada** (a deriva de ±35% do host
atinge todos os modos por igual e cancela nas diferenças), mediana tomada:

| modo | comportamento | isola |
|---|---|---|
| 3 = off | nem lookup nem store (baseline sem-cache dentro do build probe) | referência |
| 1 = scan | lookup sem store (nunca acerta) | custo da varredura |
| 2 = store | store sem lookup | custo da escrita |
| 0 = ship | shipping (lookup + store) | líquido |

Mais um A/B **entre binários** para o custo estrutural (o código do cache
existir, mesmo desligado): `struct_orig.exe` (worldgen do git HEAD + harness
atual, sem nenhum código de cache) vs probe em modo 3, `bench` de 24 chunks,
**7 repetições intercaladas com ordem alternada**, mediana por chunk.

Igualdade de demanda verificada por contadores: **as avaliações pedidas são
idênticas nos 4 modos em todos os 90 chunks** (coluna `evals_agree`).
Neutralidade semântica: hash `28314c07b6a34aed` idêntico nos modos 0 e 3.

## 2. Decomposição A–G

| Hipótese | Veredito |
|---|---|
| **A — inicialização do `WgFeatureCtx`** | **Descartada.** É `used = 0` (1 store) + ajuste de SP. Comum aos 4 modos → removida por diferença por construção; valor absoluto ~1 ns por chamada do oráculo. |
| **B — limpeza/reset** | **Descartada.** O reset *é* o `used = 0` (não há `memset`; entradas são escritas sob demanda no store). Mesmo custo de A. |
| **C — lookup da chave** | **≈ 0.** Soma do modo scan sobre 90 chunks: +0,07 / −1,00 / −1,22 ms (ruído em torno de zero; o agregado de 3,4 s de baseline não desloca). |
| **D — comparação de chaves** | **≈ 0.** 16,8 M de comparações nos 90 chunks sem deslocar o total; média de **4,8 comparações/lookup** (prefixo de ~10 chaves únicas, hit termina na metade). |
| **E — escrita/leitura do valor** | **≈ 0.** Soma do modo store: −1,28 / −7,72 / +0,94 ms sobre 90 chunks (ruído). `stores == unique` nas 3 seeds → **o teto de 40 slots nunca estourou** em nenhuma chamada. |
| **F — estrutura/quantidade de entradas** | Sem efeito mensurável. 40 entradas × 20 B; varredura do prefixo usado (média ~10) vence qualquer tabela com limpeza. |
| **G — outro (estrutural/binário)** | **Também ≈ 0.** `m3 − orig`: **−0,78 ± 1,22 ms/chunk** (IC 95%, n=24) — consistente com zero. O frame maior (804 B), o parâmetro `ctx` extra e os branches `if (ctx && modo)` **não aparecem** nem no agregado de 7 reps. |

## 3. Distribuições (30 chunks/seed, mediana de 5 reps, ms/chunk)

| seed | | mean | median | p90 | p95 | p99 | max |
|---|---|---|---|---|---|---|---|
| 0x51ed2701 | off (oráculo) | 39,49 | 28,09 | 80,03 | 82,17 | 91,36 | 91,36 |
| | scan_cost | +0,00 | +0,07 | +0,56 | +1,02 | +1,53 | +1,53 |
| | store_cost | −0,04 | −0,03 | +0,53 | +1,23 | +2,31 | +2,31 |
| | **net** | **−23,02** | −14,30 | −0,01 | +0,09 | +0,71 | +0,71 |
| 0x1234abcd | off | 47,87 | 33,84 | 114,11 | 114,77 | 115,05 | 115,05 |
| | scan_cost | −0,03 | +0,00 | +1,34 | +2,06 | +2,84 | +2,84 |
| | store_cost | −0,26 | −0,09 | +0,47 | +1,79 | +1,99 | +1,99 |
| | **net** | **−28,78** | −15,11 | −0,80 | −0,74 | −0,26 | −0,26 |
| 0xdeadbeef | off | 27,24 | 18,29 | 64,68 | 64,81 | 65,09 | 65,09 |
| | scan_cost | −0,04 | +0,01 | +0,23 | +0,28 | +0,37 | +0,37 |
| | store_cost | +0,03 | +0,03 | +0,42 | +0,67 | +0,77 | +0,77 |
| | **net** | **−12,71** | −3,78 | −0,76 | −0,74 | −0,60 | −0,60 |

Leitura: `scan_cost` e `store_cost` oscilam em torno de zero com amplitude de
ruído (±2–5 ms nos extremos de chunk individual); `net` é negativo em
**87/90 chunks**. Seeds 2 e 3: **30/30 melhoram** (pior chunk −0,26 / −0,60 ms).
O único `net` positivo acima de ruído é um chunk de oceano com zero dupes
(+0,71 ms) — que é exatamente a medida do item 1.

Totais (90 chunks): baseline 3.438 ms → economia líquida **−1.935 ms**
(−56%); custo bruto (scan+store) somado: **−10,2 ms, i.e. −0,3% do baseline
(ruído em torno de zero)**. Contadores (modo ship): 3.419.590 avaliações,
2.320.194 duplicatas eliminadas, 2.320.194 hits, 16,9 M comparações,
1,10 M stores.
`hits/duplicates = 1,000` nas 3 seeds. Economia por hit: **0,6–1,0 µs**.

## 4. Break-even (dados reais, sem simulação)

Buckets por duplicatas eliminadas/chunk (3 seeds agregadas na leitura):

| dupes/chunk | n | mean net |
|---|---|---|
| 0 | 6 | **+0,12 ms** (min −0,09, max +0,71) |
| 1–999 | 1 | −1,49 ms (932 dupes) |
| 1.000–9.999 | 22 | −0,4 a −1,4 ms |
| 10.000–39.999 | 31 | −6,6 a −14,3 ms |
| 40.000+ | 30 | −44 a −72 ms |

(Detalhado por seed em `overhead_breakeven_<seed>.csv`; scatter completo em
`overhead_per_chunk_<seed>.csv`.)
O cruzamento está entre 0 e ~10³ dupes; com o fixo em +0,1 ms e cada hit
valendo ~0,8 µs, a álgebra diria ~150 dupes — e os dados concordam (o menor
chunk não-zero, 932 dupes, já devolve −1,49 ms). **Na prática o cache sempre
se paga**, porque até chunks "baratos" fora de oceano puro têm milhares de
dupes (seeds 2–3: mínimo 4.374/chunk).

## 5. O que aconteceu com os "+11,6% nos baratos"

Não reproduzido — em nenhum dos dois instrumentos novos:

- **In-mode** (mesmo binário, 5 reps rotacionadas): tier barato = **−0,10 /
  −1,00 / −1,05 ms** (benefício, não overhead) nas 3 seeds.
- **Cross-binary** (orig vs modo-3, 7 reps intercaladas): **−0,78 ± 1,22
  ms/chunk**, consistente com zero.

O +11,6% (+1,85 ms em chunks de ~16 ms) veio de um A/B de **4 pares entre
dois binários** com deriva host de ±20% (±3 ms nessa escala) — ~1,2σ, i.e.
indistinguível de deriva. Somado ao bound desta autópsia (fixo ≤ +0,7 ms
pior caso, estrutural 0 ± 1,2 ms), o veredito é: **não há overhead real nos
baratos; havia ruído na medida antiga.** Nenhuma das hipóteses A–G sobrevive
como explicação porque não há efeito a explicar — além dos +0,1 ms/chunk de
oceano puro, que é o próprio item 1.

## 6. Adaptação (hipótese de pesquisa, não implementada)

Opções consideradas e por que nenhuma compensa:

- *Pular `used = 0` quando "não haverá consultas"*: impossível saber sem
  consultar; o init custa ~1 ns — o teste custaria mais.
- *Habilitar o cache só com evidência de reutilização*: exigiria detectar
  repetição, que é o próprio lookup. Recursão sem ganho.
- *Reduzir lookup (hash/sentinela)*: 4,8 comparações de inteiros ≈ ~5 ns
  contra ~800 ns economizados por hit. Trocar varredura linear por hash
  adicionaria limpeza e colisões para economizar nanos.
- *Reduzir bookkeeping (só armazenar sob condição)*: stores == unique já
  prova que nada é desperdiçado; o teto de 40 nunca estourou.

## 7. Segurança e limites

- Hash `28314c07b6a34aed` idêntico (orig git / modo 0 / modo 3).
- `evals_agree` em 90/90 chunks (demanda idêntica nos 4 modos).
- Tudo é **host x86-64**; ARM foi só buildado (`struct_orig.exe` é host).
- Limites honestos: scan/store "≈ 0" significa **abaixo da resolução**
  (~±0,2 ms/chunk no agregado, ~±1 ms no chunk individual); os upper bounds
  do §2 (4 ns/comparação, 60 ns/store, 0,5 µs/chamada) são tetos, não medidas.
- O modo `overhead` antigo do harness está **superado** por `autopsy`
  (escala de buckets errada + bloco duplicado inalcançável); mantido no
  código, sem uso.

## 8. Artefatos

| arquivo | conteúdo |
|---|---|
| `build/wg_audit/overhead_per_chunk_<seed>.csv` (×3) | por chunk: 4 modos, scan/store/net, evals/unique/dupes/hits/misses/lookups/comparisons/stores, hit rate, straddles, oracle_calls |
| `build/wg_audit/overhead_tiers_<seed>.csv` (×3) | por categoria barato/médio/caro: médias, medianas, hit rate, somas |
| `build/wg_audit/overhead_breakeven_<seed>.csv` (×3) | buckets de duplicatas → net médio |
| `build/wg_audit/autopsy_<seed>.log` (×3) | stdout completo das execuções |
| `build/wg_audit/struct/*_rep*.csv` (21) | A/B estrutural orig/m3/ship, 7 reps |
| `tests/wg_oracle_probe.c` (modo `autopsy`, override `WG_MODE` no `bench`) | instrumento (harness; shipping intacto) |

**DIAGNÓSTICO DO OVERHEAD CONCLUÍDO — NENHUMA NOVA OTIMIZAÇÃO APLICADA.**
