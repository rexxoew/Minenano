# Performance: three levels of evidence, kept apart

**Status:** two **real RG Nano sessions** exist, both captured on the device on
2026-09-25 by the `START` → `CALIBRATE` screen: §2.1–§2.4 are the first, §2.5 is
the second and is the one to use. Everything about *when to trust which number*
still applies, and the host and device figures are never mixed.

> **`CALIBRATE` is not a game feature.** The pause-menu entry was removed, and
> there is no calibration screen, button or flow in the shipping game; the
> `START` → `CALIBRATE` path named throughout this document is the *historical*
> provenance of the numbers below, not a procedure available today.
> `src/game/calib.c` and the renderer's `voxel_renderer_calibrate_*` stages
> survive as harness code — they are what a debug build or a benchmark tool
> links to re-measure the device — and they are excluded from the ARM shipping
> build. See §1 for what that means when re-measuring.

Read the first session in two parts. Its **two whole-frame times and the resident
figure are measurements** and stand (§2.1). Its **per-unit costs for the three
walk stages are not usable** — that profile was written with the stage setup
inside the timed region, and §2.3 records both that defect and the fix that now
prevents it. Those costs have been **superseded by the v2 file** of §2.5, which is
the profile to apply and the one §4 quotes.

And read §2.5 for what neither profile can do: the walk stages' `ns/unit` depends
on the camera pose by 1.6x, 2.2x and 8.1x, so a per-unit cost is a property of a
pose as much as of the machine. The frame stages are the measurement; the per-unit
costs are inputs to a model with a known and now-measured weakness.

| Level | What it produces | What it may be used for | What it may never be used for |
|---|---|---|---|
| **Device** | per-unit costs and whole-frame times measured on the handheld | everything it covers | — |
| **Host** | wall-clock frame times on the build machine | relative comparisons, regressions, A/B of a renderer change | any statement about the device |
| **Calibrated model** | host work counters × device per-unit costs | ranking configurations, estimating a device frame | being reported as a measurement |

The mistake this structure is designed to prevent is the middle row being
quietly promoted into the last one, and the first real device run showed the
opposite failure is just as easy: a harness defect that **invalidated three of
the device's own per-unit figures**, and a first fix that only diluted it instead
of removing it. §2.3 records both.

---

## 1. The instrument: `START` → `CALIBRATE`

`src/game/calib.c` plus the renderer stages in `src/renderer/voxel_renderer.c`.
Each stage runs until it has spent a fixed **wall-clock budget** (400 ms)
rather than a fixed loop count, because the device's speed is the unknown being
measured. The screen is driven from the frame loop in 12 ms slices so it stays
responsive and can be cancelled with `B`; on completion it writes
**`nano_profile.txt`** into the save directory, next to `world.dat`.

**Re-measuring today.** The screen that drove this is gone from the game, so the
path back to a device profile is: build a debug/harness binary that links
`src/game/calib.c` and calls `calib_begin` / `calib_service` /
`calib_write_profile` (the shape `tests/test_calib.c` uses), run it on the
handheld, and copy `nano_profile.txt` off. The stages themselves are unchanged
and still measured by `tests/lod_cost_audit.c` and `tests/pose_sweep.c` on the
host. What is **not** available any more is a way to start the measurement from
inside a normal game session.

