# LOD1 reach census: which of the 49 chunks can any ray probe

The prune candidate in `docs/LOD1_OPTIMIZATION.md` §6 ("stop generating the
LOD1 chunks no ray can reach") used to claim **5×5 of the 7×7 chunks (51% of
`lod_bytes`)** cover volume the detailed walk already owns. That figure does
not fit the current constants (`LOD1_CHUNK_BLOCKS = 32`, so the cache covers
224 blocks against an 80-block resident window), and a window-relative union
across camera positions cannot measure it anyway — the same slot index names
a different physical chunk at every position. This is the re-measurement
`docs/FPS_OPPORTUNITIES.md` §5 asked for, drawn per position in absolute
chunk coordinates.

**No optimisation has been applied.** Nothing in `src/` changed for this
document; it is a measurement. The instrumented tree lives outside the repo
(`build/lod1-reach/`, gitignored): a copy of `src/` with probe counters
added to `lod.c` only, plus the census harness. Method and verdict below.

## 1. Geometry (static)

* LOD1 cache: 7×7 chunks × 32 blocks = 224×224 blocks, centred on the player
  (`lod_request_window`, `lod.c:254`), clamped at the world border.
* Resident window: 5×5 columns × 16 blocks = 80×80 blocks, centred on the
  player's chunk (`WORLD_CACHE_SIDE`, `world.h:27`).
* Handoff: a ray enters LOD1 only when the detailed walk leaves the resident
  window (`handoff_distant`, `voxel_renderer.c:3603`) — or never, when the
  ray budget (160 steps at FAR) runs out first. The LOD1 walk starts at the
  exit cell and follows a straight ray, so it can never re-enter the convex
  window box. Chunks lying *entirely* inside the window are therefore
  unreachable whenever the window is fully resident; chunks straddling the
  border are reachable (the walk starts in them).

80 blocks = 2.5 LOD1 chunks per side, and 80 < 3×32, so every alignment holds
exactly **2×2 = 4 fully-inside chunks** (centre 2×2 normally; the clamped
corner 2×2 at the world border). 4/49 = **8.2%** of the chunk bytes
(4 × 16 384 = 65 536 of 802 816). The old 5×5 figure would need a 160-block
resident window that does not exist.

## 2. Instrument and sweep

The census copy of `lod.c` marks, per window-relative slot, every
`lod1_probe` / `lod1_chunk_view` call that passes the window check, plus
whether the slot was COMPLETE then (a drained window makes the two masks
identical — the check that the sweep measured a hot cache, not gaps).

Per camera position the harness drains both windows to FULL residency
(world 25/25 columns, LOD 49/49 COMPLETE, 0 pending — asserted, never
assumed), then fires a yaw × pitch fan through the real raycaster
(`voxel_renderer_debug_cast`, handoff included) at the FAR shipping preset
(budget 160, fog 96, section skips on, column-range on, LOD2 off, probe
cache off), in two modes: post-fog cap ON (shipping) and OFF (geometric
reachability). Fan: 96 yaw × 19 pitch (−1.55…1.55 rad, past the 1.30 player
limit so off-axis corner pixels are covered) × `pass_water` 0/1 × camera
heights surface +3/+20/+60 blocks (a buried eye, e.g. inside canopy, is
detected via `world_get_block` and skipped — it hands off nothing).

Positions: 25 interior grid + 8 clamped-edge + 5 chunk-phase sites × offsets
0/8/16/24 inside the 32-block chunk = **152 positions**, seed `0x51ed2701`.
Fan saturation was checked first: 48×9, 96×19 and 192×37 touch identical
slot sets at every site, so the census fan is past saturation.

## 3. Result

| mode | positions fully resident | probes | LOD1 hits | fully-inside slots (min/max) | inside ∩ touched |
|---|---|---|---|---|---|
| cap ON (shipping) | 152/152 | 3 821 145 | 53 911 | 4 / 4 | **0** |
| cap OFF (geometric) | 152/152 | 4 917 176 | 75 783 | 4 / 4 | **0** |

* ~2.56 M rays total (both modes), ~8.7 M LOD1 probes, **zero probes in a
  fully-inside chunk** — at interior, edge and clamped-corner sites, in all
  four chunk phases, with and without the fog cap.
* Non-COMPLETE probes (`gaps`) = 0 at all 152 positions: the cache was hot
  everywhere, so no touch is a streaming artefact.
* Slots touched per position: 36–45 of 49 (edge sites touch fewer — rays
  leave the finite world instead of handing off). The absolute-chunk union
  is 716/729; the 13 never-touched chunks are map corners no camera
  approached, not a prune signal — pruning is window-relative by
  construction.

## 4. Verdict for the docs

The prune target is **4 of 49 chunks (2×2, 8.2% of chunk bytes ≈ 64 KiB,
same share of generation work), never 25 of 49 (51%)**. The 51% figure is
retired everywhere it appears; the mechanism (skip generating/holding the
fully-inside 2×2) is unchanged, still a memory/generation win with zero
image change, still guarded by the equivalence test.

## 5. Adopted (2026-10-05)

Implemented as documented above (`lod_set_world_window` +
`lod_set_prune_enabled`, default ON): suppressed chunks stay REQUESTED with
released cells, probes answer UNKNOWN, regeneration is on demand with edits
re-applied. Gate `tests/lod1_prune_gate.c` (fast tier: OFF-vs-ON
byte-identical rays, exact 65,536-byte drop, shift regenerates);
`tests/lod1_reach_census.c` (Deep tier) re-measures this census — §3 above,
with the prune armed — on every run and fails on any interior probe.
