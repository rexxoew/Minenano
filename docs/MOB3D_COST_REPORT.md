# MOB 3D low-poly — cost report (HOST measured, Nano NOT VERIFIED)

**Status:** implemented, suite green, screenshots evaluated. The billboard is
gone: pigs, sheep and zombies are articulated cuboid models with per-face
shading and walk animation, rendered by a mob-specific software path with no
global depth buffer, no textures and no pipeline change to the world
renderer.

## 1. What changed

- **New:** `src/renderer/mob_model.{h,c}` — `Part` boxes (size, pivot,
  X-rotation, colour), per-kind builders, one mob yaw + swing-LUT animation,
  camera projection reusing the raycaster basis, backface culling, in-mob
  painter sort, flat face shading (top 1.00 / front 0.85 / side 0.60 /
  bottom 0.45), near-plane clip, integer triangle rasterizer, always-on
  box/face/pixel counters, runtime-gated ns stage profiler (off in
  shipping: one branch per mob, zero clock reads).
- **Touched:** `draw_mobs` (`src/renderer/voxel_renderer.c`) now keeps
  ordering + a five-sample visibility vote (feet/mid/head at the centre plus
  one per shoulder, heights as body fractions, shoulder width from
  `mob_model_bounds`) and calls `mob_model_draw` per mob.
  World renderer, LOD, worldgen, player physics, inventory, crafting, save
  and audio are untouched.
- **Projection-scale fix (this pass):** the camera rt/up basis carries the
  0.68 FOV factor, so the focal is `half/(0.68^2)` (`MOB_FOV_TAN`,
  `MOB_FOCAL_SCALE`). The model used `half` straight and drew every mob at
  0.46 of its true size, pulled toward the frame centre (sheep feet 92 rows
  above its ground). Same factor applied to `draw_break_particles`, which had
  the identical defect. `ground_contact_ok()` in `tests/mob3d_scene.c` pins
  projected feet to the world projection within ±1 px so this class of bug
  fails a gate instead of shipping.
- **Build lists:** `mob_model.c` added everywhere `voxel_renderer.c` is
  compiled (`tests/run.ps1`, `tests/run.sh` ×15, `build.ps1`,
  `scripts/build.sh`, `scripts/build-device-hardening.sh`,
  `run-performance-suite.ps1/.sh`, seven `tests/*.ps1` harnesses,
  `tests/benchmark-device.md`).

Models (all volumes inside collider + 0.20, feet planted, height bounded —
asserted in `test_mob_anim`):

```text
PIG    body head snout ears×2 legs×4 eyes×2 = 11 boxes
SHEEP  wool head cap legs×4 eyes×2          = 9 boxes
ZOMBIE torso head arms×2 legs×2 eyes×2      = 8 boxes
```

## 2. Cost (HOST, 240×240, Ryzen 7 2700X — reference only, NOT the Nano)

`tests/mob3d_bench.c` (flat arena, full frames, WANDER mobs), re-measured
2026-10-08 after the projection fix (models now draw at true size, ~2× the
pixels of the previous table), two consecutive runs:

```text
run A:
mobs  ms_frame  mob_ms  boxes  faces  pixels  xform_us  proj_us  rast_us
   0    20.106    0.000      0      0       0     0.00     0.00     0.00
   1    20.031   -0.075     11     33    3482     0.28     2.59    20.06
   4    19.984   -0.122     39    114    8671     0.20     2.12    15.62
   8    19.993   -0.113     76    222   16012     0.12     1.90    14.20
  16    20.484    0.378    151    432   29346     0.12     1.95    15.29
  24    20.886    0.781    224    640   41501     0.11     1.99    15.20
run B:
mobs  ms_frame  mob_ms  boxes  faces  pixels  xform_us  proj_us  rast_us
   0    20.337    0.000      0      0       0     0.00     0.00     0.00
   1    20.307   -0.030     11     33    3482     0.29     2.59    21.45
   4    20.352    0.015     39    114    8671     0.23     2.25    16.19
   8    20.462    0.125     76    222   16012     0.15     2.03    15.57
  16    20.695    0.357    151    432   29346     0.11     2.00    15.75
  24    20.736    0.398    224    640   41501     0.11     1.97    16.02
mob3d-bench gates passed (both runs)
```

Read honestly: boxes/faces/pixels are bit-deterministic across runs; the
stage split is stable to ~±1 µs. The `mob_ms` column is frame-delta vs empty
(±0.4 ms host noise on a ~20 ms frame — run A reads negative at 1/4/8 mobs).
The load-bearing numbers are the stage split: **~17–23 µs per mob total**
(transform ~0.1–0.3 + project ~2 + raster ~14–21 µs), **raster-dominated**,
scaling with on-screen pixels. Not transform, not projection, not face
count: pixels. The frame-delta remainder is mostly the five occlusion DDA
rays (a full `cast` each) plus noise — pre-existing ray cost, not the model.
Gates in the bench: 8-mob delta < 2.0 ms tripwire (passed: −0.113 / +0.125),
faces ≤ boxes×6 (passed: 640 ≤ 24×72), and profiler mob count ==
placed×frames (passed — the grid was moved inside the true frustum for this:
depths 3..8, lateral spread within the 0.68 half-tangent, after the old grid
left one mob off-screen once models drew at real size).

Before/after: the old billboard drew 2 flat rects (~150 px) with no parts,
no facing and no animation; the 3D pig draws ~33 faces (~3.5 kpx at 3–8
blocks) for ~23 µs. The frame budget impact on host is in the noise.

## 2b. Cost with hide texture (HOST — same machine, loaded host)

Procedural 8×8 two-tone hides per part (`mob_tile_for`, preshaded per face,
fetch+store inner loop), measured 2026-10-08:

```text
mobs  ms_frame  mob_ms  boxes  faces  pixels  xform_us  proj_us  rast_us
   0    15.657    0.000      0      0       0     0.00     0.00     0.00
   1    15.573   -0.084     11     33    3482     0.29     3.50    41.32
   4    15.804    0.147     39    114    8671     0.23     3.09    34.97
   8    18.970    3.313     76    222   16012     0.16     3.19    35.27
  16    16.348    0.691    151    432   29346     0.11     2.61    30.56
  24    17.755    2.098    224    640   41501     0.10     2.76    30.80
mob3d-bench gates passed
```

Per-mob stage total ~33–45 µs (raster ~31–41 µs, up from ~15–21: the hide
roughly doubles raster). The `mob_ms` column here is the proof that a
frame-delta tripwire cannot gate this bench on a loaded host: −0.084 to
+3.313 across rows with IDENTICAL pixels, while the stage split repeats to
~±5 µs. The gate is therefore the deterministic quantity — per-mob stage
total under 60 µs at the 8-mob row (measured ~39 µs) — and the delta stays
a reporter. Same pixels, same faces, same occlusion: the hide changes
colours only (geometry untouched, `test_mob_anim` grain gate pins it:
18 distinct mob colours vs ≤8 flat).

## 3. Image evaluation (2026-10-08, 15 shots, `tests/mob3d_scene.c`)

Method: every shot asserts a pixel delta vs the empty frame (hidden asserts
zero); then each model measured by exact palette match (base × shade set)
and inspected at 1× and 4–10× zoom. Scene light is sunrise
(`day_phase` 0.25) — the dim case; mobs are unlit flat colours, so noon can
only read better. Occlusion geometry is ray-traced, not eyeballed:
partial = 2-block wall from the platform (feet ray blocked in the wall,
head ray clears its top edge — verified in the trace), hidden-half = same
wall from eye level (every sample blocked, zero pixels), hidden = 4-block
wall (zero pixels).

```text
pig-front        CORRETA — snout, 2 eye-cubes (3×3 px, separated), ears, legs
pig-side         CORRETA — head on the correct side for yaw=0, snout+eye, 2 legs
                   + ground-contact gate: feet row 217, world says 218.4 (±1 px)
pig-back         CORRETA — faceless, ears; distinct from front
pig-threequarter CORRETA — two faces at once with parallax (anti-sprite proof)
sheep-side       CORRETA — wool mass, grey head + cap, dark legs
zombie-front     CORRETA — red eye-cubes present (12 px), arms, pants
zombie-close     CORRETA — undeniable cuboid volume at 2.5 blocks
pair             CORRETA — near pig occludes far sheep (depth order held)
partial          CORRETA — 2-block wall hides legs, head shows (true partial)
hidden-half      CORRETA — same wall from eye level: zero pixels asserted
hidden           CORRETA — wall shot empty, delta == 0 asserted
shade            CORRETA — roofed sheep reads
walk             CORRETA — mid-stride legs offset, differs from IDLE (asserted)
ghast-side       CORRETA — 4-wide wailing mass with strands, reads at 5 blocks
pigman-front     CORRETA — snout, ears and the gold sword
```

**Verdict: CORRECT and GOOD ENOUGH for phase 1** (cuboids + shading +
animation). One real defect found and fixed in evaluation: 0.06-block eyes
projected to ~1 px at five blocks and vanished on rounding (zombie-front
had zero red pixels). Eyes are now ≥0.08 blocks (2–3 px at 5 blocks,
chunky-Minecraft by design) and re-verified present. No redesign: the side
pig stands 33 rows tall at 3 blocks on the 240-line panel — fine detail at
the readability limit is inherent to the panel, and the close-up proves the
geometry. A second defect class found and fixed this pass: the projection
rescale moved every silhouette, silently hollowing two gates (the depth-order
case compared background to background, the bench counted an off-screen mob
as drawn). Both are now re-anchored to measured rows and a frustum-true grid,
with anti-background pins, so a future rescale fails loudly instead of
passing empty.

## 4. Acceptance (§21) — all met on host

- [x] front/side/back show tridimensional volume (4 pig angles incl. 3/4);
- [x] limbs have spatial position (walk stride, reach arms);
- [x] head has depth (snout/eyes protrude with parallax);
- [x] model animates through states (IDLE/WALK/HURT/ATTACK asserted);
- [x] correct occlusion (partial + hidden-half + hidden + pair);
- [x] cost compatible — host ~17–23 µs/mob raster-dominated; Nano measurement pending below.

## 5. Nano protocol (NOT RUN — no hardware)

On the RG Nano with `dist/minenano.opk` (282.624 B, SHA-256
`4181a3cc…`, 2026-10-08, includes the 3D mobs with the projection fix):

1. spawn/look at pigs, sheep, zombie at 2 / 5 / 10 blocks;
2. orbit each mob (front → side → back): faces must change, no flicker;
3. walk cycle visible at 2–5 blocks;
4. `START` → `PERF OVERLAY`: record FPS/MS/RAM/STALL with 0 / 4 / 8 / 16
   mobs on screen;
5. cross-compile `tests/mob3d_bench.c` for ARMv7 (same flags as
   `tests/benchmark-device.md` §1, plus `tests/mob3d_bench.c`) and run the
   0/1/4/8/16/24 matrix on-device.

Success is device numbers, never the host table in §2.

## 6. Deliberately deferred

No 3D textures (face shading carries the volume; tiny-atlas texture is a
later phase only if the device read demands it), no fixed-point rewrite
(measure on Nano first), no global depth buffer (in-mob painter sort +
five world rays stand), no new mob kinds or AI.