| Stage | Unit | What the number means |
|---|---|---|
| INT MATH | iteration | a dependent integer chain |
| FLOAT MATH | iteration | a dependent float chain shaped like a DDA step |
| MEMCPY | byte | `memcpy` out of a 64 KiB buffer |
| MEM SCAN | byte | summing the same buffer, one scalar byte per iteration |
| PIXEL FILL | pixel | one store through the frame's pixel path |
| SHADE PIXEL | pixel | one `shade()` call: light, fog, clamps |
| TEXTURE | texel | one atlas fetch plus the cutout alpha read |
| WORLD LOOKUP | lookup | one `world_get_block`: bounds, column resolve, section, read |
| LOD PROBE | probe | one distant cell probe, occupancy flag included |
| DDA STEP | cell | one detailed DDA step, index rebuild included |
| CAST RAY | ray | one real `cast()` call, traversal only |
| SECTION SKIP | jump | one empty-section jump's arithmetic |
| ENTRY TEST | test | one section-entry vertical interval test (loads, band, exit mults) |
| WATER BLEND | blend | one water back-surface blend (`lerp_rgb` at `WATER_BLEND`) |
| FRAME LOD OFF / ON | frame | one whole `voxel_renderer_draw` with the distant level off / on |

**Rule zero: a stage's setup runs outside the timed region.** The clock wraps the
measured work and nothing else — the renderer's direction fan and frame probe are
built by `voxel_renderer_calibrate_prepare`, which the caller must invoke *before*
it reads its clock, and the buffer fill for the pure stages happens the same way.
`voxel_renderer_calibrate` **refuses to measure a stage that was not prepared for
it**, so the rule is enforced by the call graph instead of by a comment. §2.3 is
what happens when it is only a comment: breaking this rule produces a number that
looks fine and is wrong, which is the one defect a measurement screen cannot
detect about itself. `tests/test_calib.c` asserts the refusal.

The file carries, with the timings: `profile_version`, the resolution the frame
stages ran at, the seed, the per-stage budget, and **everything needed to
interpret a frame time** — `render_dist` *and* the numbers behind it (`steps`,
`fog`, `lod_distance`, `section_skip`), the camera pose (`pose_x/y/z`,
`pose_yaw`, `pose_pitch`) and `resident_kib`. The frame time is the one number
that cannot be read without its configuration: the same renderer at SHORT and at
FAR differs by more than a factor of two on the device. The concrete numbers are
recorded as well as the preset name, so a harness that overrides the ray budget
cannot be filed as a run of the shipping configuration.

A stage that cannot run is written as **unavailable**, never as a zero — a zero
would become a free primitive in the model. `tests/test_calib.c` asserts both
directions.

---

## 2. The RG Nano, measured

2026-09-25, 240x240, 400 ms per stage, `resident_kib` **3,568 KiB (3.5 MiB)**.
The profile itself is kept in the repository as
`docs/nano_profile-rg_nano-2026-09-25.txt`, including the trailing `#` block that
records the work behind every value — that block is what makes each figure
checkable by division rather than by trust. It was the **first** device
measurement in this repository, and every DEVICE number in §2.1–§2.4 comes from
it; §2.5 is the second session, and it is the one whose per-unit costs are usable.

### 2.1 Whole frames — the headline

| | RG Nano | FPS |
|---|---:|---:|
| FRAME LOD OFF | **57.82 ms** | **17.3** |
| FRAME LOD ON | **89.30 ms** | **11.2** |

**LOD1 costs the device +31.48 ms per frame, +54%, taking it from 17.3 to 11.2
FPS** at the render distance and pose the screen was run under. Both frame
stages are whole `voxel_renderer_draw` calls, so this figure is a measurement
and not a model output. This is the answer to the question the whole phase
existed to ask, and it is worse than the host's +35% (`relief`,
`docs/LOD1_PERFORMANCE.md` §5) — the distant walk is a larger share of the
device's frame than of the workstation's.

The device is below the 30 FPS budget **with the distant level off**, so the
frame-rate problem is not LOD1 alone: 57.8 ms is the base renderer at that
configuration. 30 FPS is 33.3 ms, so the gap to the target is **24.5 ms — 42% of
the current frame — before the distant level is switched on at all**. With it on
the gap is 56.0 ms, of which LOD1 is +31.5 ms and the base renderer 24.5 ms. Both
have to come down, and neither decision may rest on a figure from the invalid
walk costs (§2.3).

### 2.2 Per-unit costs

