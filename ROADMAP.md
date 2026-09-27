# Roadmap

The product target is a compact, original voxel sandbox with the exploration,
building, and Survival progression of Minecraft Java Beta 1.7.3, adapted to the
RG Nano's 240x240 display, ARM CPU, memory, and controls. The block catalog is a
reference for scope, not evidence that all Beta blocks are implemented. See
[`docs/BETA_1_7_3_ROADMAP.md`](docs/BETA_1_7_3_ROADMAP.md) and
[`docs/BETA_1_7_3_BLOCKS.md`](docs/BETA_1_7_3_BLOCKS.md).

## Current milestone

- **Playable foundation — implemented:** bounded 128x48x128 seeded world,
  software voxel renderer, mining/placement, movement and swimming, pause menu,
  paginated block inventory, original texture atlas, sky/day-night cycle, and
  version-10 saves with migration from v5–v9.
- **Input recovery and mining progression — implemented in source:**
  menu/inventory navigation fixes, RG Nano modifier hints, separate material
  counts, sticks, four pickaxe tiers, a contextual furnace and tier-gated drops.
  Save v11 stores tool/material fields plus up to 16 sparse furnace records;
  save versions v5–v10 migrate. Automated host logic/world/collision and sky
  suites pass; the physical RG Nano has not been tested.
- **Contextual recipe browser — implemented in source:** use Select while
  targeting a crafting table to open recipe-first crafting with a 3x3 preview;
  D-pad browses with delayed repeat, A crafts, and B closes. Current recipes cover furnace, chest,
  torch, stairs, fence, ladder, trapdoor, wooden door and four pickaxe tiers.
  Outside the table, quick craft only handles 2x2 essentials. This
  preview/browser is not a manual grid for moving items.
- **Mobs — implemented in source:** `mobs.c` (pool, spawn rules, AI, melee) with
  `tests/test_mobs.c` and a scripted `mobs` playtest scenario; `src/main.c`
  enables them for the shipping session, host suites keep the quiet world. Named
  next step: widen the material table so the other families can drop something.
- **Feature parity — incomplete:** the 97-entry internal catalog maps the Beta
  block registry, but most blocks do not yet have faithful geometry, metadata,
  recipes, drops, or behavior. This is not a claim of a complete Beta game.

## What a first hour looks like today (scripted playtest, iteration 34)

Measured with `tests/playtest_session.c` — real button presses, no function
calls, captures in `build/tests/playtest/`:

- The starter kit (20 dirt, 8 planks) is **one plank short of a crafting table
  plus a wooden pickaxe**, so the first task in every new world is felling a
  tree. Deliberate or not, that is the tutorial the game currently writes; two
  more planks (or 2 logs) would make the opening craftable.
- The crafting table's browser is honest — it lists each ingredient as
  `have/need` in green/red with `READY` / `NEED ITEMS` — but with the starter
  kit every one of the 19 recipes reads `NEED ITEMS` until the tree is felled.
- Survival has mobs now (iteration 36): eight families in a fixed 24-slot pool,
  passives by day, hostiles in the dark, a swing that needs reach and a clear
  line of sight, and contact damage through the same door as a fall. What is
  still missing is the rest of the pressure: food never drains, health
  regenerates, and a kill can only drop wool, so night is a fight you can win by
  walking away. Health, damage, drowning, falls, respawn and tool wear are all
  implemented and measured.
- Chests and beds are craftable and placeable but inert (no storage UI, no
  sleeping), and there is no audio at all — break and place are silent, which is
  the largest missing feedback channel on a handheld.
- The world comes up in ~354 streaming units (5.9 s on the host), now behind a
  loading screen with real progress, and a block edit costs one 94–125 ms frame
  (region commit). Both are performance items rather than gameplay ones.

## Next milestones

1. **Define the Beta block state model:** no nominal block IDs are missing, but
   cells currently store only an 8-bit type. Specify variants and block/item
   categories, then add compact metadata with v5–v11 save migration. Avoid a
   dense 16-bit world until Nano memory is measured.
2. **Implement shape-aware blocks:** give slabs, stairs, snow layers, doors,
   beds, fences, cake, plants, signs and rails correct collision, targeting and
   rendering. Add per-face textures and cutout sprites within a measured CPU/RAM
   budget.
3. **Finish core crafting and items:** add manual Beta 2x2/3x3 slot interaction,
   item stacks and the remaining tools, materials, recipes and drops. Preserve
   save migration and verify historical outputs against the exact Beta 1.7.3
   client.
4. **Complete basic Survival:** health, damage, respawn, armor, era-correct food,
   simple combat, and a small, budgeted set of entities. Do not add Beta 1.8 hunger.
5. **Make controls comfortable and validate:** the event parser, mapping and
   menu/inventory flow now have host integration coverage; validate physical
   mappings and station flows on hardware, and refine HUD button hints,
   target/place feedback and keyboard-free inventory.
6. **Improve world systems:** add biomes and consider lightweight chunk streaming
   only if measured Nano memory allows.
7. **Profile and validate on hardware:** measure full-frame time, memory,
   generation, save/load, framebuffer formats and save location. Measure renderer
   and real framebuffer-present time separately at p50/p95/max, with open-sky and
   wall-facing scenes. Tune resolution and frame limit from those results.

   The instruments exist and have been used twice: `START` → `CALIBRATE` produced
   **57.8 / 89.3 ms** and the second session **67.0 / 95.7 ms** (both with
   3.5–3.6 MiB resident, both in `docs/nano_profile-rg_nano-2026-09-25*.txt`),
   and `./run-performance-suite.sh` runs the host side, applies a profile as a
   calibrated model (`--model`, pinned to the profile's own world) or
   cross-compiles the same suite for ARMv7 (`--device`).

   **What the measurements changed about the plan.** Traversal of cells is ~73%
   of the device's frame (at least ~46%) while shading arithmetic and framebuffer
   writes together are ~8%, so the two optimisation steps that come after the DDA
   have a ceiling of about 5 ms of 67. The gap to 30 FPS is 42–50% of the frame
   with the distant level already off, and the lever that scales traversal
   directly is the pixel count — one ray per pixel — where 176x176 models at
   ~33 ms and 160x160 at ~27 ms. The distant level, at FAR, is a **cost paid for
   horizon** (+29 to +31 ms), not a saving.

   What is still open in [docs/LOD1_FINAL_REPORT.md](docs/LOD1_FINAL_REPORT.md):
   differential frame stages, so the frame can be attributed by measurement at the
   device's own pose instead of by a per-unit cost that varies 1.6–8x with that
   pose, and the physical button sheet. **LOD2 must not start until those close**,
   and the base renderer comes before LOD1 and long before LOD2.

## Packaging and device status

Static ARMv7 OPK packaging and local package verification are available. Host
benchmarks are not device performance measurements. Launch, framebuffer, button
mapping, save persistence, stability, and FPS remain unverified on physical
hardware. Keep this status explicit until the device pass has been completed.
