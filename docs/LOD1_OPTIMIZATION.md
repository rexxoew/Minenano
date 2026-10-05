# LOD1 optimisation: the BEFORE benchmark

The phase requires the BEFORE measurement to exist before any optimisation, so
that a change has something to be wrong against. This is it: the current
implementation, measured with the project's own instrument, plus the two A/B
verdicts the phase asks for.

**No optimisation has been applied yet.** Nothing in `src/` changed for this
document; it is a measurement.

---

## 1. Instrument and scene

`tests/lod_benchmark.c` — the real `voxel_renderer_draw`, timed with a median
over 40 frames per configuration after three warm-up frames, then a second pass
with the counters on so the numbers describe the exact image that was just timed
(one image, two measurements). The ray budget and the fog are **pinned** to the
FAR preset's shipping values (`240` steps, fog `96`, distant `96`), because
`apply_render_dist` would otherwise rewrite the skip flags from the preset on
every frame.

```sh
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -Iinclude -Isrc/game -Isrc/renderer tests/lod_benchmark.c \
  src/game/{game,save,world,region_store,worldgen,lod}.c \
  src/renderer/{sky,voxel_renderer}.c -lm -o build/lod_benchmark.exe
./build/lod_benchmark.exe assets/minenano-atlas.ppm 40 240 0.35 0 0.05 2 relief
```

Scene `relief`, yaw 0, pitch +0.05, day phase 0.35, spawn-area camera. Host is
the development machine (x86-64), **not the device** — these are host numbers and
are labelled as such everywhere below. The device figures remain the ones in
`docs/NANO_PERFORMANCE_PROFILE.md`: LOD1 costs **+28.6 ms** at FAR there.

## 2. The matrix, made orthogonal

The matrix previously toggled only the detailed skip, which made the two skips
indistinguishable: `cells_lod1` was identical across all four rows. It now
toggles both, with **one variable per adjacent pair**:

| mode | distant level | detail skip | distant skip |
|---|---|---|---|
| `lod_off_dskip_off_lskip_off` | off | off | off |
| `lod_off_dskip_on_lskip_on` | off | on | on |
| `lod_on_dskip_off_lskip_off` | **on** | off | **off** |
| `lod_on_dskip_off_lskip_on` | on | off | **on** |
| `lod_on_dskip_on_lskip_off` | on | **on** | **off** |
| `lod_on_dskip_on_lskip_on` | on | on | on | ← **shipping**

The row also gained the counters that make a timing change attributable to a
mechanism instead of to "the raycast": `world_lookups`, `lod_lookups`,
`section_skips`, `lod_cache_hits`, `lod_cache_misses`.

### 2.1 Frame time, median of 40 frames (ms)

| mode | 240×240 | 176×176 | 160×160 |
|---|---:|---:|---:|
| lod_off, detail off | 18.303 | 10.912 | 8.737 |
| lod_off, detail on | 16.368 | 9.438 | 7.987 |
| lod_on, detail off, distant off | 27.094 | 15.142 | 12.343 |
| lod_on, detail off, distant on | 23.209 | 12.808 | 10.657 |
| lod_on, detail on, distant off | 25.547 | 13.787 | 11.477 |
| **lod_on, detail on, distant on (shipping)** | **21.718** | **11.860** | **9.907** |

### 2.2 Work counters

| mode | cells_lod0 | cells_lod1 | section_skips | lod_lookups | lod_cache_hits | misses |
|---|---:|---:|---:|---:|---:|---:|
| lod_off, detail off | 2 845 778 | 0 | 0 | 0 | — | — |
| lod_off, detail on | 2 294 402 | 0 | 41 173 | 0 | — | — |
| lod_on, detail off, distant off | 2 847 271 | **1 690 474** | 0 | 1 690 474 | 1 673 587 | 16 887 |
| lod_on, detail off, distant on | 2 847 271 | **862 879** | 51 161 | 862 879 | 845 992 | 16 887 |
| lod_on, detail on, distant off | 2 295 455 | **1 690 475** | 41 191 | 1 690 475 | 1 673 588 | 16 887 |
| lod_on, detail on, distant on (shipping) | 2 295 455 | **862 880** | **92 352** | 862 880 | 845 993 | 16 887 |

