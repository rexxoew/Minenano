# Performance & Profiling Report

> [!WARNING]
> **HOST NUMBERS ONLY; RG NANO UNMEASURED.**
> No physical Anbernic RG Nano hardware is connected to this development host.
> Every number below was measured on a PC workstation (AMD Ryzen 5 4600G) and
> represents desktop throughput. They serve to analyze algorithmic complexity
> and compare optimization techniques, **not** to assert hardware FPS on the
> device. The device checklist in section 8 has not been executed.

---

## 1. Measurement metadata

| Field | Value |
|---|---|
| Date | **2026-09-24** |
| Host CPU | AMD Ryzen 5 4600G (6C/12T, 3.7 GHz base), Windows 11 Pro |
| Toolchain | Zig 0.13.0, `zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra` |
| Code state | Iteration 13: MNR2 chunk streaming (864x864x128, 5x5 window), worldgen terrain/biomes/trees, biome tint; 128x256 RGBA PAM P7 atlas |
| Benchmark method | `tests/benchmark-renderer.ps1`: 5 warm-up frames, then 1,000 timed frames per (sky phase x internal resolution), wall-clock via `QueryPerformanceCounter`; mean/median/p95; **run serially, twice** |
| Stage method | `tests/profile-stages.ps1`: 5 warm-up frames, then 60 timed frames at 240x240 and 160x160 internal, rendering into a simulated 240x240 RGB565 back-buffer |
| Raw output | `build/renderer-benchmark.csv` (last run) |
| How to reproduce | `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\benchmark-renderer.ps1` and `... -File .\tests\profile-stages.ps1` |

Caveats for this host: a shared Windows workstation. Running the benchmark in
parallel with other builds inflated 240p means by ~20% (4.175 ms vs 3.27–3.56 ms);
all numbers below come from serial runs only. Run-to-run median variance is
about 2–5%. Host numbers **cannot** be scaled to the RG Nano by clock ratio —
cache, memory bandwidth and NEON availability all differ.

---

## 2. Renderer benchmark (host, 2026-09-24)

`tests/benchmark-renderer.ps1`, combined ranges over two serial runs
(4 sky phases x 1,000 frames each per resolution; the camera is the fixed spawn
view of seed `0x51ed2701`, so each cell is the same scene):

| Internal resolution | Median (ms) | Mean (ms) | P95 (ms) | Mean FPS (host) |
|---|---:|---:|---:|---:|
| **240x240 (native)** | 3.262–3.393 | 3.272–3.556 | 3.326–4.341 | **281–306** |
| **200x200** | 2.363–2.411 | 2.369–2.554 | 2.413–3.560 | **392–422** |
| **176x176** | 1.868–1.938 | 1.873–2.103 | 1.898–2.813 | **475–534** |
| **160x160** | 1.575–1.691 | 1.578–1.849 | 1.602–2.399 | **541–634** |

Per-phase means from the second run (sky-phase effect is under ~10% at every
resolution; no phase is an outlier):

| day_phase | 240 | 200 | 176 | 160 |
|---|---:|---:|---:|---:|
| 0.00 (midnight) | 3.384 | 2.524 | 2.103 | 1.766 |
| 0.25 (sunrise) | 3.498 | 2.497 | 2.044 | 1.849 |
| 0.50 (noon) | 3.497 | 2.554 | 1.931 | 1.655 |
| 0.75 (sunset) | 3.293 | 2.391 | 2.021 | 1.701 |

**Comparison with the previous measurement (2026-09-23):** the pre-cutout build
medians were 2.945–3.055 ms at 240p; the current cutout build measures
3.262–3.393 ms (~8–12% higher). The Iteration-12 cutout path adds an alpha test
on every entry into a cutout block, and host background load differs between
days. The cause was **not** isolated, and host data is not a basis for
optimization decisions — profile on the device first (section 8).

### Iteration 13 (MNR2 streaming + worldgen) — 2026-09-24

`tests/benchmark-renderer.ps1`, one serial run over the 4 sky phases x 1,000
frames (same fixed spawn view of seed `0x51ed2701`):

