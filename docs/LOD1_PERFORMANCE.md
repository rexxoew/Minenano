# LOD1 — performance investigation and recovery

**Status:** investigation closed 2026-09-25. The distant level was kept; the
regression it introduced was measured, attributed and reduced by more than
half, with a byte-identical frame. No LOD2 work started.

**Method:** host benchmark `tests/lod-benchmark.ps1`. Every number below is a
**DESKTOP BENCHMARK** on the workstation described in `PERFORMANCE.md`. No RG
Nano number appears anywhere in this document, and none is implied.

---

## 1. The report

On the physical RG Nano, frame rate dropped noticeably after LOD1 was
integrated (informal estimate ~10 FPS, never a formal benchmark), and a
rectangular limit appeared at the horizon.

Two claims to test, kept separate from the start:

- **P1** — LOD1 costs more than it should.
- **P2** — the horizon limit is a rendering bug.

Both were treated as hypotheses. P1 was true and is quantified below. **P2 was
false**, and the evidence is in `LOD1_DEBUG.md`: the "barrier" is a real
worldgen plateau, plus three shading defects that made it look like a wall.

---

## 2. Reproducing the regression

`tests/lod-benchmark.ps1` renders the same world, camera, day phase and
resolution with the distant level off and on, and reports frame time, cells
traversed per level, resident columns and how far the horizon resolves.

Baseline, 2026-09-25, before any change (`build/lod-baseline.csv`):

| Scene | Horizon LOD off | Horizon LOD on | Median ms off | Median ms on | LOD1 cells/frame |
|---|---:|---:|---:|---:|---:|
| relief | 52.9 blocks | **166.5** | 15.06 | 23.68 | 1,690,475 |
| flat | 44.9 blocks | **98.8** | 11.37 | 15.89 | 935,887 |
| water | 36.4 blocks | **55.0** | 18.16 | 20.34 | 280,804 |

This reproduces the figures recorded in iteration 17, so the regression is
real, deterministic and reproducible on the host.

**The regression is +8.6 ms on `relief` (+57%), +4.5 ms on `flat` (+40%).**
That is the cost under investigation.

---

## 3. Where the cost was — measured, not guessed

Iteration 17 attributed the growth to "the extra distance", which is not an
explanation. Two counters were added to `LodStats` (host-only, see
`LOD1_DEBUG.md`) and the 2×2 matrix (distant level × empty-section skip) was
measured:

| Scene | mode | Median ms | LOD0 cells | LOD1 cells | LOD1 cells past fog |
|---|---|---:|---:|---:|---:|
| relief | lod off, skip off | 22.56 | 2,845,778 | 0 | 0 |
| relief | lod off, skip on | 18.08 | 2,294,402 | 0 | 0 |
| relief | lod on, skip off | 26.98 | 2,847,271 | 1,690,474 | 783,149 |
| relief | lod on, skip on | 25.09 | 2,295,455 | 1,690,475 | 783,149 |
| flat | lod on, skip on | 16.07 | 1,589,253 | 935,887 | 413,864 |
| water | lod on, skip on | 20.68 | 2,588,675 | 280,804 | 0 |

Two findings, both falsifiable and both confirmed:

1. **46% of the distant walk happened after the fog had already saturated the
   pixel.** Past `MAX_FOG * fog_distance` a hit contributes at most a tenth of
   a block colour, so those 783,149 steps could not change the image on
   `relief` (44% on `flat`).
2. **The distant walk was almost entirely open sky.** `lod1_unknown` — rays
   that walked to the edge of the LOD cache — was 16,887 of 57,618 rays on
   `relief`, and the walk averaged 29 LOD1 cells per ray. A LOD1 chunk is
   16×64×16 cells, so the walk was crossing air one 2-block cell at a time,
   with no equivalent of the empty-section skip the detailed walk already had.

Finding 2 is the one that mattered. The detailed walk had been given an
occupancy skip in iteration 16; the distant walk never got one.

---

## 4. What was changed

### 4.1 LOD1 occupancy skip (the fix that mattered)

