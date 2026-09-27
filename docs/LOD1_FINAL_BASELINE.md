# LOD1 — final baseline (frozen)

**Date:** 2026-09-27
**Commit:** `c1086fb` (`main`), plus uncommitted work (see §0).
**Status:** `LOD1 STATUS = FROZEN`

This document closes LOD1 as a frozen baseline and opens LOD2 as a separate
layer. After this point, no LOD1 optimisation is reopened in this phase.
Known debts stay documented; they are not fixed here.

---

## 0. What was frozen, and under what concurrency

Two agents were active in this tree during closure. `git status` showed
37 modified files plus untracked files (`src/game/mobs.[ch]`,
`tests/column_census.c`, `tests/lod0_shapes.c`, docs reports, etc.).
Load-bearing for LOD1:

- `src/renderer/voxel_renderer.c` / `.h` — modified, 614 insertions.
- `src/game/game.c` (+339), `src/game/worldgen.c` (+56, tints + cane rule).
- `tests/preview_scenes.c` (+155, new `grass`/`beach`/`overlook` scenes added).
- `assets/minenano-atlas.ppm` — regenerated (Iteration 37 plant tiles).

Renderer lock protocol was used:

- `.renderer.lock` created before `build.ps1`, removed after.
- SHA256 before/after the ARM build identical:
  - `voxel_renderer.c = F08D449C3BE39E2506E80C9C81ADACC615F6C8840D5E01C489C4D6E2F2D77B7F`
  - `voxel_renderer.h = 1C7B2FE9A4C0238A9B79EB95B9408FED21BD5824D3C0F6047270A86E7361E742`
  - `RENDERER_STABLE=1` during `build.ps1`.
- `src/` writes paused ~3 min before the targeted regression
  (last `src` write `tests/lod0_shapes.c` 12:30:37, regression from ~12:33).
  `docs/SHAPES_RENDER_COLLISION_REPORT.md` was written at 12:31:32 by the
  other agent — docs only, not compiled.

Full `tests/run.ps1` (12+ min, rebuilds `game.c` the other agent is editing)
was **not** run to completion in the shared window. What was run is §4.
The full suite must be re-run in a quiet window before any release; that
does not unfreeze LOD1.

---

## 1. Final architecture

```text
LOD0 (2 m detail window, 5x5 columns, ~1.6 MiB)
  → handoff_distant (same ray, LOD-scaled space, single exit)
  → LOD1 (2x2x2 aggregation, 7x7 chunks of 16x64x16 cells, 810,088 bytes)
  → haze (UNLOADED / UNKNOWN / budget / beyond-fog cap)
  → fog (MAX_FOG 1.00 == sky horizon colour, cache edge invisible by construction)
```

- Derivation: `lod1_derive_cell(seed, version, block_x, block_y, block_z)`
  (`src/game/lod.c:69`), seed + coordinates only, never downsampled from
  the resident window. Edit overlay: fixed 256-entry ring, re-applied after
  regeneration/window shift (`lod1_apply_edit`).
- Cache: `LOD1_CACHE_SIDE 7`, `LOD1_CHUNK_CELLS 16384`, 1 byte/cell,
  lazy nearest-first, one chunk per `lod_stream_step`.
- Occupancy: 4 section-empty flags per chunk (16³-cell sections).
- Renderer: `cast_impl` (LOD0 + empty-section skip) → `handoff_distant` →
  `cast_lod1_impl` (LOD1 + own empty-section skip + post-fog cap) →
  `shade_hit` (light, fog, tint only where hit column resolves).
- Provenance: `LOD_SOURCE_MISS/LOD0/LOD1/HAZE/WATER` (`MINENANO_TESTING` only).
- Landing map: block/distance/cell/face per pixel (`MINENANO_TESTING` only,
  used for the 1 px diagnosis).
- Stats: `LodStats` (`MINENANO_TESTING` only), verified absent from ARM binary.

Files: `src/game/lod.[ch]`, `src/renderer/voxel_renderer.[ch]`,
`src/renderer/sky.[ch]`, `tests/preview_scenes.c`, `tests/lod_post_fog_cap.c`.

---

