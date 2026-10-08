# MOB 3D low-poly — cost report (host measured, Nano pending)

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
  ordering + the two visibility rays and calls `mob_model_draw` per mob.
  World renderer, LOD, worldgen, player physics, inventory, crafting, save
  and audio are untouched.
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

## 2. Cost (host, 240×240, Ryzen 5 4600G — reference only, NOT Nano)

`tests/mob3d_bench.c` (flat arena, full frames, WANDER mobs), 2026-10-08:

```text
mobs  ms_frame  mob_ms  boxes  faces  pixels  xform_us  proj_us  rast_us
   0    20.174    0.000      0      0       0     0.00     0.00     0.00
   1    21.349    1.175     11     33    2334     0.17     2.67    22.21
   4    22.015    1.842     39    112    4536     0.20     2.48    13.48
   8    20.161   -0.012     76    219    8255     0.15     1.91    11.03
  16    20.491    0.318    151    427   14439     0.15     1.86    10.35
  24    20.010   -0.164    224    634   20880     0.09     1.74     9.57
```

Read honestly: the `mob_ms` column is frame-delta vs empty (±2 ms host
noise on a ~20 ms frame — the 8-mob row reads −0.012). The load-bearing
numbers are the stage split: **~11–25 µs per mob total**
(transform ~0.2 + project ~2 + raster ~10–22 µs), raster-dominated,
scaling with on-screen pixels. The ~1 ms one-mob delta is mostly the two
occlusion DDA rays (a full `cast` each, ~135–190 µs per ray per the calib
table) plus noise — pre-existing cost, not the model. Gates in the bench:
8-mob delta < 2.0 ms tripwire (passed) and faces ≤ boxes×6 (passed).

Before/after: the old billboard drew 2 flat rects (~150 px) with no parts,
no facing and no animation; the 3D pig draws ~33 faces (~2.3 kpx at 5
blocks) for ~21 µs. The frame budget impact on host is in the noise.

## 3. Image evaluation (2026-10-08, 12 shots, `tests/mob3d_scene.c`)

Method: every shot asserts a pixel delta vs the empty frame (hidden asserts
zero); then each model measured by exact palette match (base × shade set)
and inspected at 1× and 4–10× zoom. Scene light is sunrise
(`day_phase` 0.25) — the dim case; mobs are unlit flat colours, so noon can
only read better.

```text
pig-front        CORRETA — snout, 2 eye-cubes (3×3 px, separated), ears, legs
pig-side         CORRETA — head on the correct side for yaw=0, snout+eye, 2 legs
pig-back         CORRETA — faceless, ears; distinct from front
pig-threequarter CORRETA — two faces at once with parallax (anti-sprite proof)
sheep-side       CORRETA — wool mass, grey head + cap, dark legs
zombie-front     CORRETA — red eye-cubes present (12 px), arms, pants
zombie-close     CORRETA — undeniable cuboid volume at 2.5 blocks
pair             CORRETA — near pig occludes far sheep (depth order held)
partial          CORRETA — step hides legs, head shows (2-ray rule preserved)
hidden           CORRETA — wall shot empty, delta == 0 asserted
shade            CORRETA — roofed sheep reads
walk             CORRETA — mid-stride legs offset, differs from IDLE (asserted)
```

**Verdict: CORRECT and GOOD ENOUGH for phase 1** (cuboids + shading +
animation). One real defect found and fixed in evaluation: 0.06-block eyes
projected to ~1 px at five blocks and vanished on rounding (zombie-front
had zero red pixels). Eyes are now ≥0.08 blocks (2–3 px at 5 blocks,
chunky-Minecraft by design) and re-verified present. No redesign: at 5
blocks the models are 11–17 px tall — fine detail at the 240p readability
limit is inherent to the panel, and the close-up proves the geometry.

## 4. Acceptance (§21) — all met on host

- [x] front/side/back show tridimensional volume (4 pig angles incl. 3/4);
- [x] limbs have spatial position (walk stride, reach arms);
- [x] head has depth (snout/eyes protrude with parallax);
- [x] model animates through states (IDLE/WALK/HURT/ATTACK asserted);
- [x] correct occlusion (partial + hidden + pair);
- [x] cost compatible — host ~21 µs/mob; Nano measurement pending below.

## 5. Nano protocol (NOT RUN — no hardware)

On the RG Nano with `dist/minenano.opk` (249.856 B, SHA-256
`35CEB055…B49A778`, 2026-10-08, includes the 3D mobs):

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
world rays stand), no new mob kinds or AI.