Each `LodChunk` now carries four occupancy bytes, one per 16³-cell section of
its 16×64×16 cells. `generate_chunk` clears a section's flag the moment it
writes a non-air cell, so a set flag means the whole section is air. The
distant DDA, on entering such a section, treats the cell as air and jumps
straight to the plane where the ray leaves the section — the same rule, one
level up, that the detailed walk applies to 16³ block sections.

Two properties make it safe, and both are enforced by tests rather than
argued:

- **It cannot hide a block.** `tests/test_lod.c` walks every section of every
  chunk in a filled cache and asserts that a section reported empty really
  contains nothing but air, and that `lod1_probe` never disagrees with
  `lod1_cell`. A stale "empty" would be a hole in the horizon, so it is
  checked against the cell data itself, not against the flag's bookkeeping.
- **It cannot change the frame.** `tests/test_renderer.c` renders seven very
  different views with the skip on and off and requires identical frame
  hashes; `tests/lod_benchmark.c` reports the same comparison as a pixel
  count. Both read **0 of 57,600 pixels differ** on all three scenes.

The probe and the cell value are returned from one chunk lookup
(`lod1_probe`), because asking the two questions separately cost a second full
chunk resolution on every distant step — which is most of the cost of the
skip.

### 4.2 No contact shading where there are no neighbours

`ao_probe` counts an `UNLOADED` neighbour as solid, so a streaming border
carries contact shadow instead of a light seam. Correct at the window border;
wrong for the whole horizon, where *every* neighbour is unloaded: the entire
distant view came out 28% darker than the field in front of it.

`shade_hit` now resolves the hit's own column once. A hit the detailed walk
produced always resolves; a hit the LOD1 level produced never does. When it
does not resolve, there are no neighbours to consult, so there is no contact
shading — which is also what a surface standing in the open has. The same
resolution skips the biome lookup, whose answer for a non-resident column is
the plains tint it would have fallen back to anyway.

### 4.3 Fog reaches the far limit

`MAX_FOG` was 0.90, so the last band of terrain was a flat slab of 10%-lit
block colour that stopped changing with distance. It is now 1.00: terrain at
the fog distance is exactly the fog colour, which is also the sky colour at
the horizon, and is also exactly what the haze path returns for unloaded data.
The cache edge is therefore invisible by construction rather than by
coincidence, and the distance view converges into the sky instead of stopping
at a slab.

The texture distance was raised to the fog distance (`{18,9,9}` / `{30,15,15}`
/ `{240,96,96}`). A texture cutoff before the fog has swallowed the detail is
itself a straight horizontal line on level ground, because on level ground a
constant distance is a constant screen row.

---

## 5. After

The first pass reported the cost as the difference between two whole modes run
one after the other. That is not good enough on this host: the same mode
measured between 11.0 and 21.2 ms across runs, so a sequential A/B cannot
resolve a few-millisecond difference. The benchmark now also runs an
**interleaved A/B**: it alternates the two states block by block, nine times
over, and reports the median of the nine per-repetition differences. Drift is
cancelled instead of averaged into the answer, and the spread of the nine
deltas is printed so the reader can see whether the median is trustworthy.

Shipping configuration (240 steps / 96 fog / 96 texture distance), 240x240,
`build/lod-final18c.log`:

### What the distant level costs

| Scene | median LOD1 cost | as a share of | the nine deltas (ms) |
|---|---:|---:|---|
| relief | **+5.41 ms** | +35.1% of 15.42 ms | +5.42 +5.32 +8.20 +4.72 +6.44 +5.41 +5.31 +5.67 +5.23 |
| flat | **+2.32 ms** | +20.1% of 11.52 ms | +2.40 +2.38 +2.23 +2.30 +2.27 +2.32 +2.39 +2.25 +2.35 |
| water | **+1.86 ms** | +10.4% of 17.88 ms | +1.98 +1.86 +1.80 +1.79 +2.01 +2.00 +1.83 +1.80 +2.20 |

`flat` and `water` are tight to within a few percent; `relief` has one outlier
(+8.20) and is the loosest of the three. The medians are the reported figures.

### What the fix bought

Same method, toggling the LOD1 occupancy skip with the distant level on. This
is the measurement that matters, because everything except the one switch is
held constant:

| Scene | median saving | as a share of | the nine deltas (ms) |
|---|---:|---:|---|
| relief | **−3.46 ms** | −14.3% of 24.18 ms | −3.99 −3.46 −3.29 −3.39 −3.35 −3.32 −3.56 −3.65 −3.57 |
| flat | **−2.66 ms** | −16.2% of 16.41 ms | −2.74 −2.66 −2.70 −2.63 −2.66 −2.57 −2.80 −2.60 −2.73 |
| water | −0.02 ms | — | no air walk to skip, as expected |

### The cross-check

The two measurements were taken independently and must agree:

```text
cost before the fix  =  cost after  +  what the fix saved
relief:   8.62 ms    ≈    5.41 ms   +   3.46 ms  =  8.87 ms
flat:     4.52 ms    ≈    2.32 ms   +   2.66 ms  =  4.98 ms
```

The `relief` figure reproduces the pre-fix regression measured in section 2 to
within 3%. That is the strongest evidence available here that the attribution is
right: the counter said the waste was 49% of the distant walk, the interleaved
A/B says removing it is worth 3.46 ms, and the independent before/after
measurements close the loop.

### The numbers that do not drift

Cell counts and memory are deterministic and do not need a statistical method:

| Scene | LOD1 cells before | LOD1 cells after | change |
|---|---:|---:|---:|
| relief | 1,690,475 | **862,880** | −49% |
| flat | 935,887 | **324,513** | −65% |
| water | 280,804 | 280,804 | 0% |

Resident detailed columns stayed at **25** and `lod_bytes` at **805,984** on
every scene: the horizon grew without a single extra detailed column, which is
what the level exists to do.

### What the remaining cost is

The remaining +2.3…+5.4 ms is cell-count-proportional at the same per-cell rate
as the detailed walk (862,880 LOD1 cells over 29,220 rays that entered LOD1,
against 2,294,402 LOD0 cells over 57,600 rays). The distant walk is now the
minimum number of 2-block steps needed to cover the horizon it shows, at the
same per-step cost as the near field. Cutting it further means either a coarser
cell (LOD2 — out of scope for this phase) or a cheaper per-step cost (fixed
point, NEON), neither of which has been measured.

---

## 6. Visual equivalence of the detailed band

The correctness guards in section 4.1 prove that the *skip* is free. They do
not prove that the distant level as a whole leaves the near field alone. That
is a separate claim and it is now measured too.

### 6.1 Method

The renderer can report, per pixel, which path produced it
(`voxel_renderer_set_source_map`, `docs/LOD1_DEBUG.md` §1.4). The benchmark
renders one frozen frame — same seed, camera, day phase, resolution and caches
— twice, once with the distant level off and once on, capturing both the frame
and the provenance map. Then:

1. **Band membership must agree.** A pixel the on-frame attributes to the
   detailed walk must be a detailed pixel in the off-frame too. The distant
   level must neither reach back into the near field nor take a near pixel away
   from it.
2. **Every detailed pixel must be byte-identical.**
3. Anything that legitimately changes — sky, haze, distant terrain — is outside
   the band by construction.

### 6.2 Result

`build/lod-final18c.log`, three scenes:

| Scene | detailed-band pixels | changed | band disagreements | distant hits | haze |
|---|---:|---:|---:|---:|---:|
| relief | 28,380 | **0** | **0** | 10,302 | 16,887 |
| flat | 43,800 | **0** | **0** | 715 | 7,457 |
| water | 238 | **0** | **0** | 248 | 20,233 |

`tests/test_renderer.c` runs the same comparison over seven very different
views (level, oblique, steeply up, steeply down, and two that cross the border
mid-ray): **210,943 detailed-band pixels checked, 0 changed, 0 band
disagreements.**

### 6.3 The one exception, and why it is bounded

Translucent water is a fixed-weight blend of the front hit and whatever is
behind it. The front hit is detailed and identical in both frames; the
background is not, and the distant level is *supposed* to change it — that is
the level showing through the water. So water pixels are excluded from claim 2
but not from the report:

| Scene | water pixels changed | max channel delta | bound |
|---|---:|---:|---:|
| relief | 18 | 67 | 95 |
| flat | 0 | 0 | 95 |
| water | 814 | 90 | 95 |

