# LOD2 Fase 2 — early-handoff report

**Date:** 2026-09-27
**Baseline:** `docs/LOD1_FINAL_BASELINE.md` (`FROZEN`), prior art
`docs/LOD2_IMPLEMENTATION_REPORT.md` (`PROTOTYPE / NOT ADOPTED`: +8.5–13.5 ms
from re-walking the ray from the camera, 0 LOD1 cells removed).
**Status:** `early-handoff ADOPTED` as the LOD2 path (default ON; `lod2_enabled`
still OFF in shipping, so no shipping frame changes). LOD2 layer stays
`PROTOTYPE` for shipping (still net-positive cost vs OFF).

Shapes/audio/gameplay/UI untouched. No LOD1 logic touched (one integer check
added on the LOD1 haze path; OFF path identical — `test_renderer` 0 changed,
transition identical, post-fog status identical).

---

## 1. Initial state

Restart fallback: on an LOD1 cache gap, `cast_lod2_impl` re-walked from the
camera and skipped hits nearer than the giveup (`min_blocks`). Measured:
0 LOD1 removed, ~0.9–1.3M LOD2 cells, +8.5–13.5 ms host.

## 2. Ray state at giveup (Fase 1 audit)

A gap return carries only: camera origin, direction, giveup distance
(blocks convention), gap cell corner (blocks), LOD1-space entry face,
`pass_water`. Dead inside `cast_lod1_impl`: `tx/ty/tz`, `travelled`,
cell indices, view cache. No remaining-budget counter (the loop counts
iterations including jumps), no remaining fog/LOD distance (derivable).
The continuation therefore carries the live state only — origin, direction,
giveup distance, water mode — and evaluates everything else at the
continuation cell with the restart's own formulas (nothing reconstructed
from a different model).

## 3. Implementation (Fase 2-3)

`cast_lod2_early` (`voxel_renderer.c`), test-only flag
`lod2_early_handoff_enabled` (now default ON; OFF keeps restart for A/B):

- `P = O + dir·giveup`, `G = floor(P/4)`, `travelled` rewinds to the entry
  plane (giveup minus most-recently-crossed back distance, argMIN mirror
  tie-break, +inf for dead axes).
- First probe runs the restart's own test (`d + 0.001 >= giveup`).
- `tx/ty/tz` use fresh per-cell evaluation in BOTH walks (no `tx += ddx`
  accumulation anywhere in LOD2): tx is a pure function of (cell, origin,
  direction), so both walks agree bit-for-bit past the entry.
- Budget: `LOD2_MAX_STEPS` minus camera-to-giveup Manhattan distance in
  LOD2 cells (exact DDA step count), clamped ≥ 0 — conservative vs the
  restart's jump-shortened iteration count (documented).
- Same fog-cap predicate, occupancy skip, UNKNOWN→haze, border→miss.

Two real bugs were caught by the gates during the phase (fixed, both in
early-only code): an inverted argMAX (picked the oldest crossing → negative
`travelled`) and a sign error that excluded negative-direction axes from
entry-face selection.

## 4. Equivalence (Fase 4+6: `tests/lod2_early.c`)

777,600 rays (12 scenes × 6 direction variants incl. near-level ±0.01,
near-vertical ±1.4–1.5, diagonal, × SHORT/NORMAL/FAR): **0 mismatches**,
0 structural (hit/block/face/cell exact), 401 distance-only ≤ 34 ulp
(entry-estimate rounding bound; same cell/block/face), 101,164 LOD2 rays
engaged on FAR, **0 on SHORT/NORMAL** (true presets after a warmup draw —
an early methodology bug ran probes under a stale budget and was fixed).

## 5. Image diff (Fase 5: `lod2_image.c` third mode)

Restart (A) vs early (B), 12 steady scenes: **0 px, max channel delta 0,
everywhere**. LOD2 cells A→B: low 1.12M→369k, seam 1.04M→458k, sky
699k→195k, flat 920k→306k, high 963k→86k, far 917k→77k, worldgen 972k→380k,
border 1.11M→377k, water 615k→24k, descending 157k→62k, climbing 253k→108k,
region 1.15M→488k. LOD1 cells identical in all rows.

## 6. Budget (Fase 7)

Remaining-budget rule (§3) preserves semantics: SHORT/NORMAL engage 0 rays
in both modes with 0 mismatches; FAR identical hits/rays per mode
(197/22,395 both). No preset changed behavior; no new budget handed out
(the water-resume lesson respected).

## 7. Benchmark restart vs continuation (Fase 8, 64 pairs, host)

C=OFF, A=restart, B=early, round-robin, 240x240 FAR:

| Config | Frame C/A/B (ms) | LOD1 cells | LOD2 cells A→B | B−A | Hits A/B |
|---|---|---|---|---|---|
| far | 26 / 34 / 27 | 634,660 = | 916,981 → 77,263 | −7.0 | 0 / 0 |
| high | 31 / 40 / 33 | 657,904 = | 962,841 → 85,777 | −7.0 | 0 / 0 |
| water | 59 / 71 / 63 | 802,502 = | 1,348,255 → 360,771 | −8.0 | 646 / 646 |
| region | 32 / 42 / 37 | 639,481 = | 1,152,655 → 487,578 | −5.0 | 886 / 886 |

Hits/rays identical per mode (same fills). Early removes the duplicated
traversal: **3–28x fewer LOD2 cells, −5..−8 ms vs restart.**

## 8. Benchmark OFF vs continuation (Fase 9)

D−C (early net cost): far +1.0, high +2.0, water +4.0, region +5.0 ms.
LOD0/LOD1 cells equal in all three modes. Early still adds net cost and
removes 0 LOD1 work (fallback only fires past the LOD1 box) — hence the
layer stays PROTOTYPE for shipping; what it buys over OFF is horizon
extension (e.g. 136→169-block fills) for +3–15% frame.

## 9. Cells / steps (Fase 8 census)

Per §5 table; steps scale with cells (one DDA step per cell or jump).
Removed LOD1: 0 by design (unchanged from Fase 1).

## 10. Presets (Fase 7/11 results)

SHORT/NORMAL: 0 LOD2 rays in both modes (level rays capped inside the box;
only cap-exempt climbing rays could engage and none did on these poses).
FAR: full participation, identical per mode. Shipping default (OFF) needs
no preset change.

## 11. Resolutions (Fase 12 ladder, scene far, 16 pairs)

| Size | Frame C/A/B | B−A | D−C | LOD2 A→B |
|---|---|---|---|---|
| 240 | 25 / 34 / 27 | −7.0 | +2.0 | 961k → 119k |
| 176 | 14 / 18.5 / 15 | −3.5 | +1.0 | 516k → 64k |
| 160 | 11.5 / 15 / 12 | −3.0 | +0.5 | 433k → 58k |

Pattern holds at all sizes; default resolution untouched (240).

## 12. Streaming / determinism (Fase 12)

Generation untouched (traversal-only change): `test_lod2` green (3 paths
one hash `b4dabdb7`, 401,408 cells == oracle, evict/reload equal),
`test_lod2_save` green (`6b9a511f`). Cache still 7x7, no new
representation, no compression (Fase 11 respected).

## 13. Regression (Fase 13)

- `build.ps1` ARM: exit 0, 0 warnings (final code).
- Green: `lod2_early` (777k rays), `lod2_image` (12×0px A/B + both safety
  regimes), `lod2_benchmark`, `test_lod2`, `test_lod2_save`, `test_lod`,
  `test_renderer` (0 changed), `test_lod_transition` (467/0).
- `lod_post_fog_cap`: unchanged baseline status (`flat` guard,
  pre-existing/concurrency, 12/12 identical).
- Full `tests/run.ps1`: deferred to a quiet window (two agents in tree;
  `lod2_early` registered in `run.ps1`+`run.sh`).

## 14. ARM/QEMU

ARMv7 static exit 0. No emulator on host: ARM/DEVICE MEASUREMENT
UNAVAILABLE — host numbers are regression numbers only.

## 15. Decision

| Criterion | State |
|---|---|
| 0 px restart vs early | PASS (12 scenes) |
| same hit/budget semantics | PASS (777k rays, presets) |
| real traversal reduction | PASS (3–28x cells, −5..−8 ms vs restart) |
| real frame reduction vs restart | PASS |
| net win vs LOD2 OFF | FAIL (+1..+5 ms, 0 removed — fallback scope) |
| no LOD1 regression | PASS |
| no no-LOD2-scene regression | PASS (OFF identical) |
| deterministic cache/streaming | PASS |

**Early-handoff ADOPTED** (replaces restart; default ON; OFF kept for A/B).
The asked question — "continuar é melhor que reiniciar?" — answers **SIM**.
LOD2 shipping stays **NOT ADOPTED** (net cost vs OFF); the next measurable
prototype is inner-box handoff (remove LOD1 work, not just re-walk).

## 16. Next step (one phase)

Hand LOD1→LOD2 at an interior distance (not the box edge) behind the same
flag family, measure removed-vs-added, keep 0px vs current fills. No LOD3,
no cross-fade, no new metadata.

---

`LOD1: FROZEN` · `LOD2: PROTOTYPE (early path adopted, shipping OFF)`
