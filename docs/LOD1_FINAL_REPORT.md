# LOD1 — final report

**Question this phase had to answer:** is LOD1 correct, what does it cost, and
can that cost be known on the RG Nano without relying on someone playing for ten
minutes and forming an impression?

**Answer, in one line:** LOD1 is correct, its host cost is measured and
attributed, and the device's own cost is now measured too — **+31.5 ms per frame,
+54%, 17.3 -> 11.2 FPS on the RG Nano** — by the in-game calibration instrument.

Every number below is labelled **DEVICE**, **HOST**, **MODEL** or
**NOT MEASURED**. There is no fifth category, nothing is inferred from one to the
other without saying so, and a model figure is never promoted to a measurement.

---

## 1. Is LOD1 functional?

Yes, on the evidence listed in `docs/LOD1_FINAL_AUDIT.md` §2: nineteen checks
green, including a completeness matrix (terrain kinds, eight directions, four
camera heights, chunk and region boundaries, water, vegetation), a transition
matrix (556 rays extended, 0 shortened; 1,600 rays at the window boundary with 0
resolved inside it), a streaming matrix, an invalidation matrix, a worldgen
contract, and a measured equivalence claim over 210,943 detailed-band pixels
with 0 changes and 0 band disagreements.

"Functional" here means every property the phase listed is carried by a test
that can fail. It does **not** mean "verified on the device": that is §11.

## 2. What does it cost?

**HOST, measured, interleaved A/B** (`docs/LOD1_PERFORMANCE.md` §5): the distant
level costs **+5.41 ms** on `relief` (+35%), **+2.32 ms** on `flat` (+20%),
**+1.86 ms** on `water` (+10%) at the shipping configuration, 240x240, on the
Ryzen 5 4600G. The regression that prompted this phase — +8.62 ms on `relief` —
was real, and the occupancy skip recovered **−3.46 ms** of it, with the two
independent measurements closing on each other within 3%.

**DEVICE, measured, two sessions** (`docs/NANO_PERFORMANCE_PROFILE.md` §2.1, §2.5):

| session | distant off | distant on | LOD1 cost |
|---|---:|---:|---:|
| first | 57.82 ms (17.3 FPS) | 89.30 ms (11.2) | +31.48 ms (+54%) |
| second, v2 profile | 67.04 ms (14.9 FPS) | 95.65 ms (10.5) | +28.61 ms (+42.7%) |

Both are whole `voxel_renderer_draw` calls on the handheld, not model output. The
sessions ran at different poses, so the difference between them is the scene and
not a regression; what they agree on is the shape. **The distant level costs +29 to
+31 ms, and the device is below 30 FPS with it switched off** — 57.8 to 67.0 ms
against a 33.3 ms target, a gap of **24.5–33.7 ms, 42–50% of the frame, before the
distant level is switched on at all.**

**Where the frame goes, measured** (§2.5, device costs against the device's own
frames): traversal of cells is **~73%**, shading arithmetic ~6.7%, texture fetch
~2.6%, framebuffer store ~1.3%, and ~16% is work none of those terms covers. The
traversal share carries a caveat in §2.5 — the per-unit cost is pose-dependent —
but it cannot fall below ~46%, and **the two terms the plan listed after the DDA
(shading, framebuffer) sum to ~8% of the frame**: making both free would save about
5 ms of 67. That is the correction this phase's measurement makes to the plan, and
it is the reason the target is discussed in terms of cells and pixels rather than
in terms of `shade()`.

The host and device figures are **not** a scale factor to convert between, and
neither is quoted as one: the host number is an interleaved A/B at a prescribed
pose, the device number is one scene the handheld happened to be standing in.
What they agree on is direction and mechanism — the distant walk is a larger
share of the device's frame (+54%) than of the workstation's (+35%), because on
an in-order Cortex-A7 the extra traversal is not hidden by an out-of-order core.

## 3. What does the memory gain buy?

