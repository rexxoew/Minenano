# LOD1 — instrumentation and the horizon investigation

**Status:** closed 2026-09-25. The horizon limit reported from the device is
**not** a cache edge, an LOD edge or a fog plane. It is real terrain, made to
look like a wall by three shading defects that have been fixed. The evidence is
below; the performance side is in `LOD1_PERFORMANCE.md`.

All numbers here are **DESKTOP BENCHMARK** figures. The device has since been
measured twice, in `NANO_PERFORMANCE_PROFILE.md` §2; nothing in this document is a
device number.

---

## 1. Instrumentation

Everything here is compiled only when `MINENANO_TESTING` is defined, which
`build.ps1` and `scripts/build.sh` never do. The device binary and the OPK
carry none of it; the ARM build is checked for the absent symbols as part of
the release step.

### 1.1 Counters — `LodStats`

Read through `voxel_renderer_reset_lod_stats` / `_get_lod_stats` /
`_set_lod_stats`. Counting is a runtime flag, so a harness can time a frame
with the counters off and then count cells in a second pass over the same
frame.

| Field | Meaning |
|---|---|
| `rays` | `cast()` calls — the denominator for cells per ray |
| `cells[0]` | detailed (LOD0) block steps |
| `cells[1]` | distant (LOD1) cell steps |
| `lod1_rays` | rays handed off into LOD1 space |
| `lod1_unknown` | rays stopped by an ungenerated cell (haze) |
| `lod1_budget` | rays stopped by the per-ray cell budget (haze) |
| `lod1_fog_steps` | LOD1 steps taken after `MAX_FOG` had already saturated the pixel |
| `lod0_hit_pixels` | pixels shaded from a resident detailed hit |
| `lod1_hit_pixels` | pixels shaded from a non-resident (distant) hit |
| `lod1_hit_max_blocks` | farthest real terrain hit the distant walk resolved |
| `miss_init` / `miss_world` / `miss_budget` / `miss_lod1` | which end-of-ray path produced "no hit" — sky must only ever come from a world exit |
| `budget_x/y/z` | the cell the detailed walk stood in when it exhausted its budget |
| `ns_cast`, `ns_cast_lod1`, `ns_shade` | wall-clock split, host only |

`ns_*` is a **counter-on pass** and includes the clock reads, which is why the
report leads with cell counts and with whole-frame A/B differences rather than
with the stage split. `prof_now_ns` uses a precomputed scale factor rather than
a 64-bit division, because the read sits inside the per-ray loop.

### 1.2 Switches

| Function | Default | Purpose |
|---|---|---|
| `voxel_renderer_set_lod_enabled(0/1)` | on | distant traversal off reproduces the pre-LOD frame: a ray that leaves the window stops in haze, never in sky |
| `voxel_renderer_set_section_skip(0/1)` | preset | detailed empty-section skip |
| `voxel_renderer_set_lod1_section_skip(0/1)` | on | distant empty-section skip; off exists so a test can require byte-identical frames |
| `voxel_renderer_set_ray_budget(steps, fog, lod)` | off | pins the budget so a sweep does not need a rebuild. **Pinning is also what makes the skip switches stick**: `apply_render_dist()` rewrites them from the preset on every frame otherwise |

### 1.3 Ray tracing aids

- `voxel_renderer_debug_cast(...)` runs one real ray — detailed walk, handoff,
  distant walk — without rendering a frame, so a test can assert on the exact
  landing cell.
- `voxel_renderer_trace_cast(n)` dumps the next `n` DDA steps of the following
  cast to stderr: `t`, cell, section, which branch ran, whether `t` advanced,
  and the markers `!! STALLED` / `!! BACKWARDS`. This is what proved the
  iteration-16 skip stall, by showing the two-cell cycle directly instead of
  inferring it.

### 1.4 Per-pixel provenance

`voxel_renderer_set_source_map(1)` makes the next frame record, for every
pixel, which path produced it:

| Code | Meaning |
|---|---|
| `LOD_SOURCE_MISS` | no hit: sky |
| `LOD_SOURCE_LOD0` | resident detailed hit, opaque |
| `LOD_SOURCE_LOD1` | distant hit |
| `LOD_SOURCE_HAZE` | `BLOCK_UNLOADED`, from either level |
| `LOD_SOURCE_WATER` | resident hit on translucent water |

Read it back with `voxel_renderer_get_source_map(out, width*height)`; it is off
by default so an ordinary frame pays nothing.

This exists to answer "is the near field identical with the distant level on
and off?" without eyeballing two images. It turns that question into a set
comparison: *the pixels the on-frame calls detailed must be the pixels the
off-frame calls detailed, and they must be byte-identical.* The alternative —
comparing only pixels closer than some distance — would be a guess about where
the boundary is, and the boundary is not a distance: it is wherever the
detailed walk happened to reach.

The map is filled with its own column resolve rather than by threading a flag
out of `shade_hit`, so the instrumentation cannot drift away from what the
shading actually did. Results are in `LOD1_PERFORMANCE.md` §6.

---

## 2. Diagnostic captures

`tests/render-preview.ps1` renders one deterministic frame. Beyond the scene
and camera it exposes the knobs the investigation needed:

| Parameter | Effect |
|---|---|
| `-Lod 0/1` | distant level off/on, everything else identical |
| `-Fog <blocks>` | pins the fog distance; a large value (e.g. 1000) turns the haze off so a hard edge shows instead of being masked by the fog colour |
| `-Steps <n>` | pins the ray budget |
| `-Skip 0/1` | forces the detailed empty-section skip |
| `-LodDist <blocks>` | pins the texture cutoff independently of the fog |
| `-Height <blocks>` | camera eye height, for the high-camera views |
| `-Size <px>` | internal render resolution (240 / 200 / 176 / 160) |

`tests/lod-benchmark.ps1` additionally dumps, for each named scene, the LOD-off
frame, the LOD-on frame and the occupancy-skip A/B frame.

---

## 3. The reported horizon limit

### 3.1 Hypotheses, and how each was tested

The device photo was treated as initial evidence, not as a diagnosis. Each
candidate was given a test that could falsify it.

| # | Hypothesis | Test | Result |
|---|---|---|---|
| A | Fog plane | render with `-Fog 1000` so haze cannot mask anything | **no hard edge appears**; the terrain just becomes visible further out. Falsified. |
| B | Streaming window edge | render with the cache drained and with a cold cache | the window edge is at 40 blocks, well inside the fog, and reads as haze. Falsified as the *cause of the shape*. |
| C | LOD cache edge | `lod1_unknown` ray count, and a capture with the fog off | 16,887 rays reach the cache edge on `relief`, but they return haze, and haze is the fog colour. Once `MAX_FOG` is 1.00 the haze is *provably* the same colour as fully fogged terrain, so the edge cannot be seen. Falsified as the visible cause. |
| D | LOD selection error | the occupancy-skip A/B (0 pixels differ) and the landing-cell test | no error. |
| E | LOD1 filling the sky as terrain | `miss_lod1` vs `miss_world` counts | sky only ever comes from a world exit. |
| F | Distance-uniform shading step | LOD-on vs LOD-off luminance, and the worldgen height profile | **confirmed, and it is the answer.** See 3.2. |

### 3.2 What the limit actually is

**The silhouette is real terrain.** `scripts/height_profile.c` probes the
generator along the relief camera's view direction (the highest column in a
64×64 box around the world centre, profiled along +z) and returns a plateau at
height 74–81 over more than 200 blocks:

