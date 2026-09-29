# DDA post-column-range reprofile — onde estão os 44%

**Status: MEDIDO no host, código shipping atual. NANO: NÃO MEDIDO.
NENHUMA NOVA OTIMIZAÇÃO APLICADA — a única mudança no `src/` são
contadores test-only (near/far, inband/outband/edge, singles), sem
mudança de comportamento (`test_renderer` passa; ARM shipping rebuilda
byte-idêntico).**

**Resposta em uma linha:** das 4,2M cells restantes, **99,3% do ar
restante é outband (tails/leftovers de 1 célula e iterações-probe dos
jumps), só 0,7% é inband desconhecido**; o walk LOD0 primário é ~53% do
draw, LOD1 15%, shade-rest 14%, overhead de loop 11%. Não há pool
grande com alavanca conhecida — o próximo trabalho é baratear
inspeções, não pular mais células.

## 1. Método

Harness `tests/dda_reprofile.c`: 13 cenas x 4 fases x 9 reps, FAR 240x240
shipping (occupancy ON, colrange ON). Timers medidos: draw, ns_cast,
ns_cast_lod1, ns_shade, ns_sky, ns_water_recast. Derivados:
`walk0 = cast − lod1walk` (walk detalhado primário + recast),
`shade_rest = shade − sky − recast`. Tempo por classe de walk =
cells x walk0/cells0 por cena (**primeira ordem**, declarado).
Artefatos: `build/dda_repro_{raw,agg,class}.csv`.

## 2. Reconciliação (a soma fecha)

- Sem água: `cast + shade = draw − 3,2 ms` em **todas** as 12 cenas
  (gap = overhead do loop por pixel: setup de raio, recorrência,
  writes — ~55 ns/px, ~11–13% do frame).
- Com água: `cast + shade = draw + 13,4–16,5 ms` — o recast é contado
  nos DOIS timers (`cast_resume` tem PROF_CAST e mora na região PROF_SHADE).
  Correção aplicada: `walk0_primary = walk0 − 13,4 ms` (water),
  `recast_walk ≈ 13,4 ms`, `recast_blend ≈ 9,5 ms`.
- `near + far == cells0` em todas as linhas (consistência dos contadores).
- `edge == 0` em tudo: o certificado é legível em 100% das iterações.

## 3. Onde vai o frame (totais 13 cenas, noon, host ms)

| # | componente | ms | % draw | como |
|---|---:|---:|---:|---|
| 1 | walk LOD0 primário | ~205 | ~53 | medido−corrigido |
| 2 | walk LOD1 | 58,9 | 15 | `ns_cast_lod1` |
| 3 | shade_rest (hit+textura+AO+tint) | ~55 | 14 | derivado |
| 4 | loop overhead | ~41 | 11 | gap reconciliado |
| 5 | water recast (só water/region) | ~24 | 6 | `ns_water_recast` |
| 6 | sky | 9,8 | 2,5 | `ns_sky` (confirma SKY profile) |

Por cena o walk0 fica em 43–64% (far 43%, water 64% com recast,
down 58% com só 155k cells densas a 72 ns/cell vs far 45 ns/cell).

## 4. Classes do walk restante (noon, 13 cenas)

| classe | cells | % walk LOD0 | tempo ≈ | alavanca? |
|---|---:|---:|---:|---|
| ar outband (tails/probes) | 2.587.664 | ~83% iterações | ~170 ms tot | só barateando a inspeção |
| sólidos inspecionados | 472.550 | 15% | ~31 ms | nenhuma (hits obrigatórios) |
| água primária | 33.840 | 1% | ~2 + recast | só cena water |
| ar inband (desconhecido real) | 19.383 | 0,7% do ar | ~1,3 ms | **nenhuma — pool esgotado** |
| ar edge | 0 | 0 | 0 | — |
| colrange singles (cauda =1) | 88.280 | — | incluído acima | by design, sem churn |
| LOD1 fog waste | 765.296 | — | ~7 ms (2%) | post-fog cap já trabalha |

Near (≤24 blocos) = 2,49M (80%); far = 0,63M. O trabalho é near-field.
LOD1 = 6,42M cells (2x o LOD0!) mas só 15% do tempo (9 ns/cell).
Fase move o draw <1 ms (low ph0.75 +1,4 = jitter).

## 5. Direção (pitch da cena)

- Pra baixo (down −1,55, descending −0,55): poucas cells, caras
  (60–72 ns/cell, denso).
- Horizonte (flat/low/far/border/water −0,15–−0,02): walk0 43–64%.
- Pra cima (sky +0,75, forest +0,10): sky% alto, walk0 dominado por
  outband barato (sky 62 ns/cell sobre 284k).

## 6. Ranking (por tempo, host)

1. **Inspeções outband de 1 célula** (~44% do draw) — probes/landings
   dos jumps + caudas. Irredutíveis como inspeções; o custo fixo
   por iteração (occupancy/entry/colrange tests, cutout/shape checks,
   index rebuild) é o único redutível — e micro-aritmética já mediu
   ruído no mix antigo; **re-medir no mix novo** é o experimento aberto.
2. **Walk LOD1** (15%) — fog waste só 2%; resto é walk real de horizonte.
   Alavanca = LOD OFF (decisão de produto).
3. **shade_rest** (14%) — precisa do próprio profile (textura vs AO vs
   tint) antes de qualquer afirmação.
4. **Loop overhead** (11%) — setup por pixel; estrutural.
5. **Water recast** (6% tot, 40%+ na cena water) — cena-específico.

## 7. Fração removível dos 33,3 ms (host; Nano desconhecido)

- Teórico com mecanismo conhecido: inband + fog + sky ≈ 4,7% do draw
  → **~1,6 ms de 33 ms**. Insuficiente por uma ordem.
- Realisticamente mensurável hoje: **~0** — nenhum lever com ganho
  provado sobre o mix novo.
- Incógnitas com teto desconhecido: custo fixo por inspeção
  (re-medir), shade_rest (profilar), LOD OFF (produto), resolução
  (linear, continua a alavanca imediata: 176/AUTO + NORMAL + LOD OFF).

## 8. Reproduzir

```text
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I include -I src/game -I src/renderer \
  tests/dda_reprofile.c tests/preview_scenes.c src/game/shapes.c \
  src/game/game.c src/game/save.c src/game/world.c src/game/region_store.c \
  src/game/worldgen.c src/game/lod.c src/game/lod2.c src/game/calib.c \
  src/renderer/sky.c src/renderer/voxel_renderer.c -lm \
  -o build/dda_reprofile.exe
MINENANO_SAVE_DIR=build/dda-repro-save ./build/dda_reprofile.exe \
  assets/minenano-atlas.ppm all 240
```

DDA PÓS-COLUMN-RANGE REPROFILADO — NENHUMA NOVA OTIMIZAÇÃO APLICADA.
