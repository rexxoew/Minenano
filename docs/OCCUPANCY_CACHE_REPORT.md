# Conditional occupancy cache — adopted, and what it is actually worth

**Status:** ADOPTED, default ON, behind `voxel_renderer_set_occ_cache`.
Correctness proven; value measured small and reported as small. This is the
first change to the detailed walk in a while that is bit-exact by construction,
and the honest headline is that **it is worth about 1% of the frame** — it is
not the frame-rate fix, and it must not be filed as one.

Measured 2026-09-28 on the build machine, tree at `194f5e9` plus uncommitted
work from another front (see §7). All timing is HOST; no RG Nano number is
claimed.

---

## 1. The change

`cast_impl` evaluated this on **every DDA iteration** of the detailed walk:

```c
const int skipping = section_skip &&
                     view.section_empty != NULL &&
                     view.section_empty[y >> 4] != 0;
```

A shift, a pointer dereference and an L1 byte load, on each of the
0.55 M – 1.76 M cells a FAR frame walks.

The answer can only change when the cell's section changes. The section is the
pair *(column, `y >> 4`)*: `y >> 4` moves only on a Y step, and the column only
on a re-resolve. The loop already visits every one of those events, so the flag
is now kept in a register and refreshed there — `OCC_REFRESH()` — at exactly:

| refresh site | why |
|---|---|
| before the loop | the cell the walk starts or resumes on |
| Y step crossing `y & 15 == 0/15` | the only ordinary step that moves `y >> 4` |
| chunk re-resolve (`blocks = view.blocks`) | new column, new occupancy table |
| section-skip jump | lands one cell past the section face |
| section-entry simulation jump | lands at the section exit |
| both per-voxel vertical-skip adoptions | see §6 |

Same cells, same skips, same hit: the frame is unchanged **by construction**, and
§3 proves the construction rather than asserting it.

## 2. Why it is worth less than it looks

The instruction mix says one L1 load plus two integer ops removed per cell,
against a device cell that the profile prices at 28.37 ns — about 34 cycles on
the A7. That arithmetic suggests several percent. It is wrong, and the project
already has the evidence that it is wrong: removing the per-cell index rebuild
(six integer ops, a comparable amount of work) measured **−0.118 ms, 0.4%, with
the sign flipping in 4 of 12 scenes** (`docs/LOD0_CAST_OVERHEAD_REPORT.md`). A
loop that does not care about six integer ops per cell does not care about four
either. What is left is the load, and the host hides it.

## 3. Correctness — `tests/occ_cache_gate.c`

`occcachegate passed (492 draws, 0 stale)`, on the shipping configuration
(section skip on, LOD1 skip on, distant level on, FAR budget, 240x240, HUD off):

- **216 synthetic rays** (`voxel_renderer_debug_cast`, cache off vs on) over
  eight scenes, including rays aimed at a section face, the two grazing
  directions, and near-vertical climbs and descents: 0 failures — same hit, same
  block, same face, same distance, same landing cell.
- **12 preview scenes, whole frames**: **0 differing pixels** in every scene.
- **Identical mechanism, not just identical picture**: `cells[0]` and
  `section_skips` are equal to the unit in all twelve
  (e.g. `water 1,760,513 -> 1,760,513`, `skips 70,996 -> 70,996`). A removed or
  added skip would show here even on a pose where the frame happened to agree.
- **The invariant**: with `voxel_renderer_set_occ_check(1)` the walk re-derives
  the flag from the section table every iteration and counts a disagreement in
  `LodStats.occ_stale`. **0 over 480 additional draws** — 12 scenes × 8 yaws ×
  5 pitches, from −0.90 to +0.90 rad pitch.

The third and fourth gates are the ones that matter. A stale *set* flag is not a
slow frame, it is a hole in the image: the ray would walk through solid blocks.
The frame comparison only samples poses; the counter checks the bookkeeping
against the data on every iteration of every draw.

The **off** arm is not an approximation of the old renderer — the per-iteration
expression is reproduced verbatim, so the A/B is a byte-identity test against
the pre-change code.

## 4. Measurement

### 4.1 Whole frames, interleaved (`tests/occ_cache_bench.c`)

Alternating the two states block by block, 9 repetitions × 12 frames, median of
the per-repetition differences — the method `tests/lod_benchmark.c` uses,
because a single "all off then all on" pass cannot resolve this size of effect
against this machine's drift.

```text
mean over 12 scenes: -0.308 ms (-1.45% of 21.25 ms)
scenes faster with the cache: 9 of 12
```

| scene | median | % of frame | cells (lod0 + lod1) |
|---|---:|---:|---:|
| down | +0.032 ms | +0.22% | 726,303 + 0 |
| sky | +0.020 | +0.12% | 499,052 + 254,550 |
| flat | −0.132 | −0.62% | 1,124,739 + 569,863 |
| low | −0.307 | −1.40% | 656,856 + 805,172 |
| far | −0.229 | −1.58% | 245,285 + 634,660 |
| high | −0.146 | −0.85% | 396,952 + 678,893 |
| water | −2.325 | −4.95% | 1,760,513 + 802,502 |
| seam | −0.158 | −0.75% | 725,783 + 573,894 |
| region | −0.316 | −1.48% | 628,847 + 639,481 |
| worldgen | −0.457 | −2.43% | 633,186 + 690,275 |
| border | −0.203 | −0.99% | 669,750 + 453,591 |
| descending | +0.532 | +2.60% | 802,066 + 257,739 |