| Stage | RG Nano | Host (same code) | ratio |
|---|---:|---:|---:|
| INT MATH | 11.75 ns/iter | 2.67 | 4.4x |
| FLOAT MATH | 21.51 ns/iter | 2.27 | 9.5x |
| MEMCPY | 0.685 ns/byte | 0.026 | 26x |
| MEM SCAN | 4.563 ns/byte | 0.061 | 75x |
| PIXEL FILL | 18.31 ns/pixel | 1.53 | 12x |
| SHADE PIXEL | 88.63 ns/pixel | 2.75 | 32x |
| TEXTURE | 60.70 ns/texel | 2.61 | 23x |
| WORLD LOOKUP | 179.43 ns/lookup | 4.59 | 39x |
| LOD PROBE | 104.58 ns/probe | 4.75 | 22x |
| DDA STEP | 31.06 ns/cell \* | 1.89 | 16x |
| CAST RAY | 4355.8 ns/ray \* | 87.2 | 50x |
| SECTION SKIP | 569.14 ns/jump \* | 8.61 | 66x |
| FRAME LOD OFF | 57.82 ms | 10.36 ms | 5.6x |
| FRAME LOD ON | 89.30 ms | 12.88 ms | 6.9x |

`*` — **not usable.** These three were timed with their setup inside the clock
(§2.3), so they are in the table because the profile contains them, not because
they mean anything. They have since been **replaced by the v2 file** (§2.5), whose
walk costs are the ones to use; this table stays as the record of the first
session.

Two things to read out of this table:

- **The per-primitive ratios (4–75x) overstate the device's disadvantage; the
  frame ratio does not.** The device is only 5.6–6.9x slower over a whole frame
  than the workstation. The reason is that a standalone microbenchmark is a good
  model of an in-order Cortex-A7 and a poor model of a wide, out-of-order
  desktop core: on the host the isolated loop runs several times faster than the
  real interleaved loop, so the ratio is mostly measuring the host's optimism.
  That asymmetry is the argument for calibrating on the device instead of
  extrapolating from a PC.
- **`MEM SCAN` at 4.56 ns/byte is a scalar-loop figure, not a memory bandwith
  figure.** 4.56 ns/byte is about five cycles per byte, which is what the loop
  as written costs (one load, one add, a compare and a branch per byte); it says
  nothing about what the DRAM can do. The label is deliberately the loop.

### 2.3 The defect this run exposed, and the fix that was not one

The defect was found by comparing the device's own numbers against each other:
**569 ns for one empty-section jump on a Cortex-A7** is not the cost of the
handful of multiplies and divides a jump performs.

The cause was setup inside the timed region. The walk stages called
`sinf`/`cosf` to build a ray direction — four transcendentals per measured *ray*,
and once per measured *jump* — while the frame loop builds its directions from an
affine screen recurrence, four transcendentals per *frame*. The clock that
produced the profile wrapped the whole stage, so the preparation was counted as
the operation.

The first attempt at a fix moved the fan to the top of the chunk. That is **not a
fix**: the timer belongs to the caller, so whatever a stage does first is still
inside it. It diluted the error from once per ray to once per 32 rays, by an
amount small enough to be invisible on the host — the residual moved CAST RAY
from 87.2 to 88.4 ns and DDA STEP from 1.889 to 1.884 ns/cell, about 1%.

| Stage | pre-dilution (host) | after dilution (host) | the device's v1 file |
|---|---:|---:|---:|
| DDA STEP | 3.90 ns/cell | 1.889 | **31.06** (reported) |
| CAST RAY | 154.2 ns/ray | 88.4 | **4355.8** (reported) |
| SECTION SKIP | 25.9 ns/jump | 8.58 | **569.1** (reported) |

The device's figures come from the per-unit version, because the profile was
captured before either change. They are therefore **invalid for decisions**, not
merely conservative — and how far off cannot be recovered from the file, because
it depends on how expensive a transcendental is on the Cortex-A7 relative to the
arithmetic around it, and that ratio is not in the profile.