## 2. Adopted mechanisms (frozen ON)

| Mechanism | Default | Proof of identity |
|---|---|---|
| LOD1 section occupancy skip | ON | `test_renderer.c`: byte-identical frames skip on/off; `test_lod.c`: empty means all-air |
| Conditional section-entry (FAR preset) | ON in FAR | section-entry audit: `section_entries`, `entry_cells_saved` |
| Post-fog cap (level/descending, `d*fog>=MAX_FOG`) | ON | `lod_post_fog_cap.c`: 12 scenes, 0 px (see §4 for flat guard note) |
| Frame-column cache (detailed walk initial resolve) | ON | A/B byte-identical |
| Water resume (re-cast continues from water surface) | ON | A/B byte-identical |
| Loop-invariant hoist (Iteration 38: `inv_fog`, `fog_cap_blocks`, `section_skip` locals; `ray_inv_fog` beside `ray_fog_distance`) | ON | 12 scenes 0 px; 189,493 detail-band px 0 changed; `inv*fog==1` guard |

Explicitly NOT adopted (frozen OFF):

- LOD1 probe cache (`lod1_chunk_view` path): interleaved A/B +0.03 ms, no gain.
- Incremental block index in detailed walk: bit-identical but rejected.
- LOD0 vertical skip prototype: OFF.
- Distant fog cap variant from §7 (pulled horizon 166→86 blocks): removed.
- 7x7 detailed window (49 columns): implemented, disabled pending device memory evidence.
- Accumulation-replay fix for the 1 px (§6): 12,235 px worse, rejected.

---

## 3. Performance (historical, labelled)

No new host/device FPS is claimed by this closure (concurrency window).
All numbers below are **HISTORICAL** from the cited docs, reproduced so the
baseline has one place to look.

- Host shipping config 240x240 (HISTORICAL, `LOD1_PERFORMANCE.md` §2):
  `relief` +5.41 ms (+35%), `flat` +2.32 ms (+20%), `water` +1.86 ms (+10%).
  Regression before occupancy skip was +8.6 ms on `relief`; skip recovered
  −3.46 ms (two independent measurements within 3%).
- Device (HISTORICAL, MEASURED 2026-09-25, `LOD1_FINAL_REPORT.md` §2/§11):
  off 57.82 ms (17.3 FPS) / on 89.30 ms (11.2 FPS) → **+31.48 ms (+54%)**;
  second session off 67.04 / on 95.65 → +28.61 ms (+42.7%).
  Device below 30 FPS with LOD1 off; gap 24.5–33.7 ms before LOD1.
- Post-fog cap work removed (HISTORICAL, interleaved host):
  `high` −2.469 ms, `far` −2.510 ms, `relief` −0.988 ms;
  cells/draw `high` −459,458, `far` −448,617.
  Quantification 60 pairs: `far` −4.013 ms (−15.5%), `high` −2.903 ms (−11.0%).
  Model on device: `high` ≈ −13.0 ms, `far` ≈ −12.7 ms (prediction, not measurement).
- Invariant hoist (HISTORICAL, Iteration 38, interleaved):
  `flat` +4.345→+4.074 ms (−6.2%), `relief` +5.619→+5.248 (−6.6%),
  `water` +7.419→+7.265 (−2.1%). Durable proof is disassembly
  (`divss ray_fog_distance(%rip)` out of loop), not the medians (10% dispersion).
- Memory (HISTORICAL): LOD1 810,088 bytes for 224x224 blocks (16.1 B/block
  ground) vs detail 1,645,000 bytes for 80x80 (257 B/block). Device RSS
  3,568 / 3,636 KiB. `world_ready_columns` 25 constant; LOD1 cells
  280,804–1,690,475 across scenes.

Newly measured in this closure (2026-09-27, dirty tree, renderer stable):

- ARM build `build.ps1`: exit 0, 0 warnings observed.
- `test_renderer`: 189,493 detail-band px, 0 changed, 0 band disagreements.
- `test_lod_transition`: 467 rays both levels, 467 extended, 0 shortened;
  1,600 boundary rays, 0 inside-window hits from distant side.