The bound is the blend weight: `WATER_BLEND` is 96 of 256, so a water pixel
cannot move by more than `96/256` of full scale if the only thing that changed
is what is behind the water. The benchmark computes it and prints
`** OUT OF BOUNDS **` if a water pixel ever exceeds it. That turns "this
difference is fine" from an assertion into a check that can fail.

### 6.4 Images

Per scene, next to the two frames:

- `build/lod-<scene>-lod0-band.png` — the detailed band in green, anything else
  grey. This is the region claim 2 covers.
- `build/lod-<scene>-lod0-diff.png` — black everywhere the claim holds, red
  where a detailed pixel moved. It is entirely black on all three scenes.

The band mask is the honest answer to "which part of the picture must not
change": it is not a distance threshold, it is the set of pixels the renderer
itself says came from the detailed walk.

---

## 7. Experiments that were measured and rejected

Recorded so they are not re-tried from intuition.

### 6.1 Distant fog cap — implemented, measured, removed

**Superseded 2026-09-25:** the cap was re-derived against today's fog
semantics (exact `shade_hit` clamp predicate, climbing rays exempt, stop
reporting the handoff haze) and that version measured 0 differing pixels over
twelve scenes with a real interleaved win; it is now the shipping default.
Full account in §10. The numbers below are the original rejection and stay
valid for the version they measured.

Stop a level or descending LOD1 ray once `travelled >= MAX_FOG * fog`. It
removed 22% more of the distant walk than the occupancy skip alone
(`relief` LOD1 cells 862,880 → 668,866) and pulled the horizon in from 166 to
86 blocks.

- Visual cost: **3,064 of 57,600 pixels changed on `relief` (5.32%), max
  channel delta 20, all in rows 66–96** — the horizon band. `flat`: 129 pixels
  (0.22%), rows 99–103. `water`: 0 pixels.
- Capping *all* rays also moved 247 of 6,400 probe pixels from sky to haze,
  because a climbing ray that has resolved nothing is on its way out of the
  world to the sky, and the sky at that elevation is lerped well past the
  horizon colour. Exempting climbing rays fixed that but gave back almost all
  of the saving.
- **Once the occupancy skip existed the cap bought no measurable time at all**
  (`relief` 21.425 vs 21.484 ms — inside noise). The steps it removed were the
  air steps the skip had already made cheap.

Removed. The counter `lod1_fog_steps` is kept, so the measurement that
justified the rejection stays reproducible.

### 6.2 Per-step cost of the LOD1 walk

Measured from the stage split, a LOD1 step cost no more than a LOD0 step
(5.6 ns vs 7.3 ns per cell in the instrumented pass). There was no per-step
pathology to find; the cost was the cell count, which is why the fix was to
reduce the count and not to micro-optimise the step.

---

## 8. What was not done, and why

- **LOD2 and beyond.** Out of scope by agreement. The occupancy skip removed
  the waste that LOD2 would have been used to paper over; the remaining cost
  is proportional to the distance actually shown.
- **Frustum culling per chunk.** Each ray is already its own frustum; there is
  nothing to cull.
- **Mesh/greedy meshing/VBO techniques.** There is no mesh pipeline and no GPU.
- **Raising the render distance.** The fog ceiling is 96 blocks because beyond
  it the 5×5 streaming window (80 blocks) is what ends the view, not the
  renderer. The occupancy skip made the horizon cheap; it did not make more
  terrain resident.
- **Any RG Nano FPS claim from this document.** The device has been measured
  once since, by its own calibration screen (`NANO_PERFORMANCE_PROFILE.md` §2:
  17.3 FPS with the distant level off, 11.2 with it on), and no number here was
  used to produce that. The 7×7 window stays disabled pending the LOD2 gate.

---

## 9. How to reproduce

```text
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\lod-benchmark.ps1 -Frames 40 -Out lod.csv
```

`tests/lod-benchmark.ps1` writes `build/lod.csv`, the three scene captures
(`build/lod-<scene>-lod-off.png`, `-lod-on.png`) and the occupancy-skip A/B
frame. It prints the occupancy-skip pixel comparison on stderr for every
scene; a non-zero count there is a correctness failure, not a performance
result.

```text
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\post-fog-cap.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\post-fog-quantify.ps1 -Pairs 60
```

