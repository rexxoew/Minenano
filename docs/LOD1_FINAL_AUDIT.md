# LOD1 — audit of what actually exists

**Purpose:** before adding anything, say exactly what is in the tree, what the
tests prove, what is only partly there, and what is missing. Every claim below
names the file or the test that carries it. Nothing here is a plan.

**Status of the gate:** LOD1 correctness is proven on the host by construction
(see §3). Streaming, transitions, invalidation, worldgen agreement and input are
proven by tests. **Device frame times, frame rate and resident memory are now
measured in two sessions** (2026-09-25, `docs/NANO_PERFORMANCE_PROFILE.md` §2),
and the per-unit costs come from the `profile_version 2` file of §2.5 — the v1
file's walk costs were invalidated by the defect in §2.3 and are superseded.

Unless a line says otherwise, the performance numbers quoted here are **DESKTOP
BENCHMARK** figures from `docs/LOD1_PERFORMANCE.md`.

---

## 1. Inventory

### 1.1 Distant level — `src/game/lod.{c,h}`

| Piece | State |
|---|---|
| 2x2x2 cell aggregation over the full 128-block column | implemented, `lod1_derive_cell` |
| Cells generated from seed + global coordinate alone, never by downsampling the resident window | implemented; this is the property that makes the horizon cost no detailed columns |
| Bounded cache: 7x7 chunks of 16x64x16 cells = 810,088 bytes | implemented, verified by `lod_bytes()` and printed in every benchmark row |
| Lazy generation, nearest-first queue, one chunk per `lod_stream_step` | implemented |
| Per-section occupancy (4 flags per chunk), set only when a 16³-cell section is entirely air | implemented, invariant proven by `tests/test_lod.c` |
| Player-edit overlay: 256-entry ring, recomputed from live blocks, re-applied after regeneration | implemented, `lod1_apply_edit`; `tests/test_lod_invalidation.c` |
| Diagnostic counters (`LodStats`) | implemented, `MINENANO_TESTING` only — verified absent from the ARM binary |

### 1.2 Renderer — `src/renderer/voxel_renderer.c`

| Piece | State |
|---|---|
| Detailed walk with empty-section skip | implemented; byte-identity proven with the skip on and off |
| Detailed → distant handoff on the *same* ray, in LOD-scaled space | implemented, `handoff_distant` |
| Distant walk with its own empty-section skip | implemented; `tests/test_renderer.c` requires byte-identical frames with it on and off |
| Fog reaches the far limit exactly (`MAX_FOG` 1.00); texture distance = fog distance | implemented; the cache edge is invisible by construction |
| Contact shading and biome tint resolved only where the hit's own column resolves | implemented; the 28%-dark-horizon defect is fixed and measured |
| Per-pixel provenance map (`LOD_SOURCE_*`) | implemented, `MINENANO_TESTING` only |
| Runtime switches for every A/B (`lod_enabled`, `section_skip`, `lod1_section_skip`, `ray_budget`) | implemented; never used by the game |
| **Self-calibration stages** | implemented (`VOXEL_CALIB_*`), **new in this iteration** |

### 1.3 Streaming and storage

| Piece | State |
|---|---|
| Finite 864x864x128 world, 54x54 chunk columns in 4x4 region files | implemented |
| Bounded 5x5 detailed window (25 columns, ≈1.6 MiB), 7x7 disabled pending device evidence | implemented; the 7x7 path exists but is off |
| One bounded streaming unit per call (read, generate, write, publish) | implemented |
| Unloaded is never air: reads return bedrock, writes are rejected, rays stop in haze | implemented |
| Window shift deferred while columns are dirty; incremental flush | implemented |
| MNR2 persistence with two-slot alternating index and per-section checksums | implemented |

### 1.4 Instrumentation and tooling

| Tool | What it is for |
|---|---|
| `tests/automated_benchmark.c` | 10 deterministic scenarios x 5 configurations, no player input; CSV + summary; `--target=nano` calibrated model |
| `tests/lod_benchmark.c` + `tests/lod-benchmark.ps1` | the A/B that produced `docs/LOD1_PERFORMANCE.md`, including the interleaved A/B |
| `src/game/calib.c` + the `START` → `CALIBRATE` screen | the device instrument: 14 timed stages, writes `nano_profile.txt` |
| `START` → `PERF OVERLAY` | live FPS, ms/frame, RSS from `/proc/self/statm`, stall counter |
| `tests/render-preview.ps1` | one deterministic frame with every knob exposed (`-Lod`, `-Fog`, `-Steps`, `-Skip`, `-LodDist`, `-Height`, `-Size`) |
| `./run-performance-suite.sh` / `.ps1` | reproducible host suite, model run and ARM/QEMU build |
| `scripts/height_profile.c` | probes the generator along a view direction |

---

## 2. What the tests prove, and what they do not

19 checks run from `tests/run.ps1` (18 C binaries plus the atlas check). Green
in this iteration.

