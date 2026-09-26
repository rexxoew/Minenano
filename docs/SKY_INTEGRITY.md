# Sky integrity: the horizon plate

This document records a visual defect in the distant sky, the measurement that
identified its cause, the fix, and the one related finding that was measured and
deliberately **not** fixed.

Everything below is a number produced by `tests/sky_probe.c` on the same frame,
before and after the change, so the two columns are comparable. Nothing here is
an estimate from a screenshot.

---

## 1. Symptom

Looking at the horizon at the FAR preset, the sky above the horizon was not a
gradient. From the horizon up to a certain height it was a single flat colour,
and the sky resumed normally above a straight, horizontal, perfectly level edge
across the whole screen — the sky read as "cut".

It is worth stating what it was **not**, because three plausible causes were
checked and eliminated:

* **Not a missing pixel.** No pixel was ever left unwritten. The world pass
  covers the frame unconditionally, and the probe asserts it: the framebuffer is
  filled with a sentinel before the draw and must contain none of it afterwards,
  with the HUD both off and on (`unwritten=0` in every one of the 103 views).
* **Not fog geometry.** The fog itself is a per-pixel distance blend and cannot
  produce a straight edge.
* **Not the step budget.** At FAR no ray ever ends on its step budget
  (`budget=0` in every FAR view).

## 2. Cause

The renderer has three ways for a ray to end without hitting terrain:

| path | meaning | colour |
|---|---|---|
| `miss_world` / `miss_init` | the ray left the finite world | the sky function |
| `miss_budget` | the ray ran out of steps | the sky function |
| `BLOCK_UNLOADED` | **the ray ran out of data** — the detailed window or the distant cache ended here | the fog colour |

The third one is the plate. `shade_hit` returned, for every such pixel:

```c
return shade(base /* = fog_color */, 1.0f, MAX_FOG, sky->fog_color);
```

which is `fog_color` bit for bit, and `sky.c` sets

```c
frame->fog_color = frame->sky_horizon;
```

So the fill was exactly the sky colour **at the horizon**, applied to every
pixel regardless of elevation. The sky model above the horizon is

```c
height = clamp(ray_y / (|rx|+|ry|+|rz|) * 3.0f, 0, 1);
color  = lerp(sky_horizon, sky_zenith, height);
```

which saturates at about 19.5 degrees of elevation. The plate is therefore exact
at the horizon and progressively wrong above it — up to 229 of a possible 765
(L1 over RGB, ≈ 76 levels per channel) in the measured worst view.

Two constants decide how much of the sky the plate covers, and they are the
reason it only appears at FAR:

| constant | value |
|---|---|
| `WORLD_CACHE_SIDE` | 5 chunks → a resident window of **±32 blocks** |
| `LOD1_CACHE_SIDE` | 7 chunks of 32 blocks → **±112 blocks** |
| FAR preset | 240 steps, fog **96 blocks** |
| NORMAL / SHORT | fog 15 / 9 blocks |

A ray above the horizon climbs, and stops being resolvable where it leaves the
data radius. Its top edge on screen sits at the elevation where climbing the
remaining height to the world ceiling stops fitting inside that radius
(`(WORLD_HEIGHT - camera_y) / tan(elevation) = data radius`). That is why the
band has a hard top edge and why it moves with pitch instead of following the
horizon.

At NORMAL and SHORT the fog distance (15 and 9 blocks) is far inside the
resident window (32 blocks), so every unresolved pixel is already fully fogged
and the plate is invisible. **The defect is a FAR-only interaction between the
fog distance and the data radius**, and FAR is the default preset.

## 3. Measurement

`tests/sky_probe.c` renders 103 views (yaw × pitch × preset × distant level ×
five camera sites) through the real `voxel_renderer_draw`, then reads each pixel
back and compares it against the renderer's own per-pixel provenance
(`voxel_renderer_get_source_map`) and against the sky the ray would have shown.
For every haze pixel above the horizon the same frame yields two numbers: the
distance between the sky and what was drawn, and the distance between the sky
and the pre-fix flat fill.

### 3.1 The straight band, per view

| view | haze above the horizon | rows that are 100% haze | longest run | pre-fix worst delta | after |
|---|---:|---:|---:|---:|---:|
| FAR, LOD off, yaw 0°, pitch 0 | 27 014 | 82 | **240 px (full width)** | 180 | **1** |
| FAR, LOD off, yaw 90°, pitch 0 | 26 967 | 98 | **240 px** | **229** | **1** |
| FAR, LOD off, yaw 180°, pitch 0 | 27 554 | 94 | **240 px** | 176 | **0** |
| FAR, LOD on, yaw 0°, pitch 0 | 16 382 | 43 | **240 px** | 170 | **1** |
| FAR, LOD on, yaw 90°, pitch 0 | 15 875 | 59 | **240 px** | 170 | **1** |
| FAR, LOD off, yaw 90°, pitch +0.5 | **35 937** | 64 | **240 px** | **229** | **1** |
| SHORT / NORMAL, any | 0 | 0 | 0 | 0 | 0 |

### 3.2 Totals over the 103 views

| metric | before | after |
|---|---:|---:|
| haze pixels above the horizon differing from the sky by ≥ 16 | **35 563** in the worst view (62% of the frame) | **0** |
| rows above the horizon that are one flat fog colour | 82 (worst view) | **0** |
| pixels never written | 0 | 0 |
| rays ending on the step budget at FAR | 0 | 0 |

Evidence images (240×240, the horizon view of each case; the `-before` file is
the pre-fix rule re-applied to the same frame, so the two differ in nothing
else):

