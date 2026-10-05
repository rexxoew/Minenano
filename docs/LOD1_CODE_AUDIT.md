# LOD1 code audit

The phase requires the 13 contract questions to be answered **from the code,
before** any optimisation, so that a performance change has something to be
wrong against. Each answer below names the evidence: a file and function, the
test that requires it, or an explicit **not proven**.

Written after the second device profile, which fixed the cost side
(`docs/NANO_PERFORMANCE_PROFILE.md`): at FAR, LOD1 adds +28.6 ms and the base
renderer is already 67.0 ms, so this level must get cheaper *and* stay correct.

**A STATUS of `PASS` means a test requires it. `INFERRED` means the code says so
and nothing fails if it stops being true — those are the rows to turn into tests
before the next change.**

| # | question | ANSWER | PROOF | TEST | STATUS |
|---|---|---|---|---|---|
| 1 | derived from the seed? | yes, plus a bounded edit overlay | `lod1_derive_cell` reads only seed/version/coords | `test_lod_worldgen` | **PASS** |
| 2 | depends on resident chunks? | no | `lod1_probe` returns `LOD1_UNKNOWN`, never reads `World` | `test_lod_streaming` | PASS |
| 3 | order independent? | no, cells do not depend on order | per-chunk generation from global coordinates | `test_lod_worldgen`, `test_worldgen_integrity` (5 orders, 1 hash) | PASS |
| 4 | global coordinates? | yes, and refuses outside | `lod.c:72` bounds check | `test_worldgen_integrity` (160 negatives refused) | PASS |
| 5 | works at chunk edges? | yes, no chunk in the derivation | cell value from block coordinates | `test_lod_complete` (chunk/region boundary views) | PASS |
| 6 | works on negatives? | yes — by refusing them | `lod.c:72`, `worldgen_surface_height` returns `< 0` and is checked at `lod.c:86` | `test_worldgen_integrity` | PASS |
| 7 | invalidated after an edit? | yes | edit ring re-applied after regeneration/window shift | `test_lod_invalidation` | PASS |
| 8 | shows air where data exists? | not in the checked cases; above-surface detail is *lost* on purpose | `lod.c:102` answers air above the surface band without asking the generator | `test_lod_complete` | **PARTIAL** — the loss is documented, not bounded |
| 9 | invents a block? | no | `dominant_of_layer` counts only oracle-returned ids | `test_lod_complete` (exhaustive 2×2×2 search) | PASS |
| 10 | holes in the handoff? | no | `handoff_distant` is the single exit | `test_lod_complete` (no-gap sweep), `test_lod_transition` | PASS |
| 11 | overlaps LOD0? | no | enters at the exit cell, does not re-walk | `test_lod_transition` (0 hits inside the window) | PASS |
| 12 | temporal popping? | **unknown** | nothing measures frame-to-frame change | none | **NOT PROVEN** |
| 13 | duplicated work? | not in traversal; cache and shading, yes | handoff entry cell; 2×2 of the 7×7 cache unreachable (census: 4/49, 0 inside-probes over 152 positions) — pruned, see below | `test_lod_transition` (210 943 px, 0 changed), `tests/lod1_prune_gate.c` | **PASS, waste removed** |

Rows 8 and 12 are the two that must become tests before the optimisation lands:
row 8 because a representation change is exactly the kind of change that turns a
documented loss into an unbounded one, and row 12 because an aggregated
representation is the classic way to introduce popping.

---

## 1. Is LOD1 derived directly from the seed?

**Yes**, by design and by construction. `lod1_derive_cell` (`lod.c:69`) takes
`(seed, version, block_x, block_y, block_z)` and nothing else; `lod.h` states the
rule and why: the detailed 5×5 window is the thing that cannot grow, so a LOD
derived from it could never extend the horizon. It reads the generator oracle
`worldgen_block_at`; it never reads a resident chunk.

**One deliberate exception.** `lod1_apply_edit` / the edit ring
(`LOD1_EDIT_LIMIT`, `lod.c`) records a player's edit and re-applies it on every
(window) regeneration, because a cell is a pure function of the seed and an edit
would otherwise be silently reverted. So: seed-derived **plus** an explicit,
bounded, persisted correction list.

## 2. Does LOD1 depend on resident chunks?

