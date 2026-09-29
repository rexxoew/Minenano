# SHADE_REST profile — o que são os ~14%

**Status: MEDIDO no host. NANO: NÃO MEDIDO. NENHUMA OTIMIZAÇÃO APLICADA.**

**Resposta em uma linha:** `shade_rest` TRUE ≈ 3–5 ms por frame
(15–25% do draw TRUE) e é dominado por **AO+resolves (~40%), textura
(~28%), tint (~22%) e core (~15%)**; por hit residente rodam **2 column
resolves + 4 probes**. É relevante, mas nenhum subcomponente sozinho
fecha os 33 ms.

## 1. Método e a correção que ele exigiu

Harness `tests/shade_overhead_profile.c`: 12 cenas x 4 fases, modos
intercalados PLAIN/STATS/DETAIL/SRC. Contadores por classe de hit +
timers amostrados 1/64 (`ns_sh_ao/tex/tint/core/haze`).
Descoberta metodológica (§8 do pedido): **a instrumentação infla os
absolutos host em 30–85%** (flat PLAIN 20,7 vs STATS 29,5; water 40,2
vs 54,4; sky 17,8 vs 30,3). Leitura de clock medida: 33 ns
(calibração); in-situ efetivo menor. Números TRUE abaixo = STATS menos
2 leituras por chamada (r=3–15 ns, banda declarada); deltas A/B
anteriores continuam válidos (intercalados, simétricos). Absolutos
host antigos passam a ser tetos, não medidas.

## 2. Classes (12 cenas, noon, 610.608 shade calls)

| classe | share | nota |
|---|---:|---|
| textured | 66,7% | UV+sample por hit |
| haze (UNLOADED) | 27,3% | sky + haze shade |
| water | 5,7% | superfície + back |
| flat | 0,2% | quase tudo é texturizado |
| near / far (24 bl) | 50 / 50% | limiar documentado |
| resident / distant | 59 / 41% | AO só no residente |
| AO calls / probes | 359.498 / 1.437.992 | **exatos 4,00/call** |
| resolves | ~970k | 610k shade + 360k AO |
| tint eval/applied/blend | 444k / 218k (49%) / 6,9k | fast path funciona |
| crack / outline | 0 / 0 | sem mira/mineração nas cenas |

## 3. Subcomponentes (detail 1/64, por call com 2 leituras inclusas)

| região | ns/call | o que cobre |
|---|---:|---|
| AO (resolve+AO+level) | 26–50 | 2º resolve só no residente |
| TEX (UV+sample+cracks) | 35–43 | só textured |
| TINT (tint block) | 30–47 | só eval |
| CORE (fog+shade+outline) | 10–29 | todo hit |
| HAZE (haze shade) | 25–48 | só abaixo do horizonte |

Totais full-frame (avg x counts): **AO ≈ 40%, TEX ≈ 28%,
TINT ≈ 22%, CORE ≈ 15%, HAZE ≈ 8%** (soma >100% pela contaminação
dos relógios — ordem robusta, valores são tetos).

## 4. Tetos (vs draw TRUE da cena, upper bounds)

- AO inteiro grátis: ≤ ~2,5 ms (flat 20,7 → ≤12%).
- Textura grátis: ≤ ~1,5 ms. Tint grátis: ≤ ~1,3 ms.
- `shade_rest` inteiro grátis: ≤ ~5 ms (~20–25%).
- Plausível (sem redesenho): fração disso — nada aqui chega perto
  dos ~13–20 ms que faltam para 33 ms no host, quanto mais no Nano.

## 5. Reproduzir

```text
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I include -I src/game -I src/renderer \
  tests/shade_overhead_profile.c tests/preview_scenes.c ... \
  -o build/shade_overhead_profile.exe
MINENANO_SAVE_DIR=build/shade-ovh-save \
  ./build/shade_overhead_profile.exe assets/minenano-atlas.ppm all 240
```

Artefatos: `build/shade_ovh_{raw,mode,class,detail,clock}.csv`.
`test_renderer` passa; shipping intocado (só contadores/timers
test-only; ARM rebuilda byte-idêntico na tarefa anterior).