- Post-fog: 11/12 scenes identical + `flat` identical but cap pool empty
  (see §4). `high` −417,606 cells / 19,599 stops; `far` −410,824 / 18,653.

---

## 4. Tests (what is green, what is concurrency-blocked)

Green in this closure (dirty tree, 2026-09-27):

- `build.ps1` — PASS (exit 0).
- `test_lod.c` — PASS (derivation + cache).
- `test_lod_invalidation.c` — PASS.
- `test_lod_worldgen.c` — PASS (56/96 cells differ with seed).
- `test_lod_streaming.c` — PASS.
- `test_worldgen_integrity.c` — PASS (5 orders 1 hash `7c60cdbe67dca9c1`,
  54 seeds 0 mismatches).
- `test_renderer.c` — PASS (see §3).
- `test_lod_transition.c` — PASS (see §3).

Concurrency-blocked (NOT LOD1 regressions, proof below):

1. `lod_post_fog_cap.c` — FAIL only on anti-vacuous guard:
   `FAIL flat: cap never fired`, `no work removed (481506 -> 481506)`.
   All 12 scenes still **identical** pixel-wise. Expected HISTORICAL flat
   was 504,659→479,806 (−24,853, 530 stops); measured off-baseline is
   already 481,506 (−4.6%), so the scene content moved before the cap ran.
   Cause: uncommitted `worldgen.c` (cane rule), `game.c`, new preview scenes,
   atlas regen — none is LOD1 traversal logic; renderer hashes unchanged
   during build. Classification: **falha de concorrência**, not nova regressão.
2. `test_lod_complete.c` — FAIL at `water_on > 0` (lower-half water sweep).
   Same binary on clean HEAD worktree (`c1086fb`): **PASS**
   (`water: 797 water hits, 0 sky; vegetation 158 checked; all passed`).
   Dirty tree: FAIL. Renderer stable; worldgen/game uncommitted.
   Classification: **falha de concorrência**, not nova regressão.
   No-gap property itself did not produce GAP lines; handoff still PASS.

Not re-run here (deferred to quiet window, does not block freeze):

- Full `tests/run.ps1` (playtest 12+ min, touches `game.c` under edit).
- `test_floating_structures.c` (timed out at 10 min in shared window;
  output is diagnostic FLOATING lines, not a verdict).
- `test_streaming_order`, `test_lod_temporal`, `test_game`, `test_shapes`,
  `test_mobs`, visual `render-preview` gates.

Rule: re-running the full suite later may add rows to §4; it may not change
§2/§10. A full-suite failure on LOD1 traversal identity (non-zero px where
0 is required, new gap, new handoff shortening) would be a nova regressão
and would stop LOD2. Content-sensitive guard failures (empty cap pool,
water scene moved) are triaged as concorrência/ambiente first, with a HEAD
worktree check as done above.

---

## 5. Visual gates (final LOD1)

Requirement: 0 px where identical is required; 1 px known debt only where
documented (§6), never hidden.

- LOD OFF vs ON detail band: 0 px (189,493 px, §4).
- Section-entry FAR: adopted, no band disagreement.
- Post-fog cap 12 scenes: 0 px diff in all 12 (this closure; flat guard is
  coverage, not pixels).
- Water resume / frame-column cache / invariant hoist: 0 px by A/B.
- FAR scenes (`far`, `high`): horizon 166.5 blocks (`relief`, HISTORICAL),
  fog 96, cache edge invisible by construction (fog colour == sky horizon).
- Sky/water/region/descending: no gaps (transition + completeness on HEAD).

The 1 px occupancy-skip (§6) is the only allowed non-zero and must appear
as KNOWN DEBT, not as a hidden diff.

---

## 6. Known debts (do not reopen)

### 6.1 `KNOWN LOD1 DEBT`: occupancy-skip 1 px at grazing angle

- Repro: `lod_benchmark <atlas> 6 240 0.35 0 0 2 far build/lod-far`;
  pixel (134,160), delta 3, skip off `#72946d` vs on `#74976f`.