| Internal resolution | Median (ms) | Mean (ms) | P95 (ms) | Mean FPS (host) |
|---|---:|---:|---:|---:|
| **240x240 (native)** | 6.76–6.93 | 6.84–7.17 | 7.14–8.45 | **140–146** |
| **200x200** | 4.84–5.00 | 4.88–5.26 | 5.12–6.44 | **190–205** |
| **176x176** | 3.83–3.98 | 3.85–4.29 | 3.98–5.70 | **233–260** |
| **160x160** | 3.21–3.28 | 3.24–3.46 | 3.43–4.29 | **289–308** |

**These numbers are NOT comparable to the section-2 baseline.** Two things
changed at once, and the measurement cannot separate them:

1. **The scene changed.** Section 2 rendered the old 128x48x128 world's spawn
   (a large tree canopy plus sky). Iteration 13 renders the new world's spawn,
   which is an open grass plain with a cliff — grass now fills most of the
   frame, so far more pixels take a texture fetch and full shading instead of
   cheap sky sampling. A like-for-like scene comparison was not possible.
2. **Accessor-based AO.** The AO probes had been reading neighbours through the
   out-of-line `world_get_block` four times per hit pixel. Iteration 13 resolves
   the hit column once per face and reads the four probes from it directly
   (`ao_probe`), falling back to the accessor only at chunk borders. An A/B run
   on the same scene put the AO block at roughly 0.6 ms of the 240p frame before
   the change; the biome tint adds roughly 0.3 ms (grass/leaf pixels only).

Host run-to-run variance during this session was high (the workstation hit
memory pressure and the 240p median moved by up to ~0.5 ms between repeats), so
treat the ranges above as indicative only. **No conclusion about RG Nano FPS
should be drawn from them**; the device pass in section 8 remains unrun.

### Iteration 15 — ray-budget sweep (where the renderer cost actually lives)

`voxel_renderer_set_ray_budget(steps, fog, lod)` (added for this measurement)
pins the ray budget so the presets stop overwriting it. The benchmark harness
takes it as optional args 5–7. 500 frames, 240x240, fixed spawn view of seed
`0x51ed2701`, phase 0.5.

**Step budget, with fog pinned at 24 and LOD at 20:**

| Ray steps | Median ms | vs 18 steps | Marginal cost/step |
|---:|---:|---:|---:|
| 18 (SHORT) | 5.20 | 1.00x | — |
| 30 (NORMAL) | 7.22 | 1.34x | 0.168 ms |
| 45 (FAR) | 8.73 | 1.68x | 0.101 ms |
| 60 | 11.13 | 2.14x | 0.135 ms |
| 90 | 12.90 | 2.48x | 0.059 ms |
| 120 | 13.93 | 2.68x | 0.034 ms |

**The cost is sub-linear in the step budget.** Six and a half times the steps
costs 2.7x the frame time, and the marginal cost per added step *falls* as the
budget grows: only the rays that survive step N ever reach step N+1, and those
are a shrinking minority. Extrapolating to zero steps puts the fixed per-pixel
cost (ray setup, shading, sky sampling, HUD) at roughly **2.2 ms**, so traversal
is ~58% of the frame at 18 steps and ~83% at 90.

**Fog distance is free** (steps pinned at 90):

| Fog (blocks) | 24 | 40 | 60 | 80 |
|---|---:|---:|---:|---:|
| Median ms | 13.07 | 12.89 | 13.19 | 13.06 |

**LOD distance is free** (steps 90, fog 60): 20/40/60/90 blocks of textured
detail measure 12.44 / 12.50 / 13.83 / 12.80 ms — inside run-to-run noise.

**Realistic presets:**

| Preset | steps / fog / lod | Median ms | Effective fog |
|---|---|---:|---:|
| SHORT | 18 / 9 / 8 | 5.20 | 9 blocks |
| NORMAL | 30 / 15 / 13 | 7.22 | 15 blocks |
| FAR | 45 / 24 / 20 | 8.73 | 24 blocks |
| **Extended** | 90 / 48 / 40 | **13.12** | **48 blocks** |

**Internal resolution** (extended budget): 240/200/176/160 measure
13.02 / 9.75 / 7.69 / 5.98 ms. 160x160 is 44% of the pixels and 46% of the time,
so this lever is essentially linear.

**Conclusions:**

1. The frame cost is the **DDA traversal, and nothing else**. Fog, distance
   texturing and LOD are all effectively free at these distances.
