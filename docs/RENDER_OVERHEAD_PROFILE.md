# RENDER overhead profile — os ~11% que não eram 11%

**Status: MEDIDO no host. NANO: NÃO MEDIDO. NENHUMA OTIMIZAÇÃO APLICADA.**

**Resposta em uma linha:** o "overhead de 11%" do perfil anterior era
artefato da instrumentação; o overhead TRUE (draw − walk − shade −
present) fica em **~1–4 ms (5–15% do draw TRUE)**, composto de stores
no framebuffer, recorrência de raios e branches do loop — sem
componente dominante e sem alavanca.

## 1. A/B da instrumentação (medianas, noon)

| cena | PLAIN (TRUE) | STATS | DETAIL−STATS | SRC−STATS |
|---|---:|---:|---:|---:|
| down | 13,9 | 19,5 (+40%) | +0,4 | +0,1 |
| sky | 17,8 | 29,5 (+66%) | +0,4 | +0,3 |
| flat | 20,7 | 29,5 (+43%) | +0,3 | −0,2 |
| far | 13,9 | 25,6 (+85%) | +0,0 | −0,1 |
| water | 40,2 | 54,4 (+35%) | +1,5 | +0,6 |
| border | 24,1 | 33,4 (+39%) | +0,3 | +0,3 |

- **Contadores+relógios (STATS−PLAIN): +6–15 ms.** Dominado por
  leituras QPC (33 ns medidos em loop; ~5–15 ns efetivos in-situ) +
  ~8 incrementos/iteração no walk e ~10 por shade call.
- **Detail (1/64): +0–0,5 ms** — a amostragem é válida e barata.
- **Srcmap: ≈0** (≤0,5 ms, no ruído) — o resolve extra por hit é L1.

Consequência: todos os absolutos host publicados antes (PERFORMANCE,
SKY profile, DDA reprofile) são **tetos**, e os draws TRUE são
30–45% menores. Os deltas A/B intercalados continuam válidos.

## 2. Reconciliação TRUE (r=3–15 ns/leitura, bandas)

`draw(PLAIN) = walk + shade + present(0,05) + overhead`, com walk/shade
corrigidos só dos relógios (contadores ficam no estágio = teto):

| cena | PLAIN | walk | shade | overhead (residual) |
|---|---:|---:|---:|---:|
| down | 13,9 | 9,4–10,8 | 3,7–5,1 | −2,0–+0,7 |
| flat | 20,7 | 14,6–16,0 | 3,6–5,0 | −0,3–+2,5 |
| far | 13,9 | 9,5–10,9 | 3,4–4,8 | −1,8–+0,9 |
| water | 40,2 | ~18–20 prim. + 13,4 recast | ~6 | ≈ +2 |

Residuais negativos onde há muito LOD1/water = pares de relógio não
contados (handoffs) + contadores no walk. Lendo ao contrário, isso
**prova** contadores ≥ |residual| no walk — overhead TRUE ≈ **1–4 ms**.

## 3. Custo fixo (estimativa)

- Por raio: recorrência + setup + stores ≈ (overhead)/57600 ≈
  **20–70 ns/raio**.
- Por célula (walk): DDA + testes + probes — já no ranking DDA.
- Section/column state: `ent_valid`/OCC por transição, não por célula.
- Terminal/miss: `miss_*` pequenos (budget 0 em 12 cenas).
- Present (heap, sem fbdev): ~0,05 ms — não é o número do aparelho.

## 4. Fixo vs variável

Quase tudo escala com pixels (raios, shade calls, stores) ou com
células (walk) — **não há grande termo fixo por frame para remover**.
A implicação é a mesma do DDA: a alavanca é menos pixels, não menos
constantes.

## 5. Respostas (critério)

A) `shade_rest` TRUE ≈ 3–5 ms (15–25% do TRUE): **relevante, sim.**
B) Domina: **AO+resolves (~40%)**, depois textura, tint, core.
C) Overhead TRUE ≈ 1–4 ms, sem dominante: stores, recorrência,
   branches. SRC/provenance ≈ 0.
D) Componente com potencial: **nenhum sozinho** — tetos: AO ≤2,5 ms,
   textura ≤1,5 ms, rest ≤5 ms.
E) **Sim: a alavanca prática passa a ser resolução/preset**
   (176/AUTO + NORMAL + LOD OFF). O renderer está perto do
   estruturalmente enxuto no host.

Artefatos: mesmos CSVs do SHADE profile + este documento.
