# Current limitations

* This is an early software prototype, not a feature-complete game.
* The framebuffer has not been opened on an RG Nano. Everything below the
  rendering and input abstraction still needs a physical-device pass; an
  unreadable `/dev/input/event*` now at least shows a message on the panel instead
  of exiting silently.
* **Saves are MNR2 only.** A world is a small `world.dat` manifest plus one
  `r.<x>.<z>.mnr` region file per 16x16 chunk columns. The legacy
  `minenano-save.dat` (formats up to v12) is **kept on disk but never read,
  written or imported**; a first run without `world.dat` creates a new world
  and reports that the old save was left alone. There is no importer yet, and
  device-side save/load has not been tested on the RG Nano.
* The save location is probed for writability, but which directories are actually
  writable on each RG Nano firmware image is unverified. Use `MINENANO_SAVE_DIR`
  to force a known-good location such as the SD card.
* Input is not grabbed, so firmware/system key chords can still receive their
  events. The camera map follows the Nintendo diamond (X up, B down, Y left,
  A right) and the pure mapper now has host tests for key aliases and chords;
  full evdev reading and physical controls still need testing on an RG Nano.
  `L` places on release and is the modifier only while a chord partner is
  pressed during the press, with an explicit state machine and host tests; how
  that split feels on the physical shoulder still needs device testing.
* Movement has terrain collision, jump, gravity, step-up and water physics,
  plus falling damage, drowning, health/food and a recovery-based respawn.
  There is still no full AABB physics (collision is leading-edge plus body
  clearance) and no hunger drain.
* There is a **startup title screen** with continue / new world / game mode /
  settings / quit, and a **Survival/Creative** mode switch (creative is
  invincible, breaks in one hit and places for free). Creative has no flight
  and no separate item picker: it reuses the same inventory list, just without
  the stock filter. There is still only one world slot — no world list, naming
  or deletion — and the startup menu has no animated background or music.
* The world is a **finite 864x864x128 map** (54x54 chunk columns, 4x4 region
  files) with a bounded 5x5 column cache (about 1.56 MiB of block/metadata).
  Streaming advances at most one 16^3 section per loop step; there is no
  worker thread and no mesh cache. A chunk that is not resident is never
  treated as air: reads return bedrock, edits are rejected and the raycaster
  stops in haze, so the player waits at a loading border instead of walking
   into a hole. The 7x7 cache exists but stays disabled pending the LOD2 gate.
   Device-side throughput is no longer in that list: the device's own calibration
   screen has measured it (`NANO_PERFORMANCE_PROFILE.md` §2). Region compaction
   and the 7x7 window still are.
* **The distance beyond the window is LOD1 only.** 2x2x2 cells derived
   straight from the seed (805,984 bytes, 224x224 blocks) extend the horizon
   under the FAR preset, but LOD2/LOD3/LOD4 do not exist yet — the plan stops
   after LOD1 by agreement. At that resolution caves are not resolved, and
   water, foliage and structures aggregate into a single dominant block. The
   distant walk now has the same empty-section skip the detailed walk has, and
   it is byte-identical to the plain walk; measured, it removed 49% of the
   distant cell steps on `relief` and cut the cost the level adds from +8.62 to
   +3.01 ms (`LOD1_PERFORMANCE.md`). Host A/B captures exist; **no RG Nano FPS
   or RAM number has been measured for the hierarchy**, so whether the far
   preset is usable on the device is still open.
* **The horizon silhouette is worldgen, not a renderer artefact.** A probe of
   the generator along the relief camera's view direction returns a plateau at
   height 74–81 over more than 200 blocks — a +-3 block variation that
   silhouettes as a straight top edge, and at 2-block LOD1 resolution it has a
   flat top. Three shading defects made it read as a wall (a 28% contact-shading
   darkening applied to the whole horizon, fog saturating at 0.90 instead of
   1.00, and a texture cutoff before the fog distance) and all three are fixed.
   Rounding the silhouette itself needs a finer representation or different
   terrain, and neither is in scope for this phase.
* **The L press/release feel is untuned on the device.** The rule is
   partner-driven, not time-based: releasing `L` places the block unless a
   chord partner (`A`/`B`/`X`/`Y` or `←`/`→`) was pressed *during* the press, in
   which case it is the modifier. There is no tap threshold to tune any more,
   but whether a 250 ms shoulder press and a deliberate chord feel right on the
   RG Nano still needs hands-on testing; the states are exercised by
   `tests/test_input_tap_hold.c` and `tests/test_lod_input.c`.
