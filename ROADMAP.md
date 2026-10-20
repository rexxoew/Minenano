# Roadmap

The product target is a compact, original voxel sandbox with the exploration,
building, and Survival progression of Minecraft Java Beta 1.7.3, adapted to the
RG Nano's 240x240 display, ARM CPU, memory, and controls. The block catalog is a
reference for scope, not evidence that all Beta blocks are implemented. See
[`docs/BETA_1_7_3_ROADMAP.md`](docs/BETA_1_7_3_ROADMAP.md) and
[`docs/BETA_1_7_3_BLOCKS.md`](docs/BETA_1_7_3_BLOCKS.md).

## Current milestone- **Playable foundation — implemented:** finite **864 x 864 x 128** seeded world
  (54 x 54 chunk columns of 16x16), software voxel renderer, mining/placement,
  movement and swimming, pause menu, an inventory that is one **36-slot pool**
  with a 9-slot hotbar referencing its slots plus a read-only catalog of every
  block and material, original texture
  atlas, sky/day-night cycle, and **MNR2 persistence** (`world.dat` manifest +
  `r.<rx>.<rz>.mnr` region files; format version 2) in place of the legacy v12
  full-map save. Legacy v5-v12 saves are **never read, written or deleted** — the
  migration chain is recorded history, not a live path.
- **Input recovery and mining progression — implemented in source:**
  menu/inventory navigation fixes, RG Nano modifier hints, separate material
  counts, sticks, four pickaxe tiers, a contextual furnace and tier-gated drops.
  Save v11 stores tool/material fields plus up to 16 sparse furnace records;
  save versions v5-v10 migrate. Automated host logic/world/collision and sky
  suites pass; the physical RG Nano has not been tested.
- **Contextual recipe browser — implemented in source:** use Select while
  targeting a crafting table to open recipe-first crafting with a 3x3 preview;
  D-pad browses with delayed repeat, A crafts, and B closes. Current recipes cover furnace, chest,
  torch, stairs, fence, ladder, trapdoor, wooden door and four pickaxe tiers.
  Outside the table, quick craft only handles 2x2 essentials. This
  preview/browser is not a manual grid for moving items.- **Inventory and crafting UX — implemented in source:** one pool of 36 slots
  holds every stack (blocks, materials and tools, one tool per slot with its
  own wear), the hotbar stores slot **references**, and the hand follows the
  focused shortcut (a tool in hand works but never places); the verbs are
  buttons rather than drags: move/merge/swap, move stack, split in half
  (tools refuse), quick transfer of blocks and tools to a shortcut, worn tool
  drops, and eat, with a per-pane hint line and a toast for refusals. The
  CRAFT pane is result-oriented (`have/need` per
  ingredient with a drawn tick or cross, `READY`/`MISSING`, a lit `[CRAFT]`)
  and a full pool sends the result to the ground instead of destroying it.
  Pane text is dark-on-light at larger sizes for the key lines. MNR2 is at
  format version 6 (tools in slots, per-slot wear; v5 refuses like every
  earlier layout change). Measured host captures at 240x240 and the layered
  audit are in
  [`docs/INVENTORY_CRAFT_UI.md`](docs/INVENTORY_CRAFT_UI.md); the device pass
  is still open (reopened once by this pass — new layout, new captures).
- **Survival mechanics — implemented in source:** the classic set the audit
  named as missing is in. A chest opens a real 18-slot storage pane whose
  cursor runs over the chest and the 36-slot pool together (up to 16 chests
  persist); armor occupies four slots and reduces damage by defense points; a
  bucket carries water, lava and milk; a bow fires ballistic arrows out of a
  fixed pool that skeletons share; dying scatters the pool on the ground and
  the bed anchors the respawn. Sand and gravel fall, leaf canopies decay,
  water and lava flow (obsidian on a source, cobblestone on a flowing cell),
  fire spreads and burns out, redstone wire conducts with the torch inverter,
  and a bed sleeps through to dawn. Five mobs joined pig, sheep and zombie:
  spider, skeleton, creeper, cow and chicken, with a flee state for hurt
  animals. Damage now flashes the screen, item icons sample the whole tile, and
  SHORT fog moved 9 -> 12 blocks. The deferred world rules live in
  `src/game/world_sim.c`; `game.c` dropped from 6765 to 6450 lines. The device
  pass is still open.