2. Distance is therefore bought with steps, and steps are cheap at the margin:
   48 blocks of fog costs 1.8x NORMAL at 240p, or **runs *cheaper* than NORMAL
   at 176x176** (7.69 vs 7.22 ms) with 3.2x the view distance.
3. The remaining big lever is **not visiting empty space**, and it has since
   been implemented and measured — see "Empty-section skip" below.
4. Techniques from GPU Minecraft mods (greedy meshing, frustum culling, VBO
   batching, Sodium-style chunk meshing) do **not** transfer: there is no mesh
   pipeline and no GPU here. Every ray is already its own frustum, and the
   raycaster already gets occlusion culling for free by stopping at the first
   solid hit.
5. **The device gate still dominates.** If the RG Nano is even 15–20x slower
   per core than this workstation, NORMAL at 240p lands in the 5–11 FPS range,
   which would mean the renderer needs to get *cheaper* before it can get
   *longer*. Measure on hardware before tuning presets.

### Iteration 15b — empty-section skip (measured, not estimated)

The world layer now derives one occupancy flag per 16^3 section (`WorldChunkColumn.section_empty`), set only when a section is *entirely* air and cleared the moment any non-air block is written. The raycaster jumps from the current cell straight to the plane where the ray leaves such a section, instead of paying one step per voxel to cross it.

**Correctness.** Two independent guards, both in the host suite:

- `tests/test_world.c` verifies the invariant the optimisation rests on: every section flagged empty really contains nothing but air, and writing a block into an empty section clears its flag immediately.
- `tests/test_renderer.c` renders five very different views (open sky, steeply down, three oblique angles) with the skip on and off, at a ray budget far beyond any real ray so both paths run each ray to its true end, and requires **byte-identical frames**. It passes exactly.

**Measured A/B**, 500 frames, 240x240, fog pinned at 48:

| Ray steps | Without skip | With skip | Gain |
|---:|---:|---:|---:|
| 45 | 9.51 ms | 8.55 ms | 1.11x |
| 60 | 10.60 ms | 9.03 ms | 1.17x |
| 75 | 11.56 ms | 9.01 ms | **1.28x** |
| 90 | 12.42 ms | 9.69 ms | **1.28x** |
| 120 | 11.98 ms | 9.26 ms | **1.29x** |

**It is a net loss on a short budget.** At 18 steps the skip measures 0.96x and at 30 steps 0.88x — the three divisions needed to find the section exit cost more than the handful of cells they save. The presets therefore enable it only for FAR; SHORT and NORMAL keep it off. This is why the optimisation is a *preset* flag rather than always-on.

**What it buys.** With the skip on, the FAR preset was retuned from 45/24/20 to **90/48/40** — 3.2x the view distance:

| Configuration | 240x240 | 192x192 | 176x176 |
|---|---:|---:|---:|
| Old NORMAL (30 steps, 15 fog) | 6.97 ms | — | — |
| **New FAR (90 steps, 48 fog, skip)** | **9.20 ms** | **5.94 ms** | **5.04 ms** |

So the honest headline is **3.2x the fog for ~1.3x the frame time at the same resolution** — and at 192x192 the long view is *cheaper* than the old NORMAL at 240x240. The earlier guess of "2–3x the distance for the same cost" was too optimistic as a pure frame-time claim; this is the measured version.

### Iteration 16 — the ray budget stopped being the limit

Once the skip is on, the step budget and the fog distance stop mattering. 500
frames, 240x240, fixed spawn view, skip enabled:

| steps / fog | 240x240 | 192x192 | 176x176 |
|---|---:|---:|---:|
| 90 / 48 (old FAR) | 9.28 ms | 5.97 ms | 5.03 ms |
| 120 / 60 | 9.09 ms | 5.99 ms | 5.10 ms |
| 150 / 72 | 9.40 ms | 6.35 ms | 5.36 ms |
| 180 / 80 | 9.06 ms | 5.94 ms | 5.04 ms |
| 240 / 96 | 9.01 ms | 5.91 ms | 5.34 ms |
| 300 / 128 | 9.99 ms | 5.89 ms | 5.02 ms |
| 400 / 192 | 8.98 ms | 5.88 ms | 4.99 ms |
| 500 / 256 | 8.98 ms | 5.87 ms | 4.97 ms |

