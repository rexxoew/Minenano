# LOD2 — foundation report (prototype, not proven)

**Date:** 2026-09-27
**Depends on:** `docs/LOD1_FINAL_BASELINE.md` (`LOD1 STATUS = FROZEN`)
**Status:** `LOD2 STATUS = PROTOTYPE / NOT PROVEN / NOT ADOPTED`

This is the first LOD2 delivery: specification + data structures + derivation
choice procedure + cache sizing + minimal-visualisation plan + determinism /
streaming / benchmark plans. No `src/` change is made here on purpose
(concurrent agent active; LOD1 frozen). After this: prototype the minimum,
measure, then STOP.

---

## 1. What LOD2 is (and is not)

Hierarchy (frozen):

```text
LOD0: 1 block voxels (detail, gameplay, collision, mining, saves)
  → 2x2x2 blocks = 1 LOD1 cell (intermediate aggregation, FROZEN)
  → 2x2x2 LOD1 cells = 1 LOD2 cell (distant visual aggregation, THIS DOC)
```

Therefore:

- 1 LOD2 cell = 4x4x4 = **64 LOD0 voxels** = **8 LOD1 cells**.
- LOD2 is **visual-only, distant**: silhouette, relief, land masses, cover,
  large surfaces, horizon, distant water, dominant colour/material.
- LOD2 does NOT preserve individually: ore, leaves detail, torches, small
  decorative blocks, small cavities, structure detail, per-block geometry.
- LOD2 carries **no gameplay**: no mining, no collision, no save gameplay,
  no worldgen mutation, no LOD0/LOD1 block modification.

## 2. Architectural rules (frozen for the prototype)

- Deterministic: same seed + coordinates → same cell, independent of
  generation order (radial, L→R, R→L, front→back, back→front all one hash).
- Derived from the same seed; visual-only; separated from world logic.
- Updatable by region; streaming-compatible (lazy, bounded step, eviction,
  reload byte-equal).
- Cheap in RAM and CPU; must **reduce distant traversal**, not just render
  farther. If it does not remove LOD0/LOD1 work: NOT ADOPTED.
- Never alters gameplay/collision/mining/save/real worldgen.

## 3. Derivation: A (LOD2 ← LOD1) vs B (LOD2 ← oracle)

Two candidates were studied (no code written):

- **A) LOD2 ← LOD1**: aggregate 8 resident-or-derived LOD1 cells.
- **B) LOD2 ← worldgen deterministic oracle**: sample 64 voxels via
  `worldgen_block_at` / `worldgen_surface_height` directly.

Decision procedure (to be measured in the prototype, not assumed):

| Criterion | A | B |
|---|---|---|
| Cost per cell | 8 LOD1 reads (cached) | up to 64 oracle reads + heights |
| Memory | reuses LOD1 cache; no new generator state | same cache, but generation touches oracle |
| Update on edit | inherits LOD1 edit overlay (256-ring) for free | needs its own overlay or re-derivation |
| Determinism | inherits `lod1_derive_cell` (already order-independent) | must re-prove 5-orders-1-hash |
| Risk | propagates LOD1 loss (caves, surface-band rule) — acceptable for silhouette | new oracle path, new floating/edge cases |

**Provisional choice for the minimum prototype: A.** Reason: cheapest to
generate, smallest new code, determinism and streaming proofs reuse LOD1,
and the loss it inherits (caves unresolved, dominance rule) is exactly the
loss a horizon silhouette tolerates. B stays documented as the fallback if
A is shown to smear materials (e.g. beaches vs grass) beyond what §9 allows.
Only one is implemented; the prototype implements A and measures §10.

Derivation sketch (A, spec only):

```c
uint8_t lod2_derive_from_lod1(const uint8_t cells[8]);
/* dominance with water/air priority:
   - if all 8 AIR → AIR (empty, skippable);
   - else if any WATER and no solid above sea band → WATER;
   - else dominant non-AIR by count, upper 4 first, lower 4 fallback;
   - ties → lowest id (deterministic, no hash, no rand). */
```

No `rand()`, no `time()`, no resident-window read. Pure function of 8 bytes.

## 4. Minimal representation (prototype)

Smallest state that can paint a plausible horizon:

```c
#define LOD2_CELL 4                 /* blocks per axis */
#define LOD2_UNKNOWN 255u           /* not resident → haze, never air */
typedef uint8_t Lod2Cell;           /* dominant block id, AIR = empty */
```

- Byte 0: dominant material (same id space as LOD1; `WATER` covers water).
- Occupancy: implicit (`AIR` = empty section-skippable; non-AIR = solid).
- Height/silhouette: **not stored** in the prototype — it falls out of where
  solid cells are in the column. If the horizon needs a sub-cell skyline,
  a per-column `int8 height` is the first and only addition to consider.
- Flags/water extras: none in the prototype. `WATER` as material is the water
  story; blend/transparency resume stays LOD0/LOD1 business.

Question the prototype must answer: is material-only enough for silhouette +
continuity + horizon? If yes, stop adding attributes.