- **Feature parity — incomplete:** the 97-entry internal catalog maps the Beta
  block registry, but most blocks do not yet have faithful geometry, metadata,
  recipes, drops, or behavior. This is not a claim of a complete Beta game.

## What a first hour looks like today (scripted playtest, iteration 34)

Measured with `tests/playtest_session.c` — real button presses, no function
calls, captures in `build/tests/playtest/`:

- The starter kit is **20 dirt and 9 planks**, which is exactly a crafting
  table (4) plus sticks (2) plus a wooden pickaxe (3). The first tree is now a
  choice about where to build instead of a forced tutorial step; before this
  the kit held 8 and was one plank short of that chain.
- The crafting table's browser is honest — it lists each ingredient as
  `have/need` in green/red with `READY` / `NEED ITEMS` — and the opening chain
  now reaches `READY` without felling anything. Every other recipe still needs
  the world.
- The first 60 seconds carry four hints on the ordinary toast bar (`HOLD R:
  MINE`, `TAP L: PLACE`, `SELECT: CRAFT`, `L+A: JUMP`), each skipped once that
  verb has been used, and the tour retires for good after the window closes.
- A mob hit **moves the body**: about half a block away from the attacker plus
  a small hop, with the same axis-by-axis collision as walking, so no push can
  tunnel through a wall.
- Survival has entities now, and they are the 3D kind the earlier text said
  needed a renderer phase: a fixed pool of 24 articulated low-poly mobs across
  eight kinds (`src/renderer/mob_model.c`), plus fixed pools of item drops and
  arrows. A creeper detonates at melee range instead of biting, skeletons shoot
  back, spiders climb and leap, and a hurt animal flees. Health, damage,
  drowning, falls, respawn and tool wear remain implemented and measured, so
  the pressure that is left is environmental: food never drains and health
  regenerates.
- A chest is storage (18 slots, cursor over chest + pool, 16 persisted per
  world) and a bed sleeps through to dawn and anchors the respawn. Audio is
  on by default: an 8-voice mixer over a configured /dev/dsp (34 baked
  events, noise-led footsteps and digging per material, and eating, drinking,
  a chest lid and a door each with their own voice), silent when the device
  has no DSP.
- The world comes up in ~354 streaming units (5.9 s on the host) behind a
  loading screen with real progress. The "94–125 ms edit frame" this line used
  to quote is retired: it came from a pre-A1 measurement with a 15.6 ms
  resolution timer (see `docs/LIMITATIONS.md`), and the current cost of an
  edit-to-commit frame is an open measurement the frame-instrumentation task
  owns.

## Next milestones

1. **Define the Beta block state model:** no nominal block IDs are missing, but
   cells currently store only an 8-bit type. Specify variants and block/item
   categories, then add compact metadata with v5–v11 save migration. Avoid a
   dense 16-bit world until Nano memory is measured.
2. **Implement shape-aware blocks:** give slabs, stairs, snow layers, doors,
   beds, fences, cake, plants, signs and rails correct collision, targeting and
   rendering. Add per-face textures and cutout sprites within a measured CPU/RAM
   budget.
3. **Finish core crafting and items:** the remaining tools, materials, recipes
   and drops. The interface stays **result-oriented** — a recipe browser, not a
   manual 2x2/3x3 assembly grid, recorded as a deliberate divergence in
   [`docs/CRAFTING_RECIPES.md`](docs/CRAFTING_RECIPES.md) — and item stacks are
   already the storage model. Preserve
   save migration and verify historical outputs against the exact Beta 1.7.3
   client.
4. **Complete basic Survival:** health, damage, respawn, armor, era-correct food,
   simple combat, and a small, budgeted set of entities. Do not add Beta 1.8 hunger.
5. **Make controls comfortable and validate:** the event parser, mapping and
   menu/inventory flow now have host integration coverage; validate physical
   mappings and station flows on hardware, and refine HUD button hints and
   target/place feedback. The inventory itself is button-driven now; what is
   left for it is the arm's-length reading on the device.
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