Everything from 48 to 256 blocks of fog costs the same within noise. A ray
crosses an empty 16^3 section in a single step, so the far field is already
almost free; the frame is dominated by the near field, where sections are
dense and the DDA still walks cell by cell.

**What actually limits the view now is the streaming cache**, not the
renderer. The window is 5x5 chunks = 80x80 blocks, so beyond ~40 blocks from
the player the column is `UNLOADED` and the ray stops in haze. A fog comparison
at 48 / 96 / 256 blocks confirms it: 96 and 256 look nearly identical, because
the cache boundary ends the view before the fog does.

Raising the cache is a RAM problem, not a speed problem: a 512-block horizon
needs roughly 33x33 chunk columns, about **70 MB of block data alone** against
the device's 64 MB total. That is the real reason to build the LOD hierarchy —
see [`LOD_RESEARCH.md`](LOD_RESEARCH.md). The FAR preset was therefore set to
**240 steps / 96 fog / 72 LOD**, which is 6x the fog of NORMAL at the same
measured frame cost, and is as far as the cache can usefully supply.

**A bug worth recording.** The first implementation advanced only the crossed axis when landing after a jump. That is wrong: a ray climbs up to 16 blocks inside a section, so its horizontal cell drifts and it lands in the wrong column. It showed up as ~1.5% of pixels differing on upward views. The landing cell must be computed per axis — exactly one cell past the face on the crossed axis, `floor` of the exit position on the other two. Adding a small epsilon to `t` and re-flooring is *not* robust: at world-scale coordinates the epsilon falls below float resolution and the ray never leaves the section.

### Iteration 17 — the LOD1 hierarchy, and a skip that could stall

The far field described above ends at the streaming window. The LOD1 hierarchy
(2x2x2 cells derived straight from the seed, 805,200 bytes resident) extends the
same ray past that edge without adding a single detailed column:
`tests/lod-benchmark.ps1`, three scenes, 60 frames each, 240x240,
`world_ready_columns = 25` in every row.

| Scene | Horizon, LOD off | Horizon, LOD on | Median ms off | Median ms on | LOD1 cells/frame |
|---|---:|---:|---:|---:|---:|
| relief | 52.9 blocks | **166.5** | 18.16 | 27.30 | 1,690,475 |
| flat | 44.9 blocks | **98.8** | 14.29 | 18.95 | 935,887 |
| water | 36.4 blocks | **55.0** | 22.26 | 24.26 | 280,804 |

Frame cost grows ~50% for 2-3x the reach — deliberately *not* proportional to
the distance gained. These are host numbers; the RG Nano gate is still unrun
(`tests/benchmark-device.md`).

**A stall worth recording (found, not guessed).** With the empty-section skip
on, 1,197 of 4,760 rays in the haze probe burned the entire step budget
without advancing a single cell and came back as open sky. The monotonic
trace (`voxel_renderer_trace_cast`, test builds only) showed why: the jump
measures its exit `t` **from the camera origin**, and when the origin sits
exactly on a section face (x and z multiples of 16) the tie `bx = bz = -0.0`
yields `travelled = -0.0`; the forced landing cell then has its other two
coordinates re-floored back into the camera's own section, and the walk
cycles between `(432,126,431)` and `(431,126,432)` forever. The fix is a
strict-progress guard: jump only when `exit_t > travelled`, otherwise take
the single-cell step, which always moves and never skips anything. The
regression test casts 9,800 rays from a section corner and requires the skip
on and off to agree exactly, with zero budget burns.

**A/B capture** (`render-preview.ps1 -Lod 0` / `-Lod 1`, same viewpoint,
`build/lod-off.png`, `build/lod-on.png`, `build/lod-ab-diff.png`): 2.38% of
pixels differ, all in the horizon band (rows 73-85) — the stepped terrain
silhouette beyond the window. The other 218 rows, including the sky, are
byte-identical.

### Iteration 18 — the LOD1 regression, recovered byte-identically

The device report was a large frame-rate drop after LOD1 plus a rectangular
limit at the horizon. The regression was real and reproducible on the host; the
horizon limit was **not** a cache, LOD or fog edge. Full account:
`LOD1_PERFORMANCE.md` (cost) and `LOD1_DEBUG.md` (the horizon).