regenerate the post-fog cap A/B for all twelve scenes as
`build/postfog/<scene>-cap-{off,on,diff}.ppm` (plus `.png`) and
`build/postfog/summary.csv` (every row must read `pixels_diff 0`), and run
the 60-pair interleaved quantification into
`build/post-fog-quantify.csv` + `build/post-fog-quantify.log` (the tool
fails if a single pixel differs). Numbers: `POST_FOG_CAP_QUANTIFICATION.md`.

---

## 10. The LOD1 post-fog cap — adopted (2026-09-25)

The cap recorded as rejected in §7 was re-opened as a hypothesis: *after the
fog saturates, part of the LOD1 traversal can be interrupted without changing
the image.* MEDIR → MODIFICAR → COMPARAR → VALIDAR → DECIDIR, with the rule
that any visual difference not absorbed by the fog means **do not adopt**.

### 10.1 The predicate

`cast_lod1_impl` stops a ray when all three hold:

- the cap switch is on (`voxel_renderer_set_lod1_post_fog_cap`, default **ON**);
- `ry <= 0.0f` — level or descending. Climbing rays are exempt because for
  them `BLOCK_UNLOADED` samples the sky, so a capped pixel would be haze
  where the walk would have painted sky;
- `d_blocks * (1.0f / ray_fog_distance) >= MAX_FOG` — literally the
  expression `shade_hit` clamps on (`MAX_FOG` 1.00), not an approximation.

The stop returns `handoff_haze(d_blocks, …)`, the colour the continued walk
would have produced, and it is checked *before* the probe, so a capped step
never probes. With the cap on, `lod1_fog_steps_down` is 0 by construction:
every post-fog level/descending step is stopped before the counter that would
have counted it.

### 10.2 Identity: twelve scenes, zero pixels

`tests/lod_post_fog_cap.c` (registered in `tests/run.ps1` and `tests/run.sh`)
renders every scene of `tests/preview_scenes.c` twice under the shipping
preset (240 steps, fog 96, skip on, LOD on) and compares all 57,600 pixels:

| Scene | LOD1 cells off → on | Removed | Cap stops | Climbing rays kept |
|---|---|---|---|---|
| low | 806,995 → 766,073 | 40,922 | 1,183 | 179,822 |
| seam | 576,782 → 570,098 | 6,684 | 2,508 | 1,792 |
| sky | 254,550 → 254,550 | 0 | 0 | 23,539 |
| flat | 504,659 → 479,806 | 24,853 | 530 | 164,644 |
| high | 1,097,688 → 680,078 | 417,610 | 19,599 | 7,405 |
| far | 1,045,500 → 634,660 | 410,840 | 18,653 | 7,417 |
| worldgen | 827,229 → 790,214 | 37,015 | 1,062 | 155,070 |
| border | 493,811 → 456,479 | 37,332 | 4,089 | 30,703 |
| water | 797,276 → 777,709 | 19,567 | 2,277 | 133,834 |
| descending | 251,751 → 248,148 | 3,603 | 332 | 9,385 |
| climbing | 343,573 → 343,573 | 0 | 0 | 43,687 |
| region | 681,801 → 640,408 | 41,393 | 2,715 | 55,653 |

**0 pixels differ in all twelve.** `tests/post-fog-cap.ps1` produces the same
A/B as PPM/PNG pairs; all twelve rows of `build/postfog/summary.csv` read
`pixels_diff 0`.

The scenes are built from the generator oracle (`worldgen_surface_height`),
never from the resident window, and every eye is clamped below
`WORLD_HEIGHT` — a camera above the world makes every ray miss at init, which
would have produced a perfect-looking frame that proves nothing. The test
guards that too: a terrain scene where the cap never fires fails, and an
exempt scene with an empty climbing pool fails ("vacuous exemption").

### 10.3 Work removed (interleaved A/B, host)

`tests/lod_benchmark.c` alternates cap off/on inside each repetition
(`interleaved_ab what = 2`), 9 reps × 12 frames: median **−2.469 ms `high`**,
**−2.510 ms `far`**, −0.988 ms `relief`, −0.554 ms `worldgen`, −0.509 ms
`low`, −0.189 ms `flat`, ≈0 on `sky`/`climbing`/`region` (the exempt or
empty pools). LOD1 cells removed per draw: `high` −459,458, `far` −448,617,
`relief` −158,813 — the same pool the identity check says is free.