| Test | Property |
|---|---|
| `test_lod.c` | every section flagged empty really is all air; `lod1_probe` and `lod1_cell` never disagree |
| `test_lod_invalidation.c` | an edit inside the window updates the overlapping cell, survives regeneration, and is re-applied on a window shift |
| `test_lod_worldgen.c` | the distant cell is a function of seed + generator version + coordinate, and changes when the seed changes |
| `test_lod_streaming.c` | the cache fills, evicts and refills without leaving a hole |
| `test_lod_complete.c` | completeness matrix: terrain kinds, cardinal and diagonal directions, up and down, four camera heights, chunk/region boundaries, water, vegetation. No gap: a ray that resolves with the distant level off never becomes sky with it on. Nothing invented: every non-air distant cell contains a block the generator actually puts there |
| `test_lod_transition.c` | the handoff extends the ray and never shortens it; nothing resolves *inside* the window from the distant side |
| `test_renderer.c` | seven very different views: 210,943 detailed-band pixels, 0 changed, 0 band disagreements; distant-skip on/off byte-identical frames; 9,800 rays at the section corner with no budget burn |
| `test_lod_input.c` | the L tap/hold machine at 120/160/200 ms over 312 presses per run: max 1 placement edge per frame, 0 double triggers |
| `test_calib.c` | **new**: every runnable stage reports work and a positive cost; a stage that cannot run is reported unavailable, never zeroed; the profile carries every measured key |
| `test_game.c`, `test_world.c`, `test_region_store.c`, `test_worldgen.c`, `test_sky.c`, `test_input_map.c`, `test_input_events.c`, `test_input_tap_hold.c`, `test_controls_integration.c` | game logic, world cache and streaming, MNR2 round trips, worldgen determinism, sky phases, the input parser, tap/hold and menu integration |

**What none of them prove:** frame rate, memory or microSD latency on the RG
Nano. Every number any of them prints is a host number.

### 2.1 The one property that had to be proven rather than argued

"The distant level does not change the near field" is a claim about pixels, and
it was originally supported by eyeballing two images. It is now supported by a
provenance map: the renderer reports which path produced each pixel, and the
test requires the two frames to agree on *which* pixels are detailed and
requires every detailed pixel to be byte-identical. 210,943 pixels across seven
views, zero exceptions. The one bounded exception — translucent water, where the
pixel is a blend with whatever is behind it — is excluded from the claim and
bounded by the blend weight, with the harness printing a failure if it is ever
exceeded.

---

## 3. Partial, deferred, or missing

| Item | State | Why |
|---|---|---|
| LOD2 / LOD3 / LOD4 | **not started** | gate: a clean device per-unit profile and the physical input sheet first. The occupancy skip removed the waste LOD2 would have papered over |
| 7x7 detailed window (49 columns, ≈3.2 MiB) | implemented, **disabled** | needs a device memory measurement to authorise ≈1.6 MiB more; the device measures 3,568 KiB resident total, which does not leave room for it by inspection |
| Distant fog cap | implemented, measured, **removed** | bought no measurable time once the occupancy skip existed; pulled the horizon from 166 to 86 blocks. Kept documented in `LOD1_PERFORMANCE.md` §7 |
| `shade_hit` cost as a unit term | **not modelled** | the model is a measured lower bound on the host (0.51–0.79 of the frame) and is not yet bounded on the device: `NANO_PERFORMANCE_PROFILE.md` §4.2 scores it at 0.82–1.66 there, against a `dda_ns` that the §2.3 setup-inside-the-clock defect invalidated; the per-cell term is unusable until a `profile_version 2` file replaces it |
| DDA calibration stage vs the real walk | **duplicated arithmetic** | a chunk has to be a fixed number of steps, which `cast_impl` cannot give without a counter in the hot path. Mitigated by measuring `cast()` beside it and checking the two agree in §3.1 of `NANO_PERFORMANCE_PROFILE.md` |
| Region-file write cost during play | not measured | autosave peaks, not steady-state, and a 64 MB device's save peak is the interesting number |
| Frame-rate target on device | **answered: not met** | 17.3 FPS with the distant level off and 11.2 with it on, against a 30 FPS budget — and LOD1 is 54% of the gap, not all of it |
| `MINENANO_TESTING` counters in the device build | verified absent | the release step greps the ARM binary |

---

## 4. Risks worth naming

1. **The calibrated model is a lower bound, and its largest input depends on the
   camera pose.** On the host it is 0.51–0.79 of the measured frame; on the
   device, with the v2 profile, 0.56–1.21 (it was 0.82–1.66 with the v1 one). The
   spread is not the costs, it is the pose: across two 96-pose sweeps the walk
   stages' `ns/unit` varies **1.6–1.8x (DDA), 8–10x (cast), 2.0–2.2x (section
   skip)**, so the model applies one pose's cost to a host run standing elsewhere.
   `NANO_PERFORMANCE_PROFILE.md` §2.5 has the sweep, §4.2 the bands.
2. **The DDA stage measures a copy of the walk's arithmetic.** If `cast_impl`'s
   inner loop changes, the copy can drift. The `CAST RAY` stage is the tripwire;
   nothing enforces it automatically.
3. **`lod_bytes` is a fixed pool.** A future change that makes it grow with view
   distance would break the memory argument silently. The benchmark now prints
   it per row, so a change is visible, but it is not asserted.
4. **The `PERFORMANCE CALIBRATION` screen has never been run on hardware.** Only
   its logic and its stage contracts are tested. Its panel layout is verified by
   code inspection and the renderer's smoke test, not by a photograph.