Measured cause, from a new `lod1_fog_steps` counter and the 2x2 matrix
(distant level x empty-section skip) at 240x240, 30 frames per mode:

- **46% of the distant walk ran after the fog had already saturated the
  pixel** — 783,149 of 1,690,475 LOD1 steps on `relief`, 413,864 of 935,887 on
  `flat`. Those steps cannot change the image.
- **The distant walk was almost entirely open sky, one 2-block cell at a
  time.** The detailed walk had an occupancy skip from iteration 16; the
  distant walk never got one.

The fix is that skip, one level up: four occupancy bytes per LOD1 chunk, one
per 16^3-cell section, cleared on the first non-air cell written. It is
byte-identical — **0 of 57,600 pixels differ** across three scenes in the
benchmark and seven views in `tests/test_renderer.c` — and it removes 49% of
the LOD1 steps on `relief` and 65% on `flat`.

Shipping configuration (FAR 240 steps / 96 fog / 96 texture distance),
`build/lod-final18c.log`. **Sequential A/B cannot resolve this on this host**
(the same mode measured between 11.0 and 21.2 ms across runs), so the benchmark
now also runs an **interleaved A/B**: alternate the two states block by block
nine times, report the median of the nine per-repetition differences and print
all nine. Drift cancels instead of being averaged into the answer.

| Scene | median LOD1 cost | as a share of | median occupancy-skip saving |
|---|---:|---:|---:|
| relief | **+5.41 ms** | +35.1% of 15.42 ms | **−3.46 ms** (−14.3% of 24.18 ms) |
| flat | **+2.32 ms** | +20.1% of 11.52 ms | **−2.66 ms** (−16.2% of 16.41 ms) |
| water | **+1.86 ms** | +10.4% of 17.88 ms | −0.02 ms (no air walk to skip) |

The two measurements were taken independently and close the loop:

```text
cost before the fix  =  cost after  +  what the fix saved
relief:   8.62 ms    ≈    5.41 ms   +   3.46 ms  =  8.87 ms   (within 3%)
flat:     4.52 ms    ≈    2.32 ms   +   2.66 ms  =  4.98 ms
```

LOD1 cell steps fell **49%** on `relief` (1,690,475 → 862,880) and **65%** on
`flat` (935,887 → 324,513). Resident detailed columns stayed at **25** and
`lod_bytes` at **805,984** in every row.

**Visual equivalence of the detailed band** (new, and the answer to "the LOD
on and off captures look different in the near field"): the renderer now
reports per-pixel provenance, so the comparison is a set comparison rather than
an eyeball one. Three scenes: **28,380 / 43,800 / 238 detailed-band pixels, 0
changed, 0 band disagreements**; seven views in `tests/test_renderer.c`:
**210,943 pixels, 0 changed, 0 disagreements**. The only pixels the distant
level moves inside the band are translucent water, and that is *bounded* by the
blend weight (96/256 = 95 of 255) and checked, not asserted — observed maxima
67 / 0 / 90. Full account in `LOD1_PERFORMANCE.md` §6.

Two further shading fixes came out of the horizon investigation and cost
nothing measurable: `MAX_FOG` 0.90 -> 1.00 so the far field converges to the
sky colour (and the haze path is then *provably* the same colour as fully
fogged terrain), and the texture distance raised to the fog distance so the
texture cutoff is no longer a straight line on level ground.

**Rejected after measurement, now superseded:** a distant fog cap (stop a
level or descending LOD1 ray at `MAX_FOG * fog`). It removed 22% more of the
walk and pulled the horizon from 166 to 86 blocks, changing 5.32% of pixels in
the horizon band (max channel delta 20) on `relief` — and once the occupancy
skip existed it bought no measurable time at all (21.425 vs 21.484 ms, inside
noise), because the steps it removed were the air steps the skip had already
made cheap. The `lod1_fog_steps` counter is kept so the measurement stays
reproducible. The cap was re-derived later against today's fog semantics (the
predicate is the exact expression `shade_hit` clamps on, climbing rays exempt,
the stop reporting the handoff haze) and that version measured **0 differing
pixels across twelve scenes with a real interleaved win**, so it is now the
shipping default; full account in `LOD1_PERFORMANCE.md` §10.