Three things fall out of this table that were not visible before:

* `section_skips` in the shipping row is **exactly** the sum of the two
  single-skip rows (41 191 + 51 161 = 92 352), so the counter spans both levels
  and neither skip is hiding inside the other.
* The distant cache is **~99% resident**: `lod_cache_misses` is 16 887 of
  1 690 474 probes and does not move with any switch. `LOD1_UNKNOWN` is
  negligible in this scene.
* `world_lookups` is 331 014 with the distant level on against 332 901 with it
  off — the detailed walk makes ~331 k world-layer reads per frame, and turning
  the distant level on does not add to them.

## 3. A/B verdict 1: the distant occupancy skip is a **win**, not a loss

This is the phase's first methodological correction, and the local A/B settles it
against the current implementation rather than against an old profile value.

**Paired, one variable at a time:**

| pair | 240×240 | 176×176 | 160×160 |
|---|---:|---:|---:|
| distant skip, detail skip off | 27.094 → 23.209 = **−3.885 ms (−14.3%)** | 15.142 → 12.808 = −2.334 (−15.4%) | 12.343 → 10.657 = −1.686 (−13.7%) |
| distant skip, detail skip on (shipping) | 25.547 → 21.718 = **−3.829 ms (−15.0%)** | 13.787 → 11.860 = −1.927 (−14.0%) | 11.477 → 9.907 = −1.570 (−13.7%) |
| detailed skip, distant skip on | 23.209 → 21.718 = −1.491 (−6.4%) | 12.808 → 11.860 = −0.948 (−7.4%) | 10.657 → 9.907 = −0.750 (−7.0%) |

**Interleaved confirmation** (9 repetitions × 12 frames, alternating the two
configurations so drift cannot favour either):

| measurement | 240×240 | 176×176 | 160×160 |
|---|---:|---:|---:|
| LOD1 total cost | +5.345 ms (+33.2%), deltas +5.20…+5.82 | +2.856 (+31.9%) | +2.329 (+31.2%) |
| **distant occupancy-skip saving** | **−3.915 ms (−15.5%)**, deltas −3.48…−4.52 | −1.903 (−13.9%) | −1.596 (−13.9%) |

**Conclusion.** The distant occupancy skip saves **14–15% of the frame** and
removes **827 595 of 1 690 474 distant cells (−49%)**. The conclusion drawn
earlier from `section_skip_ns ≈ 569 ns` — that the skip was a net loss of about
10.5 ms — is **invalid for the current implementation**, as suspected: that value
belongs to the v1 profile, whose per-jump cost was inflated by timing the setup
inside the clock, and the v2 profile already replaced it with 239.75 ns. Nothing
in the renderer should be changed on the strength of the old figure, and nothing
was.

The skip is free in image terms: `max_terrain_distance` (166.5 / 165.3 / 164.9
blocks) and `probe_terrain` are identical with the skip on and off, so the cells
it removes provably cannot change a pixel.

### 3.1 Image equivalence, measured on the same frame

Running the benchmark with an A/B prefix renders the same pose four ways and
reports the comparison (`build/lodab-*.ppm`, published as
`docs/images/minenano-lodab-{lod-off,lod-on,lod0-band,lod0-diff}.png`):

```
relief: detail band 28380 px, 0 changed, 0 band disagreements;
        distant hits 10302 px, haze 16887 px,
        translucent water changed 18 (max delta 48, bound 95);
        occupancy skip 0 px differ (max delta 0)
```

Read that line carefully, because it is the guard every optimisation below has
to pass:

* **the detailed band is byte-identical** with the distant level on and off
  (28 380 pixels, 0 changed, 0 disagreements) — so nothing in`src/` may alter it;
* **the distant level adds 10 302 pixels of terrain** to that pose, which is the
  quantity worth protecting while making it cheaper;
* **16 887 pixels are haze** — one in three of the frame, and exactly
  `lod_cache_misses` — which is the region the sky workstream stopped filling
  flat. Any representation change moves this number, so it belongs in the
  before/after table of every candidate;