* `docs/images/minenano-sky-cut-far-lod-on-before.png` / `-after.png`
* `docs/images/minenano-sky-cut-far-lod-off-before.png` / `-after.png`
* `docs/images/minenano-sky-cut-cam-high-before.png` / `-after.png`

## 4. Fix

`shade_hit` now splits the unresolved stop in two, because the two halves pose
different questions:

```c
const uint32_t would_be = voxel_sky_sample(sky, game->seed,      /* the ray's own sky */
                                           game->x, game->y, game->z, rx, ry, rz);
if (ry > 0.0f) return would_be;                       /* above the horizon: it IS sky */
/* at or below: haze, faded by the fog law at the distance actually reached */
```

* **Above the horizon** the question the pixel poses is "terrain or sky". The
  answer is the sky for that ray, which is also what the phase requires of the
  sky: it must be a function of the ray direction, not of where the cache
  happens to end.
* **At or below the horizon** the question is "terrain or nothing", and the fill
  stays: painting the fog colour there reads as distance rather than as a hole in
  the ground. It is now blended by `distance / ray_fog_distance` instead of being
  forced to full fog, so a stop before the fog saturated shows how far the ray
  actually reached.

The change is continuous at the horizon by construction, not by tuning:
`sky_horizon == fog_color`, so the two branches meet at the same value as
`ray_y → 0`. No new edge is introduced anywhere.

`tests/test_lod_complete.c` and `tests/test_lod_transition.c` continue to pass
unchanged, because the fix touches the **colour** of an unresolved pixel, not the
resolution itself: `cast()` still reports `BLOCK_UNLOADED`, so every existing
claim about gaps, handoffs and the detailed band is untouched.

## 5. What the probe asserts

`tests/sky_probe.c` runs in `tests/run.sh` and `tests/run.ps1` and fails on any
of:

1. a pixel left unwritten, with the HUD off **and** on;
2. a pixel whose provenance disagrees with a re-cast of the same ray;
3. a haze pixel above the horizon that differs from the sky behind it by ≥ 16;
4. a haze pixel above the horizon painted in the flat horizon colour when the
   sky there is something else;
5. a row above the horizon where no terrain was drawn, every pixel carries one
   flat fog colour, and the sky it stands in for is not itself that colour;
6. a ray ending on the step budget at FAR.

Rule 5 is deliberately independent of the sky model: it is detected from the
framebuffer alone, so a future regression cannot be hidden by a matching change
on both sides of the comparison.

## 6. Second finding, measured and NOT changed

At SHORT and NORMAL a differently-shaped artifact exists, and it is a real one:
a ray that runs out of **steps** below the horizon is drawn with the sky
function's below-horizon branch, which is the dark ground/void gradient — not the
fog colour, even though the fog saturated long before the ray gave up.

| preset | steps / fog distance | pixels below the horizon not in the fog colour (worst view) |
|---|---:|---:|
| FAR (default) | 240 / 96 | **0** |
| NORMAL | 30 / 15 | 9 819 (17% of the frame) |
| SHORT | 18 / 9 | 6 006 (10% of the frame) |

The step budget is the preset at those settings, so this is not a bug in the walk
— but the colour is wrong for the same reason the plate was: a ray that gave up
at 18 blocks cannot have missed anything nearer than 9 blocks that would not
already be fogged.

It is left alone in this phase because the below-horizon branch is shared with
`miss_world`, the deliberate "you are looking off the edge of the finite world"
void colour, and separating the two needs a decision about whether the world edge
should read as void or as fog. Changing it unilaterally would be a visual design
change wearing a bug fix. It is reported here with its magnitude instead.

## 7. Limitations

* The fix removes the plate; it does not extend the data radius. Terrain beyond
  the LOD1 cache (beyond ±112 blocks at FAR) is still invisible, and above the
  horizon that region is now sky. That is the honest reading — at 112 blocks the
  fog has saturated, so the terrain hypothesis and the sky hypothesis are both
  defensible and the sky is the one that does not paint a band. Making the far
  terrain actually appear is render-distance work, not sky work, and is out of
  scope for this phase.
* The probe's pre-fix column is a re-application of the old rule to the same
  frame. It is exact — the old code returned the fog colour bit for bit — but it
  is a reconstruction, not a capture from the old binary, and the images are
  named accordingly.
* The matrix covers five camera sites on one seed (`0x51ed2701`) and one day
  phase. A seed that produced terrain above 40 degrees of elevation at 112
  blocks would exercise the "mountain beyond the cache" case more than this
  matrix does.

## 8. Files changed

| file | change |
|---|---|
| `src/renderer/voxel_renderer.c` | the split in `shade_hit`; the `hud_enabled` switch and its guards in `voxel_renderer_draw` |
| `src/renderer/voxel_renderer.h` | declares `voxel_renderer_set_hud_enabled` (test builds only) |
| `tests/sky_probe.c` | new: the matrix, the measurement and the contracts |
| `tests/run.sh`, `tests/run.ps1` | run it alongside the other renderer probes |
| `docs/images/minenano-sky-cut-*.png` | before/after evidence |

## 9. Reproducing

```sh
# the measurement and the contracts
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -Iinclude -Isrc/game -Isrc/renderer tests/sky_probe.c \
  src/game/{game,save,world,region_store,worldgen,lod}.c \
  src/renderer/{sky,voxel_renderer}.c -lm -o build/sky_probe.exe
./build/sky_probe.exe assets/minenano-atlas.ppm build/sky-probe
```

With an output directory the probe writes the horizon views as PPM, twice: what
is drawn, and the same frame under the pre-fix rule. `scripts/ppm_to_png.py`
converts them.