The distant level covers **224x224 blocks** of horizon (49 chunks, 810,088 bytes)
for **16.1 bytes per block of ground**, against **257 bytes per block** for the
detailed window (1,645,000 bytes for 80x80 blocks). Sixteen times cheaper per
unit of area, and — the point of the design — it costs the detailed window
**zero extra columns**: `world_ready_columns` is 25 in every measured
configuration, with the LOD1 cell count varying from 280,804 to 1,690,475 across
scenes. `docs/NANO_MEMORY.md` has the full budget and its caveats.

## 4. What visual distance is reached?

**HOST:** horizon 52.9 → **166.5 blocks** (`relief`), 44.9 → **98.8** (`flat`),
36.4 → **55.0** (`water`), with the FAR preset's fog at 96 blocks. The cache edge
is invisible by construction rather than by luck: `MAX_FOG` is 1.00, so terrain
at the fog distance is exactly the fog colour, which is exactly the horizon sky
colour, which is exactly what the haze path returns for unloaded data.
**NOT MEASURED:** on the device.

## 5. How many fully resident chunks remain?

**25 detailed columns** (5x5, the whole pool, ≈1.6 MiB) and **49 distant chunks**
(7x7, 810,088 bytes), constant across every scenario, configuration and frame
count measured. `run-performance-suite.sh` prints both in every CSV row.

## 6. Are there barriers?

No, and the answer is not "we looked and it seemed fine". The reported horizon
limit was investigated as six falsifiable hypotheses. It was **not** a fog plane,
a streaming edge, a cache edge, an LOD selection error or the distant level
filling the sky as terrain. It was a **real worldgen plateau** (height 74–81 over
more than 200 blocks, which silhouettes as a straight top edge) made to *look* like
a wall by three shading defects, each measured and fixed: a uniform 28% darkening
from counting unloaded neighbours as solid, fog saturating at 0.90 and leaving a
flat slab, and textures stopping before the fog swallowed the detail. Full
evidence in `docs/LOD1_DEBUG.md`.

## 7. Are there gaps?

No. `tests/test_lod_complete.c` requires that a ray resolving terrain with the
distant level off never becomes open sky with it on, across the full matrix, and
it holds. Sky in the LOD-on frame only ever comes from leaving the finite world
(`miss_world` / `miss_lod1`), never from a budget stop or a missing cell.

## 8. Are there transition errors?

No. At the handoff, 556 rays resolved on both levels, 556 extended and 0
shortened. At the window boundary, 1,600 rays were checked: 0 resolved inside
the window from the distant side, and 0 read as haze outside it. The section-corner
stall found in the previous iteration (a two-cell cycle costing 2.38% of rays) is
fixed, and 9,800 rays at the exact corner now burn **0** budget.

## 9. What is the cost on the PC?

Answered in §2 and §12, and reproducible in one command:

```text
./run-performance-suite.sh            # build/perf-host.csv, 10 scenarios x 5 configs
```

The suite reports median, p95, p99, worst, mean, average and minimum FPS,
over-budget frame count, and — per row — rays, LOD0 and LOD1 cells, world
lookups, distant probes, section skips, cache hits and misses, distant hits,
fog-wasted steps, `lod_bytes`, resident distant chunks and resident detailed
columns. Every cost claim can be traced to a mechanism instead of to "the
raycast".

## 10. What is the cost on ARM / QEMU?

**NOT MEASURED.** `qemu-arm` is not installed on the machine this was done on,
and the suite refuses to pretend otherwise: `./run-performance-suite.sh --device`
cross-compiles a static `arm-linux-musleabihf -mcpu=cortex_a7` binary and, when
no emulator is present, prints the exact command to run elsewhere. QEMU could
establish that the ARM path runs and that deterministic results agree with the
host; it could not establish a frame rate, because its machine is not a V3s.

## 11. What is the measured cost on the RG Nano?

**MEASURED, 2026-09-25, twice** (`docs/NANO_PERFORMANCE_PROFILE.md` §2), by the
device's own calibration screen:

| | session 1 | session 2 (`profile_version 2`) |
|---|---:|---:|
| whole frame, distant level off | **57.82 ms** (17.3 FPS) | **67.04 ms** (14.9 FPS) |
| whole frame, distant level on | **89.30 ms** (11.2 FPS) | **95.65 ms** (10.5 FPS) |
| LOD1 cost | **+31.48 ms (+54%)** | **+28.61 ms (+42.7%)** |
| resident memory | **3,568 KiB** | **3,636 KiB** |
| pose recorded | no — the key did not exist yet | yes (423.6, 91.6, 444.0), yaw 26.55, pitch −0.10 |

The two sessions ran at different poses, so the gap between them is the scene, not
a regression. LOD1 costs the device **+29 to +31 ms** either way, and the device is
below 30 FPS with the distant level *off*, so the frame-rate gap is not LOD1's
alone.

Still unmeasured on the device, and named as such: the visual distance reached,
and the physical L tap/hold behaviour. Still *imperfect*, and now quantified: the
walk stages' `ns/unit` varies with the camera pose by 1.6x, 2.2x and 8.1x (§2.5 of
the profile document), so a per-unit cost pins a pose as much as a machine.

What produced this is the instrument and the procedure:

- `START` → `CALIBRATE` runs 14 timed stages for a fixed wall-clock budget each
  and writes `nano_profile.txt` (device nanoseconds per unit, plus the device's
  resident memory) into the save directory. No shell, no playing, no eyeballing.
- `START` → `PERF OVERLAY` shows live FPS, ms/frame, RSS and a stall counter.
- `tests/benchmark-device.md` §6 is the measurement sheet, and §7 the physical
  L tap/hold checklist.

That session has now happened once, and the numbers in §2 and §11 came out of it.
A second one — ten seconds long — is what replaces the starred per-unit costs in
`docs/NANO_PERFORMANCE_PROFILE.md` §2.2.

## 12. What does the calibrated model say?

The model applies the device's measured cost per unit to a host run's work
counters:

```text
model_ns = pixels x (pixel_ns + shade_ns) + cells x dda_ns + texels x texture_ns
```

Three terms and no fitted parameter. The world-lookup and distant-probe counters
are deliberately **not** terms: they mix a cached array read with a per-chunk
column resolve that costs roughly thirty times more, and pricing the total with
the standalone figure overcounted the device's own frames by about 1.9x. They
stay in the profile as diagnostics.

Scored on the host, with a host profile, it lands at **0.51–0.79 of the measured
frame, median 0.63** over 50 rows: a **lower bound**, about 60% of a frame
accounted for. The gap is the part of a frame no isolated microbenchmark can see
— cache and register pressure across interleaved loops, per-hit extras, the sky
path.Scored against the device's own frames (20 rows that have a device frame to be
scored against, the run pinned to the profile's seed) the answer depends on which
profile is applied, and that is the whole story of this section:

| profile | model / measured |
|---|---|
| v1 — walk costs with their setup inside the clock | **0.82–1.66, median 1.38** |
| **v2 — setup outside the clock** | **0.56–1.21, median 0.84** |
| host profile against host frames, for scale | 0.51–0.79, median 0.63 |

The v2 row is the first device number in this report that rests on a usable
per-cell cost, and it lands where the host does: **the model is a lower bound on
the device too.** The v1 row is kept because of what it shows about the failure
mode — the same three terms, on the same frames, moved from a median of 1.38 to
0.84 when the per-cell cost was replaced by a measured one, and that cost itself
moved only 8.7% (31.06 → 28.37 ns/cell). An earlier revision of
`NANO_PERFORMANCE_PROFILE.md` had claimed a validation of 0.99–1.00 on the
strength of two rows out of twenty, from a run that was not even on the device's
world.

**The model's weakness is now measured as well.** The walk stages' `ns/unit`
depends on the camera pose by **1.6–1.8x (DDA), 2.0–2.2x (section skip) and 8–10x
(cast)** — the ranges are two sweeps, because the individual ratios move a third
run to run —
and the model applies one pose's cost to a host run at another pose. That is a
systematic error, it is why the v2 band is wider than the host's, and it is the
reason §2 above treats the *frame stages* as the decision instrument and the
per-unit costs as inputs with a named weakness.

