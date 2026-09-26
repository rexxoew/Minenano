# Minenano Hierarchical LOD Implementation Plan

> **For agentic workers:** implement this plan task-by-task, proving each level
> before building the next. Steps use checkbox syntax for tracking. Read
> [`docs/LOD_RESEARCH.md`](../../LOD_RESEARCH.md) first — it contains the
> research, the measured context, and the reason the LOD exists (RAM, not
> raycast speed).

**Goal:** extend the visible horizon of Minenano far beyond the 5×5 streaming
window without paying linearly in either frame time or RAM, by giving the
raycaster progressively coarser representations of terrain as distance grows.

**Architecture:** keep the DDA and the existing 5×5 detailed cache untouched.
Add a parallel hierarchy of aggregated cells (LOD1 = 2×2×2, LOD2 = 4×4×4,
LOD3 = 8×8×8, LOD4 = 16×16×16) derived from the detailed chunks. A ray
traverses **one level at a time**, switching level when it crosses a distance
threshold — never re-casting the whole ray per level.

**Tech stack:** C11, existing Zig host/ARM toolchains, existing MNR2 storage,
existing software raycaster. No new dependencies, no threads, no GPU.

**Spec:** [`docs/LOD_RESEARCH.md`](../../LOD_RESEARCH.md)

**Depends on:** the empty-section skip (done) and the MNR2 streaming milestone
(done). Do not start this plan while the streaming acceptance tests are red.

---

## Global constraints

- **Do not raise `MAX_STEPS` as the solution.** The step budget is no longer
  the cost driver (measured); the LOD is about memory per unit of horizon.
- **Never allocate the whole world at any level.** Every level is a bounded
  cache with eviction, exactly like the 5×5 window.
- **The near field must not regress.** LOD is disabled below the threshold
  where it measurably wins, mirroring how the empty-section skip is a preset
  flag rather than always-on.
- **Distant terrain is visual only:** no entities, no physics, no interaction,
  no block updates.
- **Preserve the terrain silhouette.** A 2D heightmap is explicitly rejected:
  it destroys caves, cliffs, overhangs and structures.
- **Determinism.** Same seed + generator version + coordinates ⇒ identical
  cells, independent of load order.
- **Player edits propagate** to every affected parent level.
- Every host benchmark must stay labelled `DESKTOP BENCHMARK`; do not claim RG
  Nano numbers.

## Review focus

1. A ray crossing a LOD border shows no gap, no duplicated surface and no
   abrupt pop beyond an accepted fade.
2. Cells per ray actually fall — measured, not assumed.
3. RAM per level is bounded and reported in bytes.
4. Editing a block near the player updates every affected parent level.
5. Level selection is centralised configuration, never scattered magic numbers.

---

### Task 1: Isolated LOD benchmark harness (no game integration)

**Files:**
- Create: `tests/lod_benchmark.c`
- Create: `tests/lod-benchmark.ps1`
- Create: `tests/test_lod.c`
- Modify: `tests/run.ps1`, `tests/run.sh`

**Interfaces:**
- The harness renders the **same world, same camera, same day phase** twice —
  once with the current DDA, once with LOD enabled — and prints frame time
  plus a per-level cell counter.
- `LodStats { uint64_t rays; uint64_t cells[LOD_LEVELS]; }` is filled by the
  renderer behind a compile-time or runtime flag, so the counters cost nothing
  when disabled.

- [x] **Step 1: Build the harness against the current renderer only.**
  It must reproduce the existing benchmark numbers within noise before any LOD
  code exists. That establishes the baseline is trustworthy.
- [x] **Step 2: Add per-level cell counters** to the raycaster, guarded so the
  production build does not pay for them.
- [x] **Step 3: Add the metric that matters.** Report **cells traversed per
  ray**, broken down by level, not just FPS. This is the number that decides
  whether a level is worth building.
- [x] **Step 4: Record the LOD0-only baseline** at 30/60/90/120/240 steps and
  240/192/176 px.

### Task 2: Prove LOD1 (2×2×2) before anything else

**Files:**
- Create: `src/game/lod.h`, `src/game/lod.c`
- Modify: `src/renderer/voxel_renderer.c` (handoff from the detailed DDA)
- Modify: `tests/test_lod.c`
- Modify: `tests/run.ps1`, `tests/run.sh`, `build.ps1`, `scripts/build.sh`