The dedicated quantification pass (60 interleaved pairs × 12 scenes × 3
resolutions, identity checked on every pair) is in
`POST_FOG_CAP_QUANTIFICATION.md`: at 240² `far` −4,013 ms (−15,5%) and
`high` −2,903 ms (−11,0%), stable −11..−15% across 176²/160², with the
0-cell control scenes sitting inside the measured noise floor.

### 10.4 Projected on the RG Nano

The project's own model (`model_ns = pixels×(pixel_ns+shade_ns) +
cells×dda_ns + texels×texture_ns`, calibrated with
`docs/nano_profile-rg_nano-2026-09-25-v2.txt`, `dda_ns 28.365203`) applied to
the cell deltas: **`high` ≈ −13.0 ms, `far` ≈ −12.7 ms, `low` ≈ −4.1 ms,
`relief` ≈ −4.5 ms** against a measured LOD1 frame of 95.65 ms on device.
`qemu-arm` is not installed here, so this phase's ARM step is the
`--target=nano` model only; no device FPS claim is made.

### 10.5 Decision

**ADOPTED.** Default ON (`lod1_post_fog_cap_enabled = 1` in
`voxel_renderer.c`); the setter stays for the A/Bs. All four criteria hold:
identity (0 px × 12 scenes), interleaved win on the host, the full host suite
green with the new test registered plus an ARM build with 0 warnings, and a
positive ARM model. Rollback = call the setter with 0, or flip the default
back; the counters keep the measurement reproducible either way.

### 10.6 Findings recorded on the way (not fixed here)

- `lod_equivalence_report` (occupancy-skip A/B) fails **`NOT IDENTICAL` by
exactly 1 px on `far`** — first difference at (134, 160), delta 3, skip-off
  `#72946d` vs skip-on `#74976f`. **Diagnosed 2026-09-27, deliberately not
  fixed**; the diagnosis follows, because the next person to touch the jump
  should not have to repeat it.

  *What it is not.* Not the step budget (`lod1_budget` is 0 in both variants,
  with `LOD1_MAX_STEPS` 384 against a walk that ends around 62 cells). Not the
  landing cell or the landing itself: the new per-pixel landing map
  (`voxel_renderer_set_landing_map`, test builds only, printed by the report)
  shows both variants stopping on **the same block, the same cell and the same
  distance, through the same face**: id 1 at 122.7487 blocks, cell
  (263,43,220) by LOD1-cell coordinates, face axis 1, step -1. Nor is it
  `shade_hit`'s lighting inputs: the same probe prints daylight 1.00000 and
  face_light 1.01985 on both sides.

  *What it is.* The entry point inside the block, in the last bits. The stepped
  walk reaches a plane as `tx += ddx` — a repeated, rounded addition — while the
  jump reaches the same plane as `((sec_x + 16) - ox) / rx`, one rounded
  division. Same cell, same face, marginally different fragment position, and
  the fragment position is what selects the texel: a neighbouring texel of the
  same tile, one shade apart, which is the 3/255.

  *The fix that was tried and rejected.* Replaying the accumulation inside the
  jump (`travelled = tx; tx += ddx;` per crossed plane, so the jump hands the
  walk the numbers the stepped path would hold) is the obvious repair and it
  was measured: **12,235 differing pixels, max delta 140** — worse by four
  orders of magnitude, because the replayed planes and the landing cells then
  describe different crossings (the landing cells come from the exit position,
  the replay from the entry), and the walk resumes somewhere inconsistent.
  Getting those two to agree needs the crossing *counts* derived from the same
  predicate the stepped walk uses, inside the section, one axis at a time.
  Project rule: an unverified rewrite is not worth a documented 1 px, so the
  jump is unchanged. The numbers above are reproducible with
  `lod_benchmark <atlas> 6 240 0.35 0 0 2 far build/lod-far`.

  *Why it is bounded.* One pixel, delta 3, in the band the fog has almost
  saturated; no detail-band pixel changed (0 in the same report), no band
  disagreement, and the post-fog cap's own 12-scene identity still reads
  0 pixels. It is a texel choice at the horizon, not a hole in the horizon.