**Device measurement.** A performance overlay (`START` -> `PERF OVERLAY`) now
puts FPS, frame time, resident memory and a fixed-step stall count on the panel,
so the RG Nano can be measured without a shell. The procedure and the record
sheet are in `tests/benchmark-device.md` §6-7. **It has not been run on
hardware, so no device number exists in this repository.**

**Still not measured:** RG Nano FPS and RAM for the hierarchy. The 7x7 window
remains disabled pending a physical benchmark. LOD2 not started.

---

## 3. Stage profiling (host, 2026-09-24)

`tests/profile_stages.c`, two post-fix serial runs (60 frames each after
warm-up). Stage 3 is a simulated RGB565 conversion into heap memory; since this
pass it is kept observable with a checksum sink so the compiler can no longer
dead-store-eliminate it (it previously reported 0.0000 ms).

| Stage | 240x240 (ms, range of 2 runs) | Share | 160x160 (ms, range) | Share |
|---|---:|---:|---:|---:|
| 1. Game simulation (physics/input) | 0.0009–0.0024 | ~0.1% | 0.0006–0.0017 | ~0.1% |
| 2. Voxel render (DDA/textures/HUD) | 3.412–3.688 | ~98.5% | 1.614–1.739 | ~97% |
| 3. Framebuffer present (RGB565 blit, simulated heap) | 0.048–0.054 | ~1.4% | 0.047–0.050 | ~2.8% |
| **Total frame** | **3.461–3.744** | 100% | **1.661–1.791** | 100% |
| **Host FPS** | **267–289** | | **558–602** | |

Notes:

- The simulation stage stays at ~1–2 microseconds per frame even with the
  128x48x128 world: terrain generation happens once at startup and per-frame
  physics only touches the player's immediate neighbourhood.
- Stage 3 on the host is **not** `fbdev_present`: it writes a simulated RGB565
  image into ordinary heap memory, so it measures conversion cost only — not the
  device mmap write, not input polling, not frame pacing. The device build of
  the profiler (`-DMINENANO_DEVICE_FBDEV`, see `tests/benchmark-device.md`)
  presents through the real `/dev/fb0` instead.
- The renderer dominates the host profile, but this does **not** establish the
  RG Nano bottleneck. Only the device pass can do that.

---

## 4. Static memory confirmation (2026-09-24)

Source-level sizes re-confirmed against the current tree; the full budget is in
[`MEMORY.md`](MEMORY.md):

| Component | Confirmed bytes | Evidence |
|---|---:|---|
| Texture atlas (static) | **131,072** | `texture_atlas[ATLAS_BYTES]` with `ATLAS_BYTES = 128*256*4` (`src/renderer/voxel_renderer.c:20,33`) — matches MEMORY.md |
| Atlas file on disk | 131,141 | `assets/minenano-atlas.ppm` = 69-byte PAM P7 header + 131,072 payload (P7, WIDTH 128, HEIGHT 256, DEPTH 4) |
| Renderer staging buffer (static) | 230,400 | `render_buffer[240*240]` (`voxel_renderer.c:32`) |
| Chunk cache, block ids + meta (heap) | 1,638,400 | 25 columns x 8 sections x 4096 cells x 2 bytes; the 864x864x128 map is never allocated (was a 786,432-byte full-map array before MNR2) |
| Chunk cache, biome masks (heap) | 6,400 | 25 columns x 256 `uint8_t`, rebuilt from seed/version on load |
| ARM benchmark binaries | 84,948 / 102,436 | `benchmark_renderer_arm` / `profile_stages_device_arm`, static musl, verified ELF32 ARM EABI5 hard-float, no `PT_INTERP` |

Device RSS/peak RAM remains **NOT MEASURED** (checklist item in section 8).

---

## 5. Historical optimization results (Iteration 2)

Historical `tests/benchmark_renderer.c` results from Iteration 2, before the sky
cycle and before the cutout/RGBA renderer. Kept for trend comparison only; do
not mix these rows with section 2.

| Internal Resolution | Baseline Mean (ms) | Iteration 2 Mean (ms) | Delta | Iteration 2 Mean FPS |
|---|---:|---:|---:|---:|
| **240x240 (Native)** | 3.704 | **2.70 – 2.94** | **-21% to -27%** | **340 – 370** |
| **200x200** | 2.621 | **2.09** | **-20%** | **479** |
| **176x176** | — | **1.67** | — | **599** |
| **160x160** | 1.860 | **1.40 – 1.57** | **-16% to -25%** | **640 – 714** |