**The two frame stages are unaffected.** They measure the real draw path, so §2.1
stands. What §4.2 shows is that the model built on the contaminated per-cell cost
is not the benign thing an earlier revision of this document assumed it was.

The fix that holds is structural. `voxel_renderer_calibrate_prepare` now does all
of it — the direction fan, the frame probe, the buffer fill — and the caller
invokes it **before** reading its clock; `voxel_renderer_calibrate` returns 0 for
a stage that was not prepared, so an unprepared stage is written as unavailable
instead of as a wrong number. `profile_version 2` is the first format that
guarantees the split, and `tests/automated_benchmark.c` warns loudly when it is
handed a v1 file.

One thing the same audit did **not** find, recorded because it was the next
suspect: the frame stages copy the whole `Game` — 4,208 bytes — to suppress the
calibration panel, and that copy was inside the timed region too. It costs about
**2.9 µs on the device** (4,208 × 0.685 ns/byte), which is 0.005% of a 57.8 ms
frame. It has been moved out for the same reason as everything else, but it never
distorted the headline numbers.

Re-running `START` → `CALIBRATE` takes about ten seconds. That has since been done
and §2.5 is what came back — including one thing §2.3 does not explain, which is
why §2.5 exists at all.

### 2.4 What each render distance costs

The distant level is only reachable through fog farther than the detailed
window. The window is 80 blocks across (5x5 chunks); the presets are 9, 15 and
96 blocks of fog. So at SHORT and NORMAL there is almost no handoff, and LOD ON
and LOD OFF are the same frame:

| Preset (fog) | distant off | distant on | LOD1 cost |
|---|---:|---:|---:|
| SHORT (9 blocks) | 33.98 ms (model) | 34.31 ms (model) | +0.33 ms |
| NORMAL (15 blocks) | 47.10 ms (model) | 47.95 ms (model) | +0.84 ms |
| FAR (96 blocks) | 52.11 ms (model) / **57.8–67.0 ms (measured)** | 89.20 ms (model) / **89.3–95.7 ms (measured)** | **+28.6 to +31.5 ms (measured)** |

Means over the ten scenarios, computed with the **v2** device costs on the
device's own world (§2.5). The measured column is the two device sessions, which
ran at different poses and therefore do not agree with each other to better than
±16%: the SHORT and NORMAL cells are the only frame times in this document that
are model and not measurement, and they are labelled as such in the cell.

Two readings, and the second is the one to keep:

- Ordering the presets on model numbers is sound, because the traversal work
they differ in is the term the model is strongest on.
- At SHORT and NORMAL there is effectively **no distant level to pay for**
  (+0.3 to +0.8 ms): the fog ends before the handoff distance, so LOD ON and LOD
  OFF are the same picture at the same cost. The distant level is a FAR-preset
  cost.

What the empty-section skip buys at the same costs, on the same world, for the
`idle` scene with the distant level off: **51.71 ms with it on against 70.80 ms
with it off — 19.09 ms, 27% of the frame.** It is the largest single win known to
exist in this renderer, it is already shipping, and it is the yardstick any
further traversal work has to beat.

### 2.5 The second session — `profile_version 2`

Captured on the device on 2026-09-25 after the §2.3 fix, and kept in the
repository as `docs/nano_profile-rg_nano-2026-09-25-v2.txt`. It is a **different
session at a different pose**, so nothing in it is a before/after of §2.1: the
screens ran from wherever the player was standing.

| | this session | the first session (§2.1) |
|---|---:|---:|
| FRAME LOD OFF | **67.04 ms** (14.9 FPS) | 57.82 ms (17.3) |
| FRAME LOD ON | **95.65 ms** (10.5 FPS) | 89.30 ms (11.2) |
| LOD1 cost | **+28.61 ms (+42.7%)** | +31.48 ms (+54%) |
| frame measured at | FAR, 240 steps, fog 96, skip on, pose (423.6, 91.6, 444.0), yaw 26.55, pitch −0.10 | pose not recorded — the key existed only from v2 onward |
| resident | 3,636 KiB | 3,568 KiB |