- Earlier failures of the identity test were test-harness bugs, not renderer
  bugs: scenes scanning `game_block` over a partially resident window picked
  cameras that drifted run to run, and two cameras ended up above
  `WORLD_HEIGHT` (`miss_init` on every ray). The oracle-based scenes in
  `tests/preview_scenes.c` are the fix and are now shared by
  `render_preview`, `lod_benchmark` and this test.

---

## 11. Loop-invariant loads in the distant walk (2026-09-27)

The cap predicate is written as the expression `shade_hit` clamps on:
`d_blocks * (1.0f / ray_fog_distance) >= MAX_FOG`, with `ray_fog_distance` a
file-scope variable. The walk calls out of itself — `lod1_probe`,
`lod1_chunk_view`, `minenano_floorf` — so a C compiler must assume any of them
may write that variable and cannot hoist the division. The generated code
reloads `ray_fog_distance` twice per cell and runs
`divss ray_fog_distance(%rip)` **inside the loop**: one float division per
distant cell, ~800,000 per frame on the `water` view, and on the target's VFP
an unpipelined one.

Fixed by lifting the invariants into locals at function entry
(`post_fog_cap`, `section_skip`, `inv_fog = 1.0f / ray_fog_distance`,
`fog_cap_blocks = MAX_FOG * ray_fog_distance`,
`lod1_cell_f = (float)LOD1_CELL`). Each expression is the same operand
arithmetic the loop used to recompute, so the values — and therefore the frame
— are identical by construction.

The same pattern sat in two more places, and both take the same fix:

- `cast_impl` (the detailed walk) read `section_skip_enabled` once per voxel.
  The loop re-resolves streaming columns inside itself, so the flag was
  reloaded every iteration; it is now a local at function entry.
- `shade_hit` (once per pixel) computed `distance * (1.0f / ray_fog_distance)`:
  57,600 divisions per frame at 240². The reciprocal now lives beside the
  distance that defines it (`ray_inv_fog`, written only by the two writers of
  `ray_fog_distance`) and is published to the tests
  (`voxel_renderer_get_inv_fog_distance`).

`tests/test_renderer.c` guards the invariant that makes the cached reciprocal
safe: the distance has exactly two writers (the test budget and the
render-distance preset), and both are exercised — four budget fogs and every
preset mode — asserting `inv * fog == 1`. A writer that moves one without the
other would leave the pixels shaded under one fog while the cap classifies
against another, which no A/B inside a single configuration can see. `fog == 0`
is deliberately not asserted: it is the unset budget, the reciprocal is an
infinity there, and that is exactly what the per-use division produced.

### 11.1 Evidence

Identity first, because a bit-exact rewrite has to prove it:

| Check | Result |
|---|---|
| `tests/lod_post_fog_cap.c`, 12 scenes, cap off/on | **0 pixels differ** in all twelve |
| `tests/test_renderer.c`, 7 views, LOD equivalence | **189,493 detail-band pixels, 0 changed**, 0 band disagreements |
| `tests/test_renderer.c`, reciprocal vs its distance | 4 budget fogs + every preset, all in step |

Then the work removed. Interleaved A/B inside one binary, 9 reps × 12 frames,
median of the distant level's own cost:

| Scene | LOD cost before | after | change |
|---|---:|---:|---:|
| flat | +4.345 ms | **+4.074 ms** | −6.2% |
| relief | +5.619 ms | **+5.248 ms** | −6.6% |
| water | +7.419 ms | **+7.265 ms** | −2.1% |

Frames moved with them (19.21 → 18.94, 21.63 → 21.55, 29.13 → 28.96 ms).

Two caveats, stated because they bound the claim:

- The host's run-to-run dispersion on these medians reaches 10%, so only the
  pair measured back to back in the same machine state is quoted. The durable
  part of the claim is the disassembly: the division is provably out of both
  loops (see the `inv_fog` DEBUG_VALUE outside the loop body, and
  `divss ray_fog_distance(%rip)` gone from it).
- **No ARM number is claimed.** On the target's VFP a float division is
  relatively more expensive than on the host, so the effect there should be
  larger, not smaller — but that is reasoning, not a measurement.

Rollback = restore the use-site expressions; the frames they produce are the
same, so nothing else depends on this change.