**The rule that defines this task — LOD1 must not derive from resident chunks.**
Deriving LOD1 by loading a full chunk and then downsampling it would destroy the
entire point of the exercise: the memory win. A 5×5 window of detailed columns
costs ~1.6 MiB for 80×80 blocks; a distant LOD that only exists where detailed
chunks already exist adds nothing and cannot extend the horizon at all.

The required data flow is therefore:

```text
seed + global coordinates
        ↓
   LOD generator            (no chunk cache involved)
        ↓
   2x2x2 aggregated cell    (compact, 1 byte per cell)
        ↓
   bounded LOD cache        (own pool, own eviction)
        ↓
   distant renderer
```

while the detailed path stays completely separate:

```text
player → 5x5 full chunks → detailed DDA
```

**Interfaces:**
- `#define LOD1_CELL 2` — a LOD1 cell covers 2×2×2 blocks.
- `LOD1_CHUNK_CELLS 16` — a LOD1 chunk covers 32×32 blocks horizontally and the
  full 128-block height (64 cells), i.e. 16×64×16 = 16,384 cells = 16 KiB at one
  byte per cell.
- `uint8_t lod1_cell(const Lod *lod, int cell_x, int cell_y, int cell_z)`
  returns the aggregated block id, or `LOD1_UNKNOWN` when the cell has not been
  generated yet. `LOD1_UNKNOWN` must render as haze, never as air.
- `lod1_derive_cell(seed, version, block_x, block_y, block_z)` is the pure,
  deterministic generator: it never touches the chunk cache and never does disk
  I/O.
- The generator exploits the terrain structure so it stays cheap: four surface
  heights per cell decide the common cases (fully below the surface ⇒ solid,
  fully above ⇒ air or water) and only surface-straddling cells pay for the
  full `worldgen_block_at` oracle, which is what keeps trees and structures in
  the distant silhouette.
- Generation is **incremental**, one LOD1 chunk per stream step, in the same
  queue style as the world streaming. A cell that is not ready yet renders as
  haze; the horizon fills in progressively rather than hitching.
- `lod_stats()` reports bytes resident and cells generated, for the memory
  accounting the plan requires.

- [x] **Step 1: Add the derivation test first.** Assert determinism (same
  seed/coords ⇒ identical cell), that a cell fully below the surface is solid,
  that a cell fully above the sea is air, and that a cell containing a tree
  canopy reports the canopy block rather than the ground below it.
- [x] **Step 2: Implement `lod1_derive_cell`** with the height shortcut plus
  the oracle fallback for surface cells.
- [x] **Step 3: Implement the bounded LOD1 cache and its incremental queue.**
  Eviction must never discard a cell the current frame still needs, and the
  cache must be provably bounded.
- [x] **Step 4: Add the renderer handoff.** When the detailed DDA reaches a
  column that is not resident, continue the same ray in LOD1 space instead of
  stopping in haze. Work in LOD units (position ÷ 2, direction unchanged, so a
  t of 1 LOD unit = 2 blocks) and re-derive the landing cell from the exact
  crossing point. Do not repeat the landing-cell bug recorded in
  `PERFORMANCE.md`.
- [x] **Step 5: Geometry tests.** Horizontal, vertical, diagonal, camera up,
  camera down, and rays crossing the LOD0/LOD1 border at a grazing angle.
  Assert no gap, no duplicated surface, and no `LOD1_UNKNOWN` rendered as air.
  Plus the section-face regression found along the way: the empty-section skip
  cycles between two cells when the camera origin sits exactly on a section
  face, because its exit `t` was measured from the origin rather than requiring
  strict progress — 9,800 rays from a section corner now prove skip on and off
  agree exactly.
- [x] **Step 6: Prove the actual claim.** With the LOD1 cache active, the
  camera must see terrain **beyond the 5×5 detailed window** while the count of
  resident detailed columns stays exactly 25. Report the visible distance with
  and without LOD1, the cells per ray by level, the frame time, and the LOD
  bytes resident.
  → relief 52.9 → **166.5** blocks (18.16 → 27.30 ms), flat 44.9 → **98.8**
  (14.29 → 18.95 ms), water 36.4 → **55.0** (22.26 → 24.26 ms),
  `world_ready_columns = 25` in every scene, `lod_bytes = 805,200`,
  per-level cells reported by `tests/lod-benchmark.ps1`. Host numbers; the
  RG Nano gate remains unrun.
