# LOD2 — implementation report (first functional prototype)

**Date:** 2026-09-27
**Baseline:** `docs/LOD1_FINAL_BASELINE.md` (`LOD1 STATUS = FROZEN`)
**Status:** `LOD2 STATUS = PROTOTYPE` (exists, gated, **NOT ADOPTED**)

Shapes/audio/gameplay/UI were ignored completely. No LOD1 mechanism was
altered: with LOD2 off (shipping default) every LOD1 identity check below
reads exactly as the frozen baseline.

---

## 1. LOD1 baseline (frozen, verified untouched)

- `test_renderer.c`: **189,484 detail-band px, 0 changed**, 0 band
  disagreements (baseline closure: 189,493 — the 9 px population delta is
  scene-pose drift from the other agent's uncommitted worldgen/scene work,
  0 changed either way).
- `test_lod_transition.c`: 467 extended, 0 shortened; 1,600 boundary rays
  clean — identical to baseline.
- `lod_post_fog_cap.c`: 12/12 scenes identical; `flat` anti-vacuous guard
  still fails (481k→481k, 0 stops) — same pre-existing/concurrency status
  as the baseline §4, not caused by LOD2 (OFF path adds one integer check
  on the haze path only).
- Known 1 px occupancy-skip debt: not touched, still `KNOWN LOD1 DEBT`.

## 2. Representation (Fase 2: option B, minimal)

1 byte/cell: dominant material id (same registry as LOD1). Occupancy is
implicit (`AIR` = empty/skippable); height/silhouette falls out of column
occupancy (no height field); water is a material value (`WATER`, solids
beat water by count, open sea stays `WATER`). Chosen over A-without-water
because a distant sea must read as sea. No small-detail preservation by
design (ore, torches, cavities, per-block geometry).

## 3. Derivation (Fase 3: option A, `LOD2 <- LOD1`)

`lod2_derive_cell` aggregates 8 LOD1 cells from the pure
`lod1_derive_cell` (no resident window, no LOD0, no disk); ties break by
lowest id (no hash, no rand). Rejected B (`<- oracle`, 64 reads/cell)
on cost/determinism/edit-inheritance grounds — documented in the
foundation report; only A is implemented.

- `tests/test_lod2.c` consistency: 9,072 sampled cells, aggregate == 8x
  LOD1 everywhere; 1,073 differ with seed (non-vacuous).
- Renderer traversal never derives: `cast_lod2_impl` reads cached bytes
  only (no `LOD2 -> LOD1 -> LOD0 -> worldgen` per cell).

## 4. Cache (Fase 5: numbers confirmed in code)

- Chunk 16x32x16 LOD2 cells = 64x128x64 blocks = **8,192 cells**;
  2 section-empty flags (16³-cell sections, same jump rule as LOD1).
- 7x7 = 49 chunks, **401,408 cell bytes**, coverage **448x448 blocks**.
- Nearest-first, one chunk per `lod2_stream_step`, same pacing as LOD1.
- `world 864` is 13.5 chunks wide: the trailing 32-block strip derives
  `AIR` outside the world; the traversal bounds check still ends rays at
  the finite border (no hole; covered by the no-gap sweep §9).

## 5. Memory (Fase 16)

- `lod2_bytes` = **404,576** (cells 401,408 + ~3 KiB structs) vs ~392 KiB
  estimate: **+0.8%**, explained (chunk headers).
- Total distant: 810,088 + 404,576 = **1,214,664 B**.
- `resident_kib` before/after: platform reports 0 on Windows; accounting
  above is the budget evidence. Device RSS: pending (see §17).

## 6. Determinism (Fase 6)

`tests/test_lod2.c`: three window paths (direct / one detour / two
detours) → **one hash `b4dabdb7`**; all **401,408** resident cells equal
the pure oracle; re-key changes the hash (no cross-seed leak).

## 7. Streaming (Fase 7)

Evict (shift far, drain) → reload (shift back, drain) → **byte-equal hash**;
`ready == 49`, `pending == 0` at rest; occupancy invariant holds in both
directions (114 chunk-sections sampled over 4 windows, 3 empty verified
all-air — empties are rare at 64-block granularity, 2.6%).

## 8. Traversal (Fase 8)

`cast_lod2_impl` (`voxel_renderer.c`): LOD1-shaped DDA in 4-block cells,
own occupancy skip, same fog-cap predicate (level/descending only;
climbing exempt like LOD1), `UNKNOWN` → haze, budget → haze,
world-border → miss. Chained as **gap fallback**: only a ray LOD1 answers
with cache-gap haze enters LOD2, starting a fresh coarse walk but ignoring
hits nearer than the LOD1 giveup distance (cannot invent near field).
`Lod2Stats` (rays/cells/hits/unknowns) is separate from frozen `LodStats`.

## 9. Transition (Fase 9, no cross-fade)

`tests/lod2_image.c` classification sweep (every 4th pixel, both regimes):
terrain pinned **exactly** (same block, same distance), misses stay
misses, only gap haze may become terrain.

- Steady (both drained), 12 scenes: **0 violations** (23k+ pinned rays);
  LOD0/LOD1 cells identical OFF→ON everywhere.
- Starved (LOD1 emptied): **0 violations**, 24,317 LOD2 hits, 1,511
  sampled gap fills.

## 10. Visual (Fase 10)

- 6/12 steady scenes are 0 px (sky, high, far, border, water, climbing).
- 6 differ only as gap fills past the LOD1 box (low 840, seam 305, flat
  21, worldgen 987, descending 646, region 886; hits == diffs). Probed
  example (`low` 136,87): LOD1 gap (sky) at 136.7 blocks → real tall-grass
  hillside at 169.0 blocks — horizon extension on a climbing ray past the
  box edge, the intended purpose, not corruption. No terrain→terrain
  changes, no new misses, no holes (sweep §9).