Two sessions, two poses, two LOD1 costs, and the conclusion is the same in both:
**the distant level costs the device roughly +29 to +31 ms, and the handheld is
below 30 FPS with it switched off.** At this session's pose the gap to 33.3 ms is
**33.7 ms — half the frame — with the distant level off.**

#### The clean per-unit costs

| Stage | v1 file (§2.2) | v2 file | change |
|---|---:|---:|---:|
| INT / FLOAT MATH | 11.75 / 21.51 | 11.99 / 21.31 | — |
| MEMCPY / MEM SCAN | 0.685 / 4.563 | 0.676 / 4.378 | — |
| PIXEL FILL | 18.31 ns/pixel | 18.29 | −0.1% |
| SHADE PIXEL | 88.63 ns/pixel | 92.20 | +4.0% |
| TEXTURE | 60.70 ns/texel | 61.08 | +0.6% |
| WORLD LOOKUP | 179.43 ns/lookup | 236.67 | +32% |
| LOD PROBE | 104.58 ns/probe | 98.69 | −5.6% |
| DDA STEP | 31.06 ns/cell | 28.37 | −8.7% |
| CAST RAY | 4355.8 ns/ray | 4413.1 | +1.3% |
| SECTION SKIP | 569.14 ns/jump | 239.75 | −58% |

The interesting rows are the last two, because they **contradict each other**: a
1/512th share of one direction fan cannot explain a 58% drop in the section
stage, and the cast stage did not move at all. So §2.3 is not the whole story for
those two, and the missing variable is the pose.

#### The walk costs are pose-dependent, and by how much

The unit counts of the walk stages are loop counts, not work counts, and the work
per iteration depends on where the camera is pointing. Measured on the host over
96 poses (4 heights × 6 yaws × 4 pitches, `DDA STEP`, `CAST RAY` and
`SECTION SKIP` at 240x240, FAR):

| Stage | minimum | maximum | **spread from the pose alone** |
|---|---:|---:|---:|
| DDA STEP | 1.564 ns/cell | 2.455 | **1.57x** |
| CAST RAY | 34.4 ns/ray | 276.9 | **8.05x** |
| SECTION SKIP | 7.0 ns/jump | 15.6 | **2.23x** |

The tool is `tests/pose_sweep.c` and its header carries the build line; it is not
part of `tests/run.sh` because ninety-six poses take minutes. The figures are HOST
numbers, and the *ratio* is the finding: it is a property of the stages' code —
loop counts standing in for work counts — and of nothing about this machine.

The table is one sweep. A second run of the same tool on the same machine gave
**1.78x / 10.10x / 2.04x**, so the individual figures move by about a third run to
run, as host microbenchmarks on this machine do. Read the finding as **"the walk
costs swing by one to two orders of magnitude with the pose"** rather than as
three precise ratios, and note that the direction of the error is whichever way the
model's pose happens to sit relative to the device's.

So a walk stage's `ns/unit` is a property of the **pose** as much as of the
machine, and the 2.37x between the two sessions' section figures is fully
explained by the two poses without any appeal to the defect. That is why the pose
is recorded in the profile, and it is also the limit of the per-unit approach:
the profile now pins the *point* in a 1.6-8x range instead of leaving it unnamed.

**The consequence for the model is named, not hidden:** it applies one pose's
per-cell cost to a host run at another pose, which is a systematic error of the
same order as the spread. It is a plausible explanation for the model's own
spread below.

#### The model, scored against this session