This was achieved **while the world grew 12x** (64x16x64 to 128x48x128), which
increases both cache pressure and per-ray work.

### What actually moved the needle

| Optimization | Effect |
|---|---|
| Incremental DDA cell index (replaces two integer multiplies per step) | **-15%** frame time on its own (240p: 3.73 -> 3.16 ms) |
| Traversal budget 40 -> 30 steps, paired with a unified haze colour | **-12%** (240p: 3.16 -> 2.87 ms) at no visible cost |
| `floorf()` replaced by an inline conversion | **0 host change** (x86 lowers it anyway) but removes **3 out-of-line libm calls per ray** on ARMv7 |
| Per-row sky/ground colour instead of per-pixel gradient | removes a division and a colour blend per sky pixel |
| Shift-based blend instead of per-channel integer division | removed an accidental regression introduced by the first haze pass |
| Face-light table instead of a branch chain | small, removes a branch per hit pixel |
| Distance LOD (no texture fetch past 13 blocks) | reduces the per-pixel texture work under the haze |
| Native-resolution render writes straight into the framebuffer | removes one 240x240 copy per frame |

Compiler flags (`-O3`, `-funroll-loops`, `-ffp-contract=fast`) were measured and
made less than 1% difference, so the build stays at `-O2` plus
`-fno-math-errno -ffp-contract=fast`.

---

## 6. The ARM-only trap: `floorf()`

Checked by compiling only to assembly for the target
(`zig cc -target arm-linux-musleabihf -mcpu=cortex_a7 -S`):

| Build | `bl floorf` call sites in `voxel_renderer.c` | Hardware rounding instructions |
|---|---:|---|
| Before | **5** (3 executed per ray) | 0 |
| After | **0** | inlined integer conversion |

At 240x240 the raycaster casts 57,600 rays per frame. Three libm calls per ray is
172,800 out-of-line calls per frame — around several million wasted cycles per
second on a 1.2 GHz Cortex-A7. This cost is **invisible in the x86 benchmark**,
which is why it survived the previous optimization pass. `game.c` had the same
problem in its noise functions and now uses the same helper.

## 7. Analysis: Native 240x240 vs. scaled modes

On a 1.54" IPS display with 240x240 physical pixels:

- **240x240 Native (default):** 1:1 pixel mapping, razor-sharp voxel edges and
  texture pixels. 57,600 rays per frame.
- **200x200 / 176x176:** non-integer scaling, so pixel widths alternate between
  1 and 2 physical pixels and edges shimmer.
- **160x160:** 1.5x non-integer scaling, the most visible shimmer, but the
  cheapest at 25,600 rays.
- **Estimated target performance on Allwinner V3s (Cortex-A7 @ 1.2 GHz):**
  with the Iteration-2 optimizations, native 240x240 was estimated at **25–35 FPS**
  and 160x160 at **45–60 FPS**. These remain **estimates**, not device
  measurements; the cutout path from Iteration 12 was not part of that estimate.
- **Recommendation:** keep native 240x240 as the default (it is what the release
  build ships) and use `RENDER SIZE: AUTO` in the pause menu when a scene becomes
  heavy; AUTO steps down the ladder to hold the frame budget and steps back up
  when the headroom returns.

---

## 8. Device (RG Nano) measurement checklist — NOT YET RUN

Nothing in this section has been executed. Host numbers above are a baseline
for comparison, not a substitute. Build/copy/run details live in
[`tests/benchmark-device.md`](../tests/benchmark-device.md); the short version:

### 8.1 Cross-compile the benchmarks (host)

```powershell
# Render-stage benchmark (avg/median/p95), static ARMv7 hard-float:
zig cc -target arm-linux-musleabihf -mcpu=cortex_a7 -O2 -DNDEBUG `
  -fno-math-errno -ffp-contract=fast -Wall -Wextra -static "-Wl,--strip-all" `
  -I include -I src/game -I src/renderer `
  tests/benchmark_renderer.c src/game/game.c src/game/save.c `
  src/renderer/sky.c src/renderer/voxel_renderer.c `
  -lm -o build/tests/benchmark_renderer_arm