- [x] **Step 7: Screenshot** the same viewpoint with and without LOD1 and
  compare.
  → `build/lod-off.png`, `build/lod-on.png` and the amplified
  `build/lod-ab-diff.png`: 2.38% of pixels differ, all in the horizon band
  (rows 73–85); the near field and sky are byte-identical.
- [x] **Step 8: Stop.** Do not build LOD2, LOD3 or LOD4. Report and wait.
  → LOD2+ untouched; full host suite green, ARMv7 build and verified OPK
  regenerated, `CHANGELOG.md` Iteration 17 written.

### Task 3: LOD2 (4×4×4) — only if LOD1 passed

- [ ] Repeat the Task 2 shape: test first, implement, geometry tests,
  benchmark, decide. LOD2 derives from LOD1, never from LOD0.

### Task 4: LOD3 (8×8×8) and LOD4 (16×16×16)

- [ ] Same shape again, one level at a time, each with its own benchmark gate.
  If a level stops paying for itself, stop there and document why. It is a
  valid outcome for the hierarchy to end at LOD2.

### Task 5: Cache, eviction and RAM accounting

- [ ] Give each level a bounded cache with eviction priority
  `LOD0 > LOD1 > LOD2 > LOD3 > LOD4`, so memory pressure discards the coarsest
  level first.
- [ ] Report bytes per level and total, and add them to `docs/MEMORY.md`.
- [ ] Assert the total stays inside the existing budget envelope.

### Task 6: Dirty propagation from player edits

- [ ] A block write invalidates only the parents that actually contain it, up
  to the deepest level, and marks them for regeneration.
- [ ] Test: place a block, assert every affected parent level reflects it after
  regeneration; assert unaffected parents are not touched.

### Task 7: LOD borders, transparency and vegetation

- [ ] Test explicitly: LOD0↔LOD1, LOD1↔LOD2, LOD2↔LOD3, LOD3↔LOD4, over
  mountains, water, trees, structures, elevation steps, chunk borders and
  region borders. **No gaps accepted.**
- [ ] Water at distance must not need a second raycast per pixel; use a
  simplified surface.
- [ ] Foliage at distance must aggregate into a vegetation mass with an
  approximate silhouette, not per-leaf voxels.
- [ ] Structures (towers, villages) must appear as shape + height + dominant
  colour, not individual blocks.
- [ ] Transition: start with the cheapest acceptable fade/fog/dither. Do not
  build a sophisticated system the CPU cannot afford.

### Task 8: Integration, capture and release

- [ ] Integrate into the game behind a `RENDER DIST` preset, with the LOD
  disabled below the threshold where it does not pay.
- [ ] Deterministic captures for: plains, forest, mountain, mountain+forest,
  water, cave, village, tower, and a combined scene. Save to `build/`.
- [ ] Visual error metrics where pixel equality is not expected: mean
  luminance difference, silhouette error, percentage of discrepant pixels,
  gap count, pop count.
- [ ] Run the full host suite, the ARM build and the OPK, and verify the
  SHA-256.
- [ ] Update `docs/PERFORMANCE.md`, `docs/MEMORY.md`, `docs/ARCHITECTURE.md`,
  `docs/LIMITATIONS.md`, `docs/TESTING.md`, `docs/CHANGELOG.md`.

## Explicit non-goals

- No Distant Horizons or Voxy code, no Java, no OpenGL, no GPU path.
- No mesh renderer, no new heavy library.
- No keeping every level of the horizon resident in RAM.
- No sacrifice of near-field fidelity.
- No `MAX_STEPS` inflation as the primary strategy.

## Success criteria

The phase counts as successful only if: the visual distance grows
substantially; frame time does not grow proportionally; distant terrain stays
coherent; no level introduces gaps; edited chunks update their parents; the
world stays deterministic; RAM stays inside budget; normal gameplay is
untouched; the OPK still works. **And the RG Nano numbers remain unknown until
a physical device run.**