- Captures: not yet written (PPM OFF/ON/DIFF pairs are the recommended
  next artifact for human silhouette review; the pixel gates above are the
  machine gates).

## 11. Benchmark (Fase 12, interleaved 64 pairs, host 240x240 FAR)

| Scene | Frame OFF → ON | LOD0 delta | LOD1 delta | LOD2 cells (added) | Hits |
|---|---|---|---|---|---|
| far | 38.0 → 47.5 (+9.5) | 0 | 0 | 916,981 | 0 |
| high | 43.0 → 51.5 (+8.5) | 0 | 0 | 962,841 | 0 |
| water | 75.0 → 88.5 (+13.5) | 0 | 0 | 1,348,255 | 646 |
| region | 43.0 → 53.0 (+10.0) | 0 | 0 | 1,152,655 | 886 |

## 12. Cells removed (Fase 15: work removed)

**0, by design and measured** (LOD1 cells OFF→ON equal in every row):
gap-fallback never shortens LOD1. Adoption for traversal reduction needs
the early-handoff variant (start LOD2 at the LOD1 giveup point instead of
re-walking from the camera).

## 13. Work added (Fase 15)

~0.9–1.3M LOD2 cells/frame at 240² for +8.5–13.5 ms host. Known prototype
overhead: the fallback re-walks the near field from the camera (gap rays
pay ~43 LOD2 cells/ray while LOD1 averages 15.8 on its own rays — different
populations, but the re-walk is real). An early handoff removes most of it;
not implemented in this phase (STOP rule: first functional LOD2).

## 14. Presets (Fase 14: SHORT / NORMAL / FAR)

Scene `far`, 16 pairs: SHORT 0 hits / 0 rays, NORMAL 0 / 0, FAR 197 / 22,395.
**LOD2 participates in FAR only** — expected (fog 9/15 never reaches a gap)
and the reason the shipping default stays OFF outside FAR consideration.

## 15. Resolutions (Fase 13, scene `far`, 16 pairs)

| Size | Frame OFF → ON | LOD1 delta | LOD2 cells |
|---|---|---|---|
| 240 | 34 → 44 (+10) | 0 | 961,153 |
| 176 | 19 → 24 (+5) | 0 | 516,091 |
| 160 | 15 → 19 (+4) | 0 | 432,975 |

Cost scales with pixels; 160² halves the absolute overhead. Default
resolution untouched (240).

## 16. Regression (Fase 20)

- `build.ps1` ARM: **exit 0**, 0 warnings (after all `src/` changes).
- Green now: `test_lod`, `test_lod2` (all six groups), `test_lod2_save`,
  `test_renderer` (0 changed), `test_lod_transition`, `lod2_image`,
  `lod2_benchmark`.
- `lod_post_fog_cap`: same `flat` guard status as the frozen baseline
  (pre-existing/concurrency, 12/12 identical).
- Full `tests/run.ps1`: **deferred to a quiet window** (two agents in tree;
  LOD1 closure set the same precedent). New tests are registered in
  `run.ps1`+`run.sh` (`test_lod2`, `test_lod2_save`, `lod2_image`,
  `lod2_benchmark`); `lod2.c` added to every game-linking build line in
  `run.ps1`/`run.sh`/`run-performance-suite.*`/harness scripts and
  `profile-stages.ps1` (which also lacked `lod.c`).

## 17. ARM / QEMU (Fase 19)

`build.ps1` (ARMv7 static, Cortex-A7) exit 0. No emulator on host;
**ARM/DEVICE MEASUREMENT UNAVAILABLE** — no FPS claimed. Host numbers
above are regression numbers only.

## 18. Decision

| Criterion | State |
|---|---|
| deterministic | PASS (§6) |
| streamable | PASS (§7 + save/load PASS `6b9a511f`) |
| no gameplay interference | PASS (visual-only, unsaved, re-keyed on load) |
| no unexpected LOD1 change | PASS (OFF identical §1; ON moves 0 LOD0/LOD1 cells) |
| no gaps | PASS (§9, both regimes) |
| no visual corruption | PASS machine gates; human capture review open (§10) |
| real traversal reduction | **FAIL** — adds +8..13 ms, removes 0 (fallback by design) |
| acceptable generation cost | PASS (1 chunk/step amortised; full 49-drain seconds-scale host) |
| memory in budget | PASS (§5, device RSS pending) |
| regression green | PARTIAL (subset green; full suite quiet-window pending) |

**Decision: `PROTOTYPE`. Not `ADOPTED` (no traversal removed yet), not
`NOT PROVEN` (safety/determinism/benefit-gap-fill all measured).**

## 19. Limitations

- Fallback re-walk overhead (§13); early handoff is the next variant.
- Only 2.6% of LOD2 sections are empty: the occupancy skip barely fires
  at 64-block granularity (finer sections would help; untested).
- Climbing-ray horizon extension is intended but has no human visual
  review yet (captures pending).
- Scene poses depend on resident-window state (`relief_extremes` reads);
  cross-setup numbers are ranges, pair deltas are exact.
- No LOD2 edit overlay (visual-only distant; documented).
- No participation in SHORT/NORMAL (§14).
- Tree shared with a second agent; full suite + device RSS outstanding.

## 20. Next step (one phase)

Early-handoff variant behind the same OFF-default flag (start LOD2 at the
LOD1 giveup cell, measure removed vs added), PPM captures for human
review, quiet-window full suite, device RSS. No LOD3, no cross-fade.

---

`LOD1: FROZEN` · `LOD2: PROTOTYPE / NOT PROVEN for adoption / NOT ADOPTED`