# Stage profile with REAL /dev/fb0 present:
zig cc -target arm-linux-musleabihf -mcpu=cortex_a7 -O2 -DNDEBUG `
  -DMINENANO_DEVICE_FBDEV -fno-math-errno -ffp-contract=fast -Wall -Wextra `
  -static "-Wl,--strip-all" -I include -I src/game -I src/renderer `
  tests/profile_stages.c src/game/game.c src/game/save.c `
  src/renderer/sky.c src/renderer/voxel_renderer.c src/platform/rg_nano/fbdev.c `
  -lm -o build/tests/profile_stages_device_arm
```

Both were built successfully on 2026-09-24 (84,948 and 102,436 bytes; ELF32
ARM, EABI5 hard-float, static, no `PT_INTERP`). **Do not pass `-std=c11` for the
Linux target** — it hides `clock_gettime`/`fileno`; the host `.ps1` scripts use
it only because the Windows target takes the `_WIN32` code paths.

### 8.2 Copy to the device

Copy `build/tests/benchmark_renderer_arm`, `build/tests/profile_stages_device_arm`
and `assets/minenano-atlas.ppm` to the RG Nano by whatever the firmware allows
(SD card, USB storage, or `scp` if sshd runs), then on the device:

```sh
chmod +x benchmark_renderer_arm profile_stages_device_arm
export MINENANO_SAVE_DIR=/tmp/minenano-bench
mkdir -p "$MINENANO_SAVE_DIR"
```

### 8.3 Run on the device

```sh
# Stage profile with real present, whole adaptive ladder:
./profile_stages_device_arm minenano-atlas.ppm 60 240
./profile_stages_device_arm minenano-atlas.ppm 60 200
./profile_stages_device_arm minenano-atlas.ppm 60 176
./profile_stages_device_arm minenano-atlas.ppm 60 160

# Render benchmark: 300 frames per cell, avg/median/p95:
echo 'day_phase,width,height,frames,average_ms,median_ms,p95_ms,average_fps' > device-benchmark.csv
for res in 240 200 176 160; do
  for phase in 0.00 0.25 0.50 0.75; do
    ./benchmark_renderer_arm minenano-atlas.ppm 300 $res $phase >> device-benchmark.csv
  done
done
```

### 8.4 Record on the device

- [ ] Stage profile at 240/200/176/160: simulation, render, **real present**
      (`/dev/fb0` — note the printed bpp/pixel format), total; report mean and
      note the machine is on battery/charging.
- [ ] Benchmark CSV: avg/median/p95 ms and FPS per resolution x sky phase;
      compare against the section 2 host table.
- [ ] In-game full loop at `FPS LIMIT: OFF` for each `RENDER SIZE` (there is no
      on-screen FPS counter — use the profiler/benchmark numbers plus visible
      frame pacing), and confirm `RENDER SIZE: AUTO` steps the ladder as
      intended.
- [ ] Memory: `grep -E 'MemTotal|MemFree|MemAvailable' /proc/meminfo` before and
      after; during a run `grep -E 'VmPeak|VmHWM|VmRSS' /proc/<pid>/status`
      (or `pidof benchmark_renderer_arm`). Compare with the source-level
      ~1.39 MB reserved / ~1.89–2.13 MB transient-peak budget in MEMORY.md.
- [ ] World generation time at startup (synchronous, before first frame).
- [ ] Save directory actually writable on the shipped firmware (IMP-15) and
      save/load round-trip on the device.
- [ ] Record an open-sky view and a near-wall view separately; both harnesses
      render the fixed spawn view of seed `0x51ed2701`, so add the view
      description to every recorded number.

### 8.5 Known gaps of the current harness (device side)

- `benchmark_renderer` times the render stage only — no present, no input
  polling, no frame pacing. `profile_stages_device_arm` covers
  sim + render + real present, but still excludes `main.c`'s evdev polling,
  `nanosleep` pacing and launcher overhead.
- Neither harness exercises save I/O during the timed window.
- Mean/median/p95 come from the benchmark binary; the profiler prints means
  only. For full-loop p95 on device, time several profiler invocations or
  extend the profiler later — do not infer device p95 from host p95.