* The inventory browser lists placeable block types, eight material counts and
  the equipped tool. One equipped slot holds a tool **kind** (pickaxe, axe,
  shovel, sword, shears) and a **material tier** (wood 60 uses, stone 132, iron
  251, diamond 1562; shears 238). Pickaxe, axe, shovel and sword exist in all
  four tiers and shears in iron; a hoe does not exist because there is no
  farming to use it on. Crafting a different tool **replaces** what is equipped,
  and re-crafting the same tool at an equal or worse tier is refused — there is
  one slot, not a tool rack. A contextual furnace accepts iron/gold ore, sand
  and cobblestone plus coal, planks/logs or sticks as fuel, then produces ingots,
  glass or stone; up to 16 sparse furnace records persist in v10+ saves.
  Crafting is a recipe-first browser of 45 selectable recipes with page jumps,
  not the Beta 2x2/3x3 grid. The 97 internal IDs map to Beta IDs 0–96, but many
  textures, metadata/states, geometry, collision rules, mining drops and
  interactions are still generic or absent. A full inventory keeps a block in
  place when its drop cannot be collected.
* Water is non-solid and **translucent**, not opaque: a pixel that lands on water
  is blended once with a single re-cast of the same ray behind it (`lerp_rgb` at
  `WATER_BLEND` = 96 of 256, `src/renderer/voxel_renderer.c`), and the re-cast
  **resumes from the water surface** instead of walking from the camera again.
  What is still missing is refraction, reflection and any *sorted* translucency
  (ice included). There is no bucket, so water cannot be placed, and static water
  does not flow.
* Leaves, glass, plants and rails use binary cutout (clear texels continue the
  ray).
* **Slabs, stairs, fences, doors, beds, snow layers, cake and torches render and
  collide as full cubes.** `src/game/shapes.[ch]` already describes their real
  cell-local collision boxes and `tests/test_shapes.c` passes, but nothing reads
  it yet: wiring it in needs a ray-vs-box intersection inside the DDA loop plus
  a matching collision sweep, which is a renderer phase of its own. Until then
  the shape data is a validated, unused description.
* **Mobs are a fixed pool of 24, and only one of them can drop anything.** The
  simulation, the spawn rules, the melee and the damage are in (`mobs.c`, turned
  on by `game.mobs_enabled` in `src/main.c`), but a kill can only leave what the
  item system can express: wool, from a sheep. There are no feather, leather,
  beef or gunpowder ids yet, so every other family is a clean kill with no drop;
  widening the material table is the named next step and needs a tail in the
  save format for the new ids. Mobs never break, build or explode, skeletons do
  not shoot, and a hostile reaches the player through a 1.2-block contact radius
  instead of a ranged attack. A swing needs the reach test **and** a clear line
  of sight, so a body behind a wall neither takes the hit nor interrupts mining;
  that also means a mob standing in tall grass is reachable (the sight march
  ignores what a body can walk through), while one behind glass is not.
* **Nothing about a mob is saved.** The pool is deliberately not serialized: a
  reloaded world starts empty and repopulates on the 20-second spawn timer. Two
  sessions in a row therefore have the same terrain and different company — and
  nothing in the world depends on a mob being where it was.
* There is **no audio and no multiplayer**, and the only other entities are the
  fixed-pool item drops. The absence of sound is felt most on break and place:
  on a 240x240 screen the only feedback for those two actions is the pixels, and
  the refusal toasts added in iteration 34 exist precisely because "nothing
  happened" is invisible.
* **Creating and loading a world both take ~354 streaming units** (5.9 s on the
  host; the device is slower) before physics resumes. The panel now draws a
  loading screen with the real column count instead of freezing on the title
  screen, but the wait itself is unchanged: one 16^3 section of work per frame,
  no worker thread.
* **Editing a block costs one long frame.** The dirty column commits with a
  payload sync and an index sync, measured at 94–125 ms in a single frame on the
  host. On a microSD that is a visible hitch on top of a 60–95 ms frame; the fix
  changes the durability contract and has not been decided.
* Walking into the edge of the resident window stops the player until the
  nearest columns land (the window shift is deferred while anything is dirty),
  behind a `LOADING` banner: measured at 20 frames (0.33 s) on open ground on
  the host, and the 7x7 cache that would hide it stays disabled pending the
  device benchmark.
* Host benchmark numbers do not establish RG Nano FPS and were measured on a
  shared workstation with a few percent of run-to-run variance. Peak application
  RAM and compatibility across OS variants are unknown.
* The SwedenMC codebase is reference-only because its repository has no
  redistribution license and describes a decompiled-source origin.