**No for the cells**, which is the property that matters: `lod1_probe` returns
`LOD1_UNKNOWN` when the *LOD1 cache* has not reached a cell, and nothing in the
derivation path consults `World`. The rendering path consults the world only
*after* a hit, to decide whether the hit is resident (`shade_hit`, and the
`LOD_SOURCE_LOD0`/`LOD_SOURCE_LOD1` split).

## 3. Does LOD1 change when generation order changes?

**No.** Cells are generated per 32-block LOD1 chunk from global coordinates;
`test_lod_worldgen` shows the derivation tracks the seed (56 of 96 sampled cells
differ with seed), and `tests/test_worldgen_integrity.c` proves the *input* to
that derivation — the section generator and the oracle — is order-independent
(five orders, one hash). Cache *contents* differ while streaming, which is why
`LOD1_UNKNOWN` exists instead of air.

## 4. Does LOD1 respect global coordinates?

**Yes**, and it refuses rather than wraps: `lod1_derive_cell` returns `BLOCK_AIR`
for anything outside `[0, WORLD_WIDTH)` / `[0, WORLD_HEIGHT)` / `[0,
WORLD_DEPTH)` (`lod.c:72`). Cell space is `block >> 1` (`LOD1_CELL 2`), and the
cell-to-chunk mapping is `cell_x / LOD1_CHUNK_CELLS_X` on an already-validated
non-negative cell, so no floor-division ambiguity can arise.

## 5. Does LOD1 work at chunk edges?

**Yes.** LOD1 chunks are 32×32 blocks and are indexed in 16-cell units; more to
the point, a LOD1 cell's value is computed from block coordinates with no chunk
in the loop, so there is no edge to get wrong. What *is* edge-sensitive is the
detailed generator's tree collection (3×3 chunk neighbourhood), and that is the
seam the worldgen integrity test covers on both sides of x=431/432.

## 6. Does LOD1 work on negative coordinates?

**Yes — by refusing them.** `lod1_derive_cell` returns `BLOCK_AIR` for negative
block coordinates, and `worldgen_surface_height` returns
`WORLDGEN_INVALID_COORD` there, which `lod1_derive_cell` checks for
(`if (h00 < 0 ...) return BLOCK_AIR`, `lod.c:86`). The finite world has no
negative half, so "correct" means "outside", not "wrapped".
`test_worldgen_integrity` asserts the matching world-layer rule (160 negative
coordinates rejected, none folded into chunk 0).

## 7. Is LOD1 invalidated after a block edit?

**Yes.** `lod1_apply_edit` recomputes the cell containing the edited block from
the live world (via the `Lod1BlockFn` reader) and records it in a fixed ring; the
ring is re-applied after any chunk regeneration or window shift, so a correction
cannot be silently reverted. `test_lod_invalidation` covers the edit path.

## 8. Can LOD1 show air where information is known?

**Not in the cases that are checked**, and the rule is conservative where it is
not. Above the surface band it answers `WATER` up to sea level and `AIR beyond
it` (`lod.c:102`) *without* asking the generator, so a canopy above that band is
aggregated away — deliberately, and the comment says so. That is a *loss*, not a
hole: the silhouette loses distant trees, it does not gain an absence of terrain.
The straddle band does consult the generator, so trees, beaches, biome surfaces
and structures survive where they meet the surface.

## 9. Can LOD1 show a block that does not exist in the world?

**No.** `dominant_of_layer` counts only ids the oracle actually returned, and
`test_lod_complete` requires that every non-air cell contain a block the
generator really puts there ("nothing invented", checked by exhaustive 2×2×2
search over sampled cells).

## 10. Can LOD1 open a hole in the handoff?

**No, and this is the most heavily tested claim in the project.**
`test_lod_complete` sweeps terrain kinds, view directions, camera heights, chunk
and region boundaries, water and vegetation, requiring that a ray which resolves
something with the distant level off must not come back as open sky with it on —
unless it genuinely left the finite world, which is separated from "no data" by
the reported exit cell. `test_lod_transition` checks the handoff directly:
556 rays resolved on both levels, 556 extended, 0 shortened, 0 hits inside the
window, 0 haze off the boundary.

## 11. Can LOD1 overlap LOD0?

