# The cost the profile cannot see: LOD1 chunk generation

**Status:** measured, not changed. This is the largest per-frame cost in the
program that no existing performance number covers, and it is the best
explanation of the reported freeze.

**Why it was invisible.** The device's `PERFORMANCE CALIBRATION` screen measures
whole `voxel_renderer_draw` calls and nothing else — its two frame stages are
the only device measurements in the project. Everything below happens in the
*frame loop around* the draw: `src/main.c` runs a fixed-step loop that calls
`game_update` and `game_load_progress` up to `MAX_SUBSTEPS = 5` times per
rendered frame, and `game_load_progress` calls `game_step_lod`, which streams
one whole LOD1 chunk per call. None of that is in `frame_lod0_ns` or
`frame_lod1_ns`.

## 1. The measurement

`tests/stream_cost_probe.c` times the two streaming steps separately while the
camera walks, and reports per-unit and per-distance figures. HOST numbers.

```text
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -I src/game \
    tests/stream_cost_probe.c src/game/shapes.c src/game/game.c \
    src/game/save.c src/game/world.c src/game/region_store.c \
    src/game/worldgen.c src/game/lod.c src/game/lod2.c -lm \
    -o build/tests/stream_cost_probe.exe
./build/tests/stream_cost_probe.exe 30 2
```

```text
frames 557433, 30.0 s wall
step                      calls     worked   total ms    mean ms   worst ms
game_update              557433     557433      251.5     0.0005        8.5
world_stream_step        557433      57754    11332.5     0.0203        2.0
lod_stream_step          557433        480    18345.7     0.0329      133.2
combined streaming 29678.2 ms of 30000.0 ms wall (98.9%), worst single step 133.2 ms
walked 1115 blocks (37.2 blocks/s); LOD1 chunks per 100 blocks walked: 43.1
```

Read the **worked** column, not `calls`: most calls are no-ops. The per-unit
figures are total ÷ worked:

| step | units that did work | total | **per unit** | worst single unit |
|---|---:|---:|---:|---:|
| `world_stream_step` | 57,754 | 11.3 s | **0.196 ms** | 2.0 ms |
| `lod_stream_step` | 480 | 18.3 s | **38.2 ms** | **133.2 ms** |

**One LOD1 chunk costs 38.2 ms on the host, with a worst case of 133.2 ms.** A
world streaming unit — a section read, a section generation, a column write, or
a column relight — costs 0.196 ms. The two are called from the same place, once
per substep, and they are three orders of magnitude apart.

Reproduced twice with the same shape (38.2/133.2 and 39.7/154.3 ms).

### How often it fires

**43.1 LOD1 chunks per 100 blocks walked** on a straight diagonal walk. The
geometry explains it: a chunk is 32x32 blocks (`LOD1_CHUNK_BLOCKS`), the cache
is 7x7 (`LOD1_CACHE_SIDE`), and `lod_request_window` re-centres once the player
leaves the inner 5x5 window — so a shift happens every **32 blocks**. A
diagonal walk shifts both edges at once, invalidating about 13 of the 49 slots.
A straight walk would be about half that.

So: **~1.6 seconds of LOD1 generation per 100 blocks walked, on the host**,
delivered one chunk per `game_load_progress` call and therefore **up to five
chunks per rendered frame**.

### Corroboration

`tests/playtest_session.c` drives a scripted session through the real chain at a
player's pace and reports the slowest frame it saw. On the `build` scenario:

```text
[build f 1352] slowest frame: 125.0 ms at frame 11
```

A 125 ms frame at a realistic walking pace, in a harness that has no idea LOD
generation exists. The two measurements agree.

## 2. What that is on the device

Not measured. The projection, stated as a projection: the work is ALU- and
branch-bound worldgen, where the tree's own host-to-device ratios run 4x to 13x.
At 4x, **one chunk is ~150 ms**; at 13x, ~500 ms. Five per frame is 0.75–2.5 s.

That is the reported symptom exactly — *"depois de uns 5-6 mins, andando"* — and
it needs no exotic cause: walking is what moves the LOD window, and moving the
LOD window is what generates chunks.

## 3. Where the work is

`lod_stream_step` (`src/game/lod.c:289`) picks the nearest pending chunk and
calls `generate_chunk` (`lod.c:247`), which walks
`LOD1_CHUNK_CELLS = 16 x 64 x 16 = 16,384` cells. Each cell calls
`lod1_derive_cell` (`lod.c:69`): four `worldgen_surface_height` evaluations, and
for surface-straddling cells up to two `dominant_of_layer` calls, each of which
is up to eight `worldgen_block_at` (`worldgen.c:1181`).

So one chunk is at least **65,536 `worldgen_surface_height` evaluations**, and
more where terrain crosses a cell boundary. `worldgen_surface_height` is three
`fbm2` evaluations (`worldgen.c:126`), and `worldgen_biome_at` calls it again
(`worldgen.c:178`) — the same height is computed for the same column by both.

## 4. What is *not* the problem

Measured, so it can be crossed off:

| sector | measured | verdict |
|---|---|---|
| fixed-step simulation | `game_update` **0.0005 ms** per substep, worst 8.5 ms | negligible |
| world streaming | 0.196 ms per unit, worst 2.0 ms | negligible per unit |
| autosave | one tick cost 197 ms host in one run, single-digit ms in another | rare, not per-frame |
| memory | 3,636 KiB resident against a 64 MB budget | no pressure |

The earlier LOD2 finding (`docs/DEVICE_FREEZE_FINDINGS.md` §1) was the same
class of defect — a cache generated for a renderer that never reads it — and is
fixed. LOD1 is *used* at the FAR preset, so it cannot simply be switched off;
it has to be made to cost less per frame.

## 5. Candidate fixes, none applied

Ranked by (expected gain)/(risk). **None of these is implemented** — the phase
this report belongs to was explicitly forbidden from touching LOD.

1. **Generate at most one chunk per rendered frame, not per substep.** The frame
   loop calls `game_load_progress` up to five times; each call streams a chunk.
   Moving the LOD step out of the substep loop and into the once-per-frame path
   divides the per-frame LOD cost by up to five, with **no change to `lod.c` and
   no change to the image** — the same chunks are generated, just not five in one
   frame. This is a `main.c`/`game.c` change, not a LOD change.
2. **Budget the step by time.** Have `game_step_lod` check elapsed time and skip
   if the frame has already spent its budget. Same idea, adaptive.
3. **Make `generate_chunk` cheaper.** The obvious duplication is
   `worldgen_surface_height` computed per cell and again per biome query; a
   per-chunk column-height cache would remove most of the 65,536 evaluations.
   This touches `lod.c` and needs the byte-identity gate.
4. **Do not generate chunks no ray can reach.** Already listed as open in
   `docs/LOD1_OPTIMIZATION.md` §6, and it is a memory win there — here it is
   also a time win, because a 7x7 cache holds 49 chunks of which the corners are
   beyond any ray's reach.

## 6. Reproducing

`tests/stream_cost_probe.c` is standalone and writes nothing into `src/`. It
leaves a region file in the working directory; run it from `build/`.