Scored on the device's own world (`--seed=profile`), FAR, 240x240, 30 frames x 1
block: **0.56–1.21, median 0.84** across the twenty rows that have a device frame
to be scored against. With the contaminated v1 costs the same run gave 0.82–1.66,
median 1.38.

So the fix moved the model in exactly the direction predicted — the per-cell cost
fell 8.7% and the median ratio moved from 1.38 to 0.84 — and the model is now a
**lower bound on the device as well as on the host**, at the same order as the
host's 0.51–0.79. That is the first time a device claim in this document rests on
a device profile whose per-cell term is usable.

#### Where the device's frame actually goes

Mean of the four model terms over those twenty rows, as a share of the device's
own measured frames:

| Term | share of the device's frame |
|---|---:|
| traversal (cell steps) | **~73%** |
| shading arithmetic (light, fog, clamp, per pixel) | ~6.7% |
| texture fetch | ~2.6% |
| framebuffer store | ~1.3% |
| unexplained by these terms | ~16% |

The traversal share carries the pose caveat above, so read it as a range rather
than a point: at the low end of the spread the traversal term is ~46% of the
frame, and it cannot be more than the whole frame. **The three non-traversal terms
sum to about 11%, and that is an upper bound** — they are priced at pose-independent
costs (`shade`, `texture`, `pixel` are constant across the sweep's scene).

Two decisions follow, and they are the reason this section exists:

1. **Traversal is the target.** At minimum ~46% of the frame, plausibly ~73%. It
   is the only term large enough to close a 33.7 ms gap.
2. **Shading arithmetic and framebuffer writes cannot close it.** Together they
   are ~8% of the frame, so making both free saves at most ~5.4 ms of 67 — the
   plan's third and fourth steps have a ceiling well short of the target, and the
   order "DDA, then shading, then framebuffer" should be read as "DDA, then
   decide whether shading matters".

#### The one lever that scales traversal directly, measured

There is exactly one ray per framebuffer pixel, so the traversal work scales
linearly with the pixel count. Measured on the host with the device's costs
applied, same world, same pose, same preset:

| Resolution | pixels | model, distant off | model, distant on | cells |
|---|---:|---:|---:|---:|
| 240x240 | 57,600 | 51.71 ms | 82.06 ms | 1,537,114 |
| 176x176 | 30,976 | **27.81 ms** | **44.13 ms** | 826,632 |
| 160x160 | 25,600 | **22.98 ms** | **36.44 ms** | 683,078 |

The cells scale with the pixel count to three significant figures (53.8% of the
pixels gives 53.8% of the cells), which is what makes this a lever rather than a
coincidence. **These are model numbers**, and the model is a lower bound, so they
are optimistic; dividing by the median bias (0.84) puts the device at ~33 ms at
176x176 and ~27 ms at 160x160 with the distant level off, against 67 ms today.
That is the shortest known path to 30 FPS, and it costs resolution rather than
horizon — the distant level's +28.6 ms falls with it, to ~13.5 ms at 160x160.

What it is not is free from the LOD1 question: at FAR the distant level does not
replace detailed work, it *extends* the view past the 80-block detailed window,
so **LOD1 is a cost paid for horizon, not a saving**. Whether 33.3 ms or 166
blocks of horizon matters more is a product decision, and it is now a decision
that can be made with device numbers on both sides.

---

## 3. Host numbers, for reference

Same code, build machine (AMD Ryzen 5 4600G, Windows 11, Zig 0.13 `-O2`), 4 ms
test budget, after the §2.3 fix. **HOST numbers**; useful only for the
cross-checks below.

INT MATH 2.67 ns/iter, FLOAT MATH 2.27, MEMCPY 0.026 ns/byte, MEM SCAN 0.061,
PIXEL FILL 1.53 ns/pixel, SHADE PIXEL 2.75, TEXTURE 2.61 ns/texel, WORLD LOOKUP
4.59 ns/lookup, LOD PROBE 4.75 ns/probe, DDA STEP 1.89 ns/cell, CAST RAY 87.2
ns/ray, SECTION SKIP 8.61 ns/jump, FRAME LOD OFF 10.36 ms, FRAME LOD ON 12.88 ms.

`CAST RAY ÷ DDA STEP` is the average ray length at the calibration's pose — a
per-cell figure that disagreed wildly with the per-ray figure would mean one of
the two stages was measuring something else.

---

## 4. The calibrated model

`tests/automated_benchmark.c --target=nano --profile=<nano_profile.txt>`:

```text
model_ns = pixels × (pixel_ns + shade_ns)      a pixel stored and shaded
         + cells  × dda_ns                     a detailed or distant step
         + texels × texture_ns                 a textured hit fetched
         + entries × entry_test_ns             a section-entry decision
         + saved  × dda_ns                     entry-simulated steps (stated
            approximation: priced at dda_ns, slightly conservative)
         + blends × water_blend_ns             a water back-surface blend
```

Six terms, no free parameter: a device cost per unit against a host count. A
cost missing from the profile leaves its term out and is reported as missing.
(Profiles written before the entry/blend stages exist simply miss those two
terms — the loader reports them, it does not zero them.)

### 4.1 Why the lookup and probe counters are not terms

They mix costs that differ by roughly a factor of thirty. `world_lookups`
counts both the cached `blocks[index]` reads inside the walk — which the DDA
stage already carries, and which are most of the count — and the per-chunk
`world_resolve_column` calls, which are few and are what the standalone lookup
stage actually measures (179 ns on the RG Nano). Pricing the total by the
standalone figure over-predicted the device's own frames by about 1.9x. The
values stay in the profile and are printed as diagnostics.

### 4.2 What it is bounded by

| | model | measured | ratio |
|---|---:|---:|---:|
| host profile, host frames (50 rows) | — | — | **0.51–0.79, median 0.63** |
| **device v2 profile, device frames** (20 rows, this is the current one) | 37.6–115.7 ms | 67.0 / 95.7 ms | **0.56–1.21, median 0.84** |
| device v1 profile, device frames (20 rows, superseded) | 47.6–141.1 ms | 57.8 / 89.3 ms | **0.82–1.66, median 1.38** |
| the same suite, per-cell term scaled by the host's transcendental share (§2.3) | 26.6–73.0 ms | 57.8 / 89.3 ms | **0.46–0.90, median 0.73** |

Rows 2 and 3 are one run at the FAR preset, 240x240, 30 frames x 1 block, pinned
to the profile's own seed; row 2 is the 20 rows of the 50 that have a device frame
to be scored against:

```text
./build/perf-suite assets/minenano-atlas.ppm 30 240 1 all --target=nano \
    --preset=far --seed=profile \
    --profile=docs/nano_profile-rg_nano-2026-09-25-v2.txt
```

(Rows 2 and 3 were produced before the v2 file existed, against the v1 one, which
is why they describe the v1 costs. The two rows are kept as the record of what that
cost did to the model — see the note on the v1 row below.)

Row 1 is a clean lower bound: the three terms account for about 60% of a frame,
and the missing 40% is what no isolated microbenchmark sees — cache and register
pressure across interleaved loops, per-hit extras, the sky path.

**Row 2 is not a validation, and an earlier revision of this document said it
was.** It quoted two rows out of twenty that happened to land at 0.99 and 1.00 —
from a run that was not even on the device's world. Scored across the whole
suite, on the device's own world, the model over-predicts by up to 1.66x. The
cause is in the profile rather than in the model's shape: on the distant-level
rows the per-cell term is **93% of the model's total**, and that profile's
`dda_ns` is carrying the §2.3 defect. What row 2 measures is therefore the
defect.

The v1 row is the model on a per-cell cost that was not usable. It is kept to
document how far off a plausible-looking number can be: the same three terms, on
the same frames, moved from a median of **1.38 to 0.84** when the per-cell cost
was replaced by a measured one — and the per-cell cost itself moved only 8.7%
(31.06 → 28.37 ns/cell). A model whose largest term is a 1.38x-to-0.84x input is
not a precision instrument, and it is the reason §2.5 uses the *v2* file and
says what it cannot do.

Row 3 is the prediction an earlier revision of this table made, and the v2 row is
its answer. The prediction said a clean profile would put the three terms at
0.46–0.90 of the device's frames — the host's band — and the measured answer is
**0.56–1.21, median 0.84**. The median landed where the prediction said and the
spread did not: the ends of the band are pose, not cost, as §2.5 shows.

What holds either way: **the device's frame stages are the measurement, and the
model is an estimator whose gap is named and bounded rather than assumed away.**

### 4.3 The run and the profile have to describe the same world

A work counter is a property of a world. Same scenario, same 240x240, same
preset, and the `idle` scene collects **2.84 M detailed and 1.04 M distant
cells** on the device's seed against **1.92 M and 0.84 M** on the suite's
default — +48% detailed, +24% distant, tens of milliseconds of model difference.
Scored across two worlds, a model is not being tested at all.

The profile records the seed its frame stages ran under, so the comparison is
recoverable rather than approximate: `run-performance-suite.*` reads `seed` out
of the profile and pins **both** the host run and the model run to it whenever a
profile is applied, and `tests/automated_benchmark.c` prints a warning and calls
the comparison invalid when the run's seed and the profile's disagree.
`--seed=N` and `--seed=profile` do the same by hand.

The rule is not specific to the seed: it is why the profile also carries
`render_dist` and the resolution, and why the benchmark warns when either
disagrees with the run.

### 4.4 Plumbing check

With a hand-written, deliberately fictional profile the whole path runs end to
end: the parser accepts the file (comments included), the model column appears
in the CSV, the run prints the device frames it should be compared against, and
it warns when the profile's resolution or render distance differs from the
run's. Those numbers mean nothing, which is why it is called a plumbing check
and never quoted as a result.

---

## 5. The ARM / QEMU level

`./run-performance-suite.sh --device` cross-compiles the same suite for
`arm-linux-musleabihf -mcpu=cortex_a7` (static, stripped) and, **if `qemu-arm`
is installed**, runs it under `qemu-arm -cpu cortex-a7`.

What that can establish: that the ARMv7 build runs, that its deterministic
results agree with the host (cell counts, resident columns, bytes), and that a
change has not broken the ARM path. What it cannot establish: a frame rate.
QEMU's `virt` machine is not a V3s — no DVFS, no microSD latency, a different
memory system. `qemu-arm` was not installed on the machine this work was done
on, so the script prints the exact command instead of pretending it ran.

---

## 6. Reproducing everything here

```text
# correctness, including the calibration self-test
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1

# host suite (writes build/perf-host.csv and build/perf-host.log)
./run-performance-suite.sh

# the same, applying a device profile, at a chosen render distance.
# Use the v2 file: it is the one whose walk costs are usable.
./run-performance-suite.sh --model --profile=docs/nano_profile-rg_nano-2026-09-25-v2.txt
./build/perf-suite assets/minenano-atlas.ppm 60 240 4 all \
    --target=nano --preset=normal --seed=profile \
    --profile=docs/nano_profile-rg_nano-2026-09-25-v2.txt

# ARMv7 build, and a qemu-arm run when one is available
./run-performance-suite.sh --device
```

On the device: the `START` → `CALIBRATE` screen that produced the two profiles
above **no longer exists in the game**. To produce a new one, build a harness
binary that links `src/game/calib.c` and drives `calib_begin` / `calib_service`
/ `calib_write_profile` (§1), run it on the handheld (about ten seconds), then
copy `nano_profile.txt` off. `tests/benchmark-device.md` §6 is the
measurement sheet for the scenarios the suite covers, and §7 the physical
L tap/hold checklist.