* **the occupancy skip changes 0 pixels, maximum delta 0** — the direct image
  proof of the A/B verdict in §3, independent of the timing.

## 4. A/B verdict 2: resolution is linear in pixels

| truth | measurement |
|---|---|
| 176×176 is 53.8% of 240×240's pixels | shipping frame 21.718 → 11.860 ms = **54.6%** |
| 160×160 is 44.4% | 21.718 → 9.907 ms = **45.6%** |

One ray per pixel, so the frame is linear in pixel count, as the calibrated model
predicted. This is the cheapest known route to the 33.3 ms target on the device
and it is a *quality* trade, not an optimisation.

## 5. A defect in the instrument itself, found and fixed

The CSV row carried **five `%llu` where the six work counters need six**, so
`lod1_fog_steps` was read as a `double` and every column after it was shifted by
one — `cells_per_ray`, the fog-waste share, the probe counts, the wall-clock
split and the memory columns in every previously published CSV were therefore
misaligned. The compiler flags it as `-Wformat`; the row is now one specifier per
column in header order, and the build is warning-free under `-Wall -Wextra`.
Numbers quoted in earlier iterations from those columns should be re-read from a
fresh run.

## 6. What the optimisation has to beat

Baseline to improve on, host, shipping configuration: **21.718 ms at 240×240**
(a third of which is LOD1: +5.350 ms over the same scene with the distant level
off), with 2 295 455 detailed cells, 862 880 distant cells, 331 014 world
lookups, 862 880 distant probes and 92 352 occupancy jumps.

Candidates, in the order the audit ranked them, with the quantity each one is
supposed to move:

1. **Stop generating and holding the LOD1 chunks that no ray can reach.** The
   80-block resident window sits inside the 224-block (7×7) cache, and the
   chunks lying entirely inside it can never be probed: the LOD1 walk starts
   where the detailed walk leaves the window and never re-enters it. Measured
   (`docs/LOD1_REACH_CENSUS.md`, 152 positions × 2 fog-cap modes, ~2.56 M
   rays, fully resident windows): exactly **4 of the 49 chunks (2×2, 8.2% of
   `lod_bytes` chunk data and of the generation work)** at every window
   alignment — not the 5×5 / 51% this document used to claim, which does not
   fit the current 32-block chunks. **ADOPTED 2026-10-05**: the streamer
   suppresses the fully-inside 2×2 (never generated, cells released,
   regenerated on demand with edits re-applied) behind `lod_set_prune_enabled`
   (default ON; OFF restores the old behaviour for A/B), self-syncing from
   the attached world on every stream step and window request
   (`lod_attach_world`, once in `game_alloc`) so the prune frame can never
   go stale — `lod_set_world_window` stays as the explicit override. Gate
   `tests/lod1_prune_gate.c`: 0 differing rays OFF-vs-ON over 3 poses,
   `lod_bytes` exactly 65,536 lighter, shift regenerates the un-suppressed
   set; `tests/lod1_reach_census.c` re-measures the invariant on every Deep
   run. Target met: `lod_bytes` and generation time, zero image change.
2. **A genuinely aggregated distant representation.** The per-cell term is ~73%
   of the device frame and the current cell is 2×2×2 blocks, so a ray crossing
   distant terrain enters one cell every two blocks. Target: `cells_lod1` per
   pixel (862 880 today), with a mandatory conservative fallback wherever the
   column is not a simple surface, so caves and overhangs are not erased to make
   the number better.
3. **Fewer `lod1_probe` calls per step.** 862 880 probes for 2.3 M rays is the
   honest ratio to attack once (2) is decided.

Two measured quantities that must **not** be mistaken for free wins:

* **31.2% of the distant cells (269 055 of 862 880) are walked after the fog has
  saturated**, so they provably cannot change the colour of a *hit*. Capping the
  walk at the fog was tried once and removed, and the reason stands: the cap also
  ends the ray where it would have found nothing, which changes the pixel from
  fog colour to sky — the same failure mode the sky workstream just fixed. It is
  reported here as a quantity, not proposed as an optimisation.
* The device's own numbers, not these. Host ratios are for ranking candidates,
  never for predicting device milliseconds.