**What the model is good enough for** is the question the phase asked — where the
frame goes: traversal ~73% of the device's frame (~46% at worst, given that
spread), shading arithmetic ~6.7%, texture ~2.6%, framebuffer ~1.3%, unexplained
~16%. That ordering is robust to a 1.6x error in the traversal cost; a 0.3 ms
figure next to a 45 ms one is not, and the plan's shading-then-framebuffer steps
were sized as if it were. Remove it at the share the host measured (0.515) and the same suite
lands at **0.46–0.90, median 0.73**: the host's band, computed from the device's
numbers. That is a prediction from an assumption about how a defect's share
transfers between cores, so it is labelled a prediction, and the clean re-run is
what tests it.

**Nothing here is comparable across worlds.** The device's frame stages rendered
one particular world, recorded as `seed` in the profile, and the suite's default
is another. `run-performance-suite.*` now pins both the host and the model run to
the profile's seed whenever a profile is applied, and the benchmark prints a
warning and refuses to present the comparison as valid when the two differ.

## 13. What is the largest remaining limitation?

**The per-unit walk costs are pose-dependent, by up to 10x across two sweeps.**
The v2 profile
records the pose, so the weakness is pinned rather than hidden, but a per-unit
cost answers "what did this operation cost at one camera position". Any claim that
rests on one — including the term shares in §12 — inherits that. The frame stages
do not: they measure the real draw path at a real pose, which is why the headline
numbers in §2 are safe and the shares in §12 are labelled with a range.

**And the instrument is still blind inside the frame.** The model attributes the
frame by multiplying a per-unit cost by a host work count. A *measurement* would
attribute it by difference, on the device, at the device's pose: differential
frame stages — the same frame with shading forced off, with textures off, at a
lower resolution — answer it in one session with no model in the path. That is the
next instrument, and it should come before the next optimisation.

Still open, and it needs hands rather than code: the physical L tap/hold sheet.

---

## The gate

| Requirement | State |
|---|---|
| An automated benchmark exists | yes — 10 scenarios x 5 configs, no player input, one command |
| LOD1 correctness proven | yes — completeness and transition matrices, proven no-gap |
| Streaming proven | yes — `test_lod_streaming.c` |
| Transitions proven | yes — handoff and boundary matrices |
| Memory measured or modelled | pools measured and verified; **device RSS measured twice — 3,568 and 3,636 KiB**, recorded as `resident_kib` in both profiles |
| Performance quantified | **yes on the host and on the device, twice** — 57.82 / 89.30 ms and 67.04 / 95.65 ms; the per-unit walk costs are usable as of `profile_version 2`, with the pose caveat of §13 |
| Barriers ruled out | yes — six hypotheses tested, cause proven to be worldgen plus three shading defects, all fixed |
| Input validated | validated on the host at 120/160/200 ms, 0 double triggers; **physical buttons not validated** |

The two device rows closed across two hardware sessions, and the model row is the
one that moved twice: scoring it on the device's own world showed it was not the
validated estimator an earlier revision claimed (0.82–1.66), and replacing the
per-cell cost with a measured one brought it back to a lower bound (0.56–1.21).
What is open is two follow-ups
rather than a missing session — a set of differential frame stages, so the frame
can be attributed by measurement at the device's own pose, and the physical button
sheet. **LOD2 has not been started, and
the gate says it must not start until those close:** the clean profile is what
makes a device estimate trustworthy instead of directionally right.

## Deliverables

| Artefact | Where |
|---|---|
| `dist/minenano.opk` | regenerated and verified this iteration (ARMv7 static, SquashFS gzip, checksummed in `dist/SHA256SUMS.txt`) |
| Reproducible release | `./build-release.sh` (also `build-release.ps1` on Windows) |
| Reproducible performance suite | `./run-performance-suite.sh` (also `.ps1`) |
| Device instrument | `START` → `CALIBRATE`, writing `nano_profile.txt` |
| Evidence | `docs/LOD1_PERFORMANCE.md`, `docs/LOD1_DEBUG.md`, `docs/NANO_PERFORMANCE_PROFILE.md`, `docs/NANO_MEMORY.md`, `docs/LOD1_FINAL_AUDIT.md` |