**No.** The distant walk is entered only from the detailed walk's exit
(`handoff_distant`), and it resumes from the cell the ray already occupies
(`base_t`, `block_x >> 1`) rather than re-walking from the camera. The transition
test's "0 hit inside the window" is the measurement of that.

## 12. Is there abrupt popping?

**Not proven, and one new reason to expect it.** Nothing measures a frame-to-frame
change. `test_lod_transition` measures *spatial* continuity at the handoff, not
temporal. The sky fix documented in `docs/SKY_INTEGRITY.md` adds a specific
case: above the horizon, unresolved stops are now the sky, so terrain beyond the
LOD1 cache (±112 blocks at FAR) is invisible where it used to be a flat plate.
That is the honest reading of an unknown region, but it means a mountain entering
the cache radius will appear rather than fade. A popping measurement needs a
camera path and a per-frame difference metric; it does not exist yet.

## 13. Is work duplicated between LOD0 and LOD1?

**Not in traversal.** The distant walk re-enters at the handoff cell, so no cell
is walked twice; the equivalence test's 210 943-pixel comparison with 0 changed
pixels is the evidence that the detailed band is untouched by the distant level.

**Yes in two places that are measurable:**

* the 80-block resident window is *inside* the 224-block LOD1 cache, so the
  LOD1 chunks lying entirely inside the resident window are generated and
  kept although no ray can ever reach them — measured
  (`docs/LOD1_REACH_CENSUS.md`): exactly 2×2 of the 7×7 chunks, **8.2% of the
  cache chunk bytes and generation work** (not the 5×5 / 51% this audit used
  to claim), for zero horizon;
* shading re-casts one ray for translucent water (`shade_hit`'s `pass_water`
  path), which is per-pixel work at both levels.

The first one is the concrete, bounded optimisation target this audit produces,
and it is a *memory and generation* saving rather than a traversal one.
**Adopted 2026-10-05** (E.1): the streamer suppresses the fully-inside 2×2 —
never generated, cells released (45 resident typical), regenerated on demand —
with zero image change, gated by `tests/lod1_prune_gate.c` (OFF-vs-ON
byte-identical rays, exact 65,536-byte drop, shift regenerates) and guarded
permanently by `tests/lod1_reach_census.c`.

---

## What is measured next, and how

The phase forbids micro-optimisation before the traversal is understood, and the
device profile already says where the frame is: **~73% of the frame is cell
traversal** (minimum ~46%), with shading ~6.7%, texture ~2.6% and the
framebuffer write ~1.3%. So zeroing shading and the framebuffer buys ~5 ms of
67 — it cannot reach the 33.3 ms target. The traversal is the only term that can.

Every optimisation below must come with a **before/after** pair from
`tests/automated_benchmark.c` (which already prints the four terms:
`model_pixel_ms`, `model_shade_ms`, `model_traversal_ms`, `model_texture_ms`)
plus the counter set that attributes it: cells, lookups, DDA steps,
`section_skips`, `lod_cache_hits/misses`, `lod1_fog_steps`, and `lod_bytes`.

In rough order of expected value:

1. **Cache the window the rays can reach.** Stop generating and holding the LOD1
   chunks that lie entirely inside the resident window. Purely a reduction in
   `lod_bytes` and generation time; zero image change, which makes it easy to
   prove. The equivalence test is the guard.
2. **Aggregate the distant representation.** The profile says the per-cell term
   dominates, and the current cell is 2×2×2 blocks — one or two DDA steps per
   block of distant terrain. A height/span representation (one cell per column
   span rather than per 8 blocks) cuts the number of cells a ray enters, which is
   the quantity the profile is actually about. The risk is the one the phase
   names: caves and overhangs must not be erased to make the number better, so a
   span representation must fall back to the conservative cell wherever the
   column is not a simple surface.
3. **Reduce the per-step lookups.** Count `lod_lookups` per pixel and see how
   much of the walk is `lod1_probe` calls versus arithmetic; the probe resolves a
   chunk and a section per step, and the empty-section skip already removes the
   cheap steps — what remains is the expensive ones.

The tuning threshold is the one measured earlier and already published: the
empty-section skip is worth **19.09 ms (27%) of the frame**, so any new traversal
work has to beat that to be worth its complexity.