### 4.2 Traversal only, in nanoseconds per cast

The frame A/B is noisy: the per-repetition deltas swing by ±3–7 ms on a ~21 ms
frame, 15–30× the effect. So the same pair was measured a second way, with the
real raycaster called directly — no shading, no sky, no framebuffer, no HUD —
over a 1,600-ray fan built from the draw loop's own camera basis, 300 passes per
block, 9 repetitions. Each block runs 480,000 casts, which is long enough for the
machine's drift to average out *inside* the block instead of landing on one arm.

```text
median -4.14 ns/cast   (mean -3.55 ns/cast)
```

| scene | ns/cast off | on | median delta |
|---|---:|---:|---:|
| down | 173.0 | 156.4 | −0.18 |
| sky | 303.1 | 283.3 | −9.21 |
| flat | 366.0 | 389.7 | −11.76 |
| low | 329.2 | 345.7 | +10.27 |
| far | 238.5 | 215.5 | −11.11 |
| high | 254.7 | 279.3 | −5.11 |
| water | 685.1 | 666.3 | −18.83 |
| seam | 295.9 | 304.9 | +5.11 |
| region | 317.0 | 308.1 | +2.12 |
| worldgen | 270.5 | 253.1 | −3.16 |
| border | 404.2 | 322.0 | +7.43 |
| descending | 306.0 | 297.8 | −8.12 |

**Two independent runs of this harness gave −4.84 and −4.14 ns/cast** (means
−4.76 and −3.55). That reproducibility is the reason this change is adopted and
the index-incremental one was not: there, the only evidence was a single
frame-level median inside the noise floor.

Cross-check: −4 ns on a cast of ~369 ns (21.25 ms ÷ 57,600 rays) is −1.1% of the
frame, and the frame A/B independently measured −1.45%. The two harnesses agree.

### 4.3 What that is on the device

Not measured. The projection, stated as a projection: the removed work is a
fraction of the traversal term, and traversal is a *larger* share of the device's
frame (83.7%, `docs/FPS_OPPORTUNITIES.md` §1) than of the host's, so the same
relative saving on the walk is worth proportionally more there — of the order of
**1–3% of a 67 ms frame, i.e. 0.7–2 ms.** The device is in-order and the host is
not, so the true figure could be larger; the device's `PERF OVERLAY` frame-ms
reading against the calibration screen is the instrument that settles it, and
`voxel_renderer_set_occ_cache` exists so the A/B can be run there without a
rebuild.

**For scale:** dropping the render resolution from 240 to 176 is −22.8 ms of a
49.3 ms modelled frame (`docs/FPS_OPPORTUNITIES.md` §2A). This change is 0.7–2 ms.
The two are not in the same conversation.

## 5. Decision

Adopted, default ON.

- It cannot change the frame (492 draws, 0 differing pixels, 0 stale flags).
- It cannot be *more* work: the per-cell read is replaced by a read at section
  transitions, and transitions are a strict subset of cells.
- The sign of the effect is confirmed twice by an independent harness, not once
  by a median inside the noise.
- The magnitude is ~1% on the host and unmeasured on the device.

If the device A/B comes back at zero, the switch makes it a one-line revert and
the counter `occ_stale` stays as the regression guard for the refresh sites.

## 6. A bookkeeping defect this phase had to fix first

`lod0_vertical_skip_enabled` (the rejected per-voxel vertical skip, default 0)
adopts a simulated position at two sites without clearing `ent_valid`. That was
harmless while `ent_valid` only suppressed an optimisation. It is not harmless
for a cached occupancy flag: the simulated position can sit in a different
section *or a different column*, and a stale "all air" would let the ray pass
through solid blocks. Both sites now set `ent_valid = 0` and call
`OCC_REFRESH()`, and the dead division prototype below them carries a comment
saying that its four adoption sites would need the same treatment if the `0 &&`
guard were ever flipped.

## 7. Reproducing

```text
# correctness gate (fast); sweep=0 skips the 480-draw pose sweep
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
    -I include -I src/game -I src/renderer \
    tests/occ_cache_gate.c tests/preview_scenes.c src/game/shapes.c \
    src/game/game.c src/game/save.c src/game/world.c src/game/region_store.c \
    src/game/worldgen.c src/game/lod.c src/game/lod2.c src/game/calib.c \
    src/renderer/sky.c src/renderer/voxel_renderer.c -lm -o build/occ_cache_gate.exe
./build/occ_cache_gate.exe assets/minenano-atlas.ppm all 240 1

# frame A/B + traversal-only micro A/B
zig cc ... tests/occ_cache_bench.c ... -o build/occ_cache_bench.exe
./build/occ_cache_bench.exe assets/minenano-atlas.ppm all 240 9 12
```

Both harnesses write nothing into `src/`. The benchmark creates a region file
under the working directory; run it from `build/` or move the file afterwards.

**Note on the tree state.** The whole-tree measurement was taken while another
front was concurrently removing the mobs module (`src/game/mobs.[ch]`,
`tests/test_mobs.c` deleted, `game.c`/`game.h`/`main.c` edited). The first bench
run was invalid because it started mid-edit; the figures in §4 are from a
re-run after the tree compiled cleanly again, and the gate was re-run on that
same state. `src/renderer/voxel_renderer.c` and `.h` were not touched by that
front.