```text
highest column (400,426) height 80
  z+  0  h= 80      z+ 48  h= 77      z+100  h= 77      z+152  h= 77
  z+  4  h= 80      z+ 60  h= 78      z+104  h= 76      z+168  h= 75
  z+  8  h= 80      z+ 76  h= 80      z+116  h= 75      z+188  h= 76
  z+ 24  h= 79      z+ 84  h= 81      z+132  h= 74      z+200  h= 74
```

A ±3-block variation over 200 blocks silhouettes as a straight top edge. It is
worldgen, not the renderer, and not the LOD: the LOD-off capture of the same
camera shows the same field with the plateau beyond the 40-block window cut
off.

**Three shading defects made that plateau read as a wall.** Each was measured
on the FAR relief view, comparing the distant level on against off (the
changed pixels are exactly the pixels the distant level produces):

| Defect | Measurement | Fix |
|---|---|---|
| Every distant pixel was 28% darker: `ao_probe` counts an `UNLOADED` neighbour as solid, which is right at a streaming border and wrong for the whole horizon, where *every* neighbour is unloaded | LOD-on vs LOD-off: 3,920 of 57,600 pixels changed, mean luminance **−47.4**, 93% of them darker, max |Δ| 70 | no contact shading where there is no column to consult (`shade_hit` resolves the hit's own column once) |
| Fog saturated at 0.90, leaving the last band as a flat slab of 10%-lit block colour that stopped changing with distance | the slab is what makes the far field uniform | `MAX_FOG` 1.00: terrain at the fog distance is exactly the fog colour, which is also the horizon sky colour and also exactly what the haze path returns |
| Textures stopped before the fog had swallowed the detail, which on level ground is a straight horizontal texture→flat line | NORMAL preset, texture distance 13 vs 15/30: 1,941 of 57,600 pixels changed (3.4%), rows 93–150, max |Δ| 18 | texture distance = fog distance |

Of the −47.4 luminance, the contact-shading defect accounts for 3.2 units on
this view; the rest is inherent and intended — the distant level replaces haze
(the sky colour) with terrain, which is legitimately darker. The defect was
worth fixing because it was *uniform across the whole horizon*, which is what
turns terrain into a wall.

### 3.3 What is left

At 2-block resolution a genuinely flat plateau has a flat top. Making the
distant silhouette rounder needs a finer representation (LOD2) or different
worldgen, and both are out of scope for this phase. The LOD1 terrain is now
shaded like the terrain in front of it instead of 28% darker, which is the
part that was a bug.

---

## 4. Correctness guards that came out of this

| Guard | Where | What it prevents |
|---|---|---|
| Every section flagged empty really is all air; `lod1_probe` and `lod1_cell` never disagree | `tests/test_lod.c` | a stale flag letting the distant DDA jump through a solid section — a hole in the horizon |
| Seven views rendered with the distant skip on and off must hash identically | `tests/test_renderer.c` | any divergence between the skipped and plain distant walk |
| Same comparison reported as a pixel count per scene | `tests/lod_benchmark.c` | silent drift in the harness itself; a non-zero count is a failure, not a performance result |
| Detailed skip on/off byte-identical | `tests/test_renderer.c` (iteration 16) | the same class of bug one level down |
| `SELECT`+`L` system chord suppresses the tap | `tests/test_input_tap_hold.c` | a placement leaking through a firmware chord |

---

## 5. Reproducing the investigation

```text
# A/B of the distant level on one scene, plus the occupancy-skip proof
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\lod-benchmark.ps1 -Frames 40

# One deterministic frame with the haze off, so a hard edge cannot hide
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\render-preview.ps1 `
    -Pitch -0.10 -RenderDist 2 -Lod 1 -Fog 1000 -Steps 2000 -OutputName probe

# Is the silhouette real terrain?
zig cc -target x86_64-windows-gnu -O2 -I src/game `
    scripts/height_profile.c src/game/worldgen.c -lm -o build/height_profile.exe
./build/height_profile.exe
```

Captures land in `build/`. `docs/images/` is the curated set and is never
overwritten by these tools.