- Diagnosis (Iteration 39, `CHANGELOG.md` Iteration 39, `LOD1_PERFORMANCE.md`
  §10.6): same landing block (id 1), same distance (122.7487 blocks), same
  LOD1 cell (263,43,220), same face (axis 1, step −1), same daylight/face_light.
  Difference is entry point in last bits: stepped walk `tx += ddx` (rounded
  adds) vs jump `((sec_x+16)-ox)/rx` (one division) → neighbouring texel of
  same tile, one shade apart (3/255), in the band fog almost saturated.
- Fix tried and rejected: replay accumulation inside jump → **12,235 px
  differ, max delta 140** (crossings vs landings inconsistent).
  Real fix needs crossing *counts* from the same predicate the stepped walk
  uses, axis by axis, inside the section — not attempted here.
- Bounds: 1 px, delta 3, horizon band only; 0 detail-band px; 0 band
  disagreements; post-fog 12-scene identity still 0 px. Texel choice, not hole.
- Rule: **NÃO REABRIR NESTA FASE.** Document, reproduce, do not "fix by
  reconstruction".

### 6.2 Other known limits (frozen, not LOD2 blockers)

- Temporal popping: pop 2,997 px measured (`PHASE_REPORT_PERSISTENCE_LOD1.md`);
  determinism 8/8; rampa acceptable. No per-frame popping test (audit row 12
  NOT PROVEN) — LOD2 must not rely on LOD1 popping being zero.
- Representation loss above surface: deliberate (caves unresolved, surface
  band dominant rule); documented, not bounded (audit row 8 PARTIAL).
- Calibrated model is a lower bound (host 0.51–0.79, device v2 0.56–1.21);
  per-unit walk costs pose-dependent 1.6–10x. Frame stages are the decision
  instrument.
- 7x7 detail window disabled; region-file write cost during play unmeasured;
  physical L tap/hold and `CALIBRATE` panel layout not validated on hardware.

---

## 7. Behaviour by preset (frozen)

- SHORT/NORMAL/FAR differ only in `ray_budget` (steps), `ray_fog_distance`,
  `lod_distance`, and section-entry enablement (conditional entry adopted in
  FAR). Game never calls the test setters.
- FAR: fog 96, 240 steps shipping, post-fog cap active, occupancy skip active.
- Climbing rays (`ry > 0`) exempt from post-fog cap by design (UNLOADED
  samples sky; capping would paint haze where sky belongs).
- `lod_enabled` OFF reproduces pre-LOD exactly (ray stops in haze leaving
  window, never sky) so A/B compares the same question.

## 8. Behaviour by resolution (frozen)

- Shipping 240x240; 176x176 and 160x160 supported via `voxel_renderer_set_size`
  / pause-menu RENDER SIZE. Post-fog savings stable −11..−15% across
  240²/176²/160² (HISTORICAL quantification). No resolution-specific LOD1
  logic; pixel/box counts scale, predicates do not.

## 9. Frozen decisions

1. LOD1 derives from seed + coordinates, never from resident window.
2. 2x2x2 cell, 7x7 cache, 810,088 bytes, one-chunk-per-step streaming.
3. Occupancy skip, post-fog cap, frame-column cache, water resume: ON.
4. Probe cache, incremental index, vertical skip prototype: OFF.
5. `MAX_FOG` 1.00; texture distance == fog distance; cache edge invisible
   by construction, not by tuning.
6. `MINENANO_TESTING` instrumentation never ships (ARM grep gate).
7. 1 px occupancy-skip is debt, not a bug to fix here.
8. Full-suite re-run in a quiet window is required before release but does
   not unfreeze the architecture above.

## 10. Rules for not reopening LOD1

- After this baseline, do NOT: alter LOD1 derivation, section skip,
  section-entry, post-fog cap, water resume, handoff, DDA, fog law,
  cache size, streaming order, or edit overlay to "help LOD2".
- If LOD2 design "requires" an LOD1 change: STOP, document, do not change.
- Visual diffs ≤1 px at grazing horizon with same cell/face/distance are
  presumed §6.1 until proven otherwise with a landing map.
- New failures are triaged as: nova regressão / dívida pré-existente /
  falha do ambiente / falha de concorrência (HEAD-worktree check required
  before calling anything a nova regressão).

---

`LOD1 STATUS = FROZEN`