## 5. Cache (sized, not yet built)

Constraints: cheap RAM, incremental generation, eviction, compatible with
`lod_stream_step` pacing (one bounded unit per call, never blocks).

Proposed (prototype):

- LOD2 chunk: 64x128x64 blocks = 16x32x16 LOD2 cells = **8,192 cells**.
  1 byte/cell → 8,192 B + 2 section-empty flags (2×16³-cell sections).
- Cache: 7x7 chunks = 49 × 8,192 = **401,408 B (~392 KiB)**.
- Coverage: 7×64 = **448x448 blocks** horizon (vs LOD1 224x224).
- Total distant RAM: LOD1 810,088 + LOD2 401,408 = **~1.18 MiB**
  (vs detail window ~1.6 MiB; device RSS 3.6 MiB HISTORICAL — +11%, to be
  measured on device before adoption).

Rejected alternative (documented): 32-block LOD2 chunks (8x32x8 = 2,048
cells, 100 KiB at 7x7) need ~13x13 side to reach 416 blocks → 169 chunks,
more streaming bookkeeping for the same horizon. Fewer, larger chunks win
for the prototype.

API shape (spec, mirrors `lod.h`):

```c
lod2_cell(lod2, cx, cy, cz);          /* or LOD2_UNKNOWN */
lod2_probe(lod2, cx, cy, cz, &empty); /* single-lookup occupancy */
lod2_request_window / lod2_stream_step / lod2_bytes / lod2_ready_pending;
lod2_derive_cell(seed, version, block_x, block_y, block_z); /* via A */
```

Eviction: same nearest-first queue as LOD1; reload must be byte-equal
(hash/content compare, §8).

## 6. Transition LOD1 → LOD2 (no cross-fade yet)

- One boundary: rays that leave the LOD1 cache box enter LOD2 space
  (same-ray handoff, second exit after `handoff_distant`).
- This phase proves first: same position, general silhouette agreement, no
  hole, no clipping, horizon continuity. **No cross-fade** until those hold.
- Cross-fade/dither is a later phase, only if popping (§9 of persistence
  report: 2,997 px pop precedent) requires it.

## 7. Activation distance (not chosen by taste)

Not fixed in this doc. Procedure:

1. Profile: cells/ray, traversal ms, fog 96, horizon need (relief 166.5
   HISTORICAL).
2. Start conservative: LOD2 only beyond LOD1 cache edge (past ~112 blocks
   from centre), inside fog tail.
3. Expand coverage only when representation (§4) is stable and §10 shows
   traversal removed.

## 8. Test plans (to be built with the prototype)

- **Visual** (`LOD1 OFF/LOD2 OFF`, `ON/OFF`, `OFF/ON`, `ON/ON`; scenes far,
  sky, high, mountains, water, region, open horizon): evaluate silhouette,
  continuity, materials, horizon — not just pixels. No unexplained visual
  diff allowed; any diff must carry a landing-map explanation like §6.1 of
  the LOD1 baseline.
- **Determinism**: same seed/pose/camera, 5 orders (radial, L→R, R→L,
  front→back, back→front) → one hash. Expected: identical.
- **Streaming**: generate → evict → reload → re-enter → hash/content equal.
- **Benchmark**: LOD0 cells removed, LOD1 cells removed, LOD2 cells walked,
  frame ms, generation ms, streaming counts, memory (`lod_bytes` +
  `lod2_bytes`). Interleaved A/B, same binary, medians, noise floor stated.
  No ARM claim without a device run.

## 9. What NOT to do in this phase

No LOD1 change; no 1 px fix; no section-entry / post-fog / water-resume /
section-skip / DDA rewrite; no input/shapes/audio/worldgen change; no LOD3;
no cross-fade before the base is proven.

## 10. Safety

LOD2 cannot alter gameplay, collision, mining, save, real worldgen, or
LOD0/LOD1 blocks. Instrumentation is `MINENANO_TESTING`-gated like LOD1.

## 11. Success checklist (initial)

- [x] LOD1 frozen (`docs/LOD1_FINAL_BASELINE.md`)
- [ ] Regression triaged (this report §4 of baseline; full suite in quiet window)
- [x] Architecture defined (this doc §1–§2)
- [x] Minimal representation defined (§4)
- [x] Deterministic derivation chosen provisionally (A, §3)
- [x] Cache sized (§5)
- [ ] Cache functional (prototype)
- [ ] Streaming functional (prototype)
- [ ] 0 critical visual inconsistencies (prototype)
- [ ] Basic benchmark (prototype)
- [ ] Memory measured (prototype)
- [ ] Documentation (this report + CHANGELOG)

## 12. Stop rules

- LOD1 traversal-identity failure → STOP LOD2.
- LOD2 needs an LOD1 change → STOP, document.
- No traversal removed → NOT ADOPTED.
- Unexplained visual diff → STOP.

---

`LOD1: FROZEN` · `LOD2: PROTOTYPE / NOT PROVEN / NOT ADOPTED`
