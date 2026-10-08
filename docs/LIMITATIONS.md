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
* The inventory browser lists placeable block types, thirteen material counts
  and every tool in the pool. Tools live in pool slots (one per tool, each
  with its own wear: wood 60 uses, stone 132, iron 251, diamond 1562; shears
  238, hoe shares its tier's durability) and are held by pointing a hotbar
  shortcut at their slot — the hand follows the focused shortcut, so a tool
  in hand cannot place blocks and a block in hand mines by hand. Every
  tool exists in all four tiers plus shears in iron. The hoe tills grass/dirt
  into farmland on a top-face click; seeds planted on farmland grow through
  eight stages on a bounded random tick, and a mature crop drops wheat plus
  seeds (bread bakes from 3 wheat, no furnace). Crafting a tool stocks
  another copy in the pool (a full pool drops it at the player's feet). A contextual furnace accepts iron/gold ore, sand
  and cobblestone plus coal, planks/logs or sticks as fuel, then produces ingots,
  glass or stone; up to 16 sparse furnace records persist in v10+ saves.
  Crafting is a recipe-first browser of 54 selectable recipes across five
  categories (tools, weapons, building, utility, materials) with per-family
  variants, not the Beta 2x2/3x3 grid. The 97 internal IDs map to Beta IDs 0–96, but many
  textures, metadata/states, geometry, collision rules, mining drops and
  interactions are still generic or absent. A full inventory keeps a block in
  place when its drop cannot be collected.
* Water is non-solid and **translucent**, not opaque: a pixel that lands on water
  is blended once with a single re-cast of the same ray behind it (`lerp_rgb` at
  `WATER_BLEND` = 96 of 256, `src/renderer/voxel_renderer.c`), and the re-cast
  **resumes from the water surface** instead of walking from the camera again.
  What is still missing is refraction, reflection and any *sorted* translucency
  (ice included). **Water and lava both flow now.** There is a bucket (empty,
  water, lava, milk) and a flowing cell creeps sideways over solid ground,
  falls into the cell below and evaporates when no source is left within three
  blocks; water meeting lava sets the lava into obsidian (a source) or
  cobblestone (a flowing cell), and lava sets a flammable neighbour alight.
  The step is the deferred, hashed one in `src/game/world_sim.c`, not a
  per-cell scheduled tick: a few columns near the player per batch, so a
  poured ocean drains a beach slowly rather than instantly, and a cave lake
  does not flood the world while the player is elsewhere.
* Leaves, glass, plants and rails use binary cutout (clear texels continue the
  ray).
* **The block-box module is live, and partial shapes are hit, targeted and
  collided as their own geometry.** `src/game/shapes.[ch]` is read by four
  call sites in the shipping build, and has been since `0df21c4`:
  - the detailed DDA runs a ray-vs-box test per solid, non-full cell
    (`src/renderer/voxel_renderer.c:3432-3436`, helper `hit_shape_box` at
    `:2100-2117`), so a ray that misses a slab's half of the cell keeps
    marching;
  - targeting honours the same contract (`game_ray_target`,
    `src/game/game.c:2203-2214`), so a slab cannot be aimed at through the
    empty half of its cell;
  - the collision sweep reads the boxes twice: for the vertical support
    surface (`block_volume_y`, `src/game/game.c:1200-1224`) and for
    two-block body clearance (`clear_player_at`, `src/game/game.c:1269-1300`);
  - texturing normalizes the tile to the struck box (`face_uv_box`,
    `src/renderer/voxel_renderer.c:2055`, called from `:4740`).

  **What is still missing is only the drawn geometry.** The struck face is
  textured at the cell boundary rather than at the box it belongs to, so a
  bottom slab's top surface is painted at y+1 instead of y+0.5 and its side
  shows the whole tile compressed into half a block. Geometry, hits and
  collision are already per-box; the *rendered* silhouette is not.
* **The survival additions have an honest ceiling, and these are its edges.**
  The chest is a single block holding 18 slots (the era's single chest holds
  27), up to 16 chests persist per world, and there is no double chest, chest
  cart or chest on a donkey. Armor is four slots and damage reduction by
  defense points (`game_armor_defense_total`); a worn piece does not wear out
  yet, and there are no enchantments or armor stands. A bucket fills from the
  aimed cell and pours onto the ground ahead — milk is drunk, not poured — and
  there is no dispenser, cauldron or bucket-in-furnace use. The bow fires on
  the press (no charge time) out of a fixed arrow pool shared with skeletons,
  and a spent arrow comes back as an item where it stopped. Sand and gravel
  move a whole stack down to its first supported cell in one step: there is no
  falling-block animation, no crush damage, and no gravity for any other block.
  A bed sleeps instantly through to dawn and anchors the respawn; there is no
  sleep animation, no "bed is obstructed" rule, and no change to where monsters
  may spawn. Redstone conducts and inverts (the wire meta bit, a torch
  inverting its support, a lever or button toggling) but does not actuate:
  pistons, doors and dispensers ignore a powered wire, and a lit repeater is a
  source rather than a delay. Fire is lit by lava setting a flammable neighbour
  alight — there is no flint-and-steel use verb — and spread and burnout are the
  bounded hashed pass in `src/game/world_sim.c`, so a forest fire eats a few
  cells per batch rather than running on the era's per-chunk tick.
* There is **no multiplayer**, and the entities are the fixed-pool item drops
  plus a fixed pool of 24 mobs. Eight kinds exist: pig, sheep, cow and chicken
  by day, zombie, skeleton, creeper and spider by night (the hostiles despawn at
  dawn). Cows give leather and milk (a bucket in hand plus a press), chickens
  lay and can be made to throw an egg, spiders climb and leap, skeletons shoot
  arrows from the same fixed arrow pool the player's bow uses, and a creeper
  that closes to melee range detonates instead of biting. A hurt animal flees
  (`MOB_AI_FLEE`) rather than standing in its hurt state. Contact damage is
  routed through the same respawn path as falls. Mob movement
  resolves collisions per axis, so a body blocked diagonally slides along the
  free axis instead of stopping dead, and its clearance reads the same partial
  shape boxes the player collides against: a slab is a half-block step, stairs
  are two half steps, a fence blocks only its post and a torch blocks nothing
  (`tests/test_mob_shapes.c`, `tests/test_game.c`). Audio is
  **off by default**: the driver is a best-effort mono 8-bit 8 kHz path on
  `/dev/dsp` behind a SOUND toggle (settings v6), and a silent driver was
  chosen over the always-on square-wave beeper, which is not the target sound
  either. Events (break, place, step, hurt, craft, pickup) are centralised and
  cost ~1 ns while off (docs/SYSTEM_COST_REPORT.md). On a 240x240 screen the
  only feedback for
  break and place used to be the pixels, and
  the refusal toasts exist precisely because "nothing happened" is invisible.
  Those toasts are now drawn by the panels as well as by the world HUD — a
  refusal raised from inside the inventory, the craft pane or the furnace takes
  the panel's own hint line, because before that it expired under a panel that
  covered the only place it could appear.
* **Health is drawn; food heals instead of filling a bar.** The strip above
  the hotbar carries ten hearts (`draw_heart`/`draw_health`) reflecting
  `game->health`, with half hearts for odd values. Beta 1.7.3 has no hunger:
  eating an apple (from leaf blocks; the inventory pane eats one with `Y`)
  restores `APPLE_HEAL` health directly; bread (`BREAD_HEAL`) and pork
  (`PORK_HEAL`) from the farm and the hunt work the same way, smallest heal
  first. There is no hunger bar, no saturation,
  no stamina and no thirst, and `game->food` is kept in the save only for
  compatibility.
* **Weather is 3D.** Rain and snow are world-space particles projected through
  the camera basis (`draw_precip`), so looking up or down moves them and near
  drops are larger than far ones; a per-column top check keeps caves, houses
  and overhangs dry. The earlier version was a screen-space filter that
  ignored the camera. There is no thunder, no lightning, no sound and no
  snow *layer* accumulation or melting.
* **There is no calibration screen.** `CALIBRATE` is not a game feature: no
  menu entry, button, `Game` field or flow. `src/game/calib.c` and the
  renderer's `voxel_renderer_calibrate_*` stages survive as harness code — a
  debug build or a benchmark tool links them to re-measure the device — and the
  host suite still builds and runs `tests/test_calib.c`. The only device
  instrument the shipping game exposes is `START` → `PERF OVERLAY`.
* **Creating and loading a world both take ~354 streaming units** (5.9 s on the
  host; the device is slower) before physics resumes. The panel now draws a
  loading screen with the real column count instead of freezing on the title
  screen, but the wait itself is unchanged: one 16^3 section of work per frame,
  no worker thread.
* **Editing a block dirties the column; the commit lands in a later frame.**
  An edit only marks `column->dirty` (`src/game/world.c:848`); the write
  happens inside a later `game_load_progress` frame via `write_one_section`
  into `region_store_commit_write_column`, which since the A1 fix performs a
  single `sync_file` (`fflush` + `_commit`,
  `src/game/region_store.c:114-119`). The "94-125 ms in a single frame"
  figure is retired: it was measured pre-fix with `GetTickCount64` (15.6 ms
  resolution) as the worst frame of a playtest scenario, not an edit frame.
  No current host number exists for the edit-to-commit frame; the Hitch
  task's step 2 (frame instrumentation) owns that measurement, and the
  full-frame profile in `docs/FULL_FRAME_PROFILE.md` makes no edits, so it
  does not cover it either.
* Walking into the edge of the resident window stops the player until the
  nearest columns land (the window shift is deferred while anything is dirty),
  behind a `LOADING` banner: measured at 20 frames (0.33 s) on open ground on
  the host, and the 7x7 cache that would hide it stays disabled pending the
  device benchmark.
* Host benchmark numbers do not establish RG Nano FPS and were measured on a
  shared workstation with a few percent of run-to-run variance. Peak application
  RAM and compatibility across OS variants are unknown. The post-audit
  hardening harness that answers this on the device is
  `tests/device_hardening.c` (frame mean/p95/worst, FPS, RSS, mobs 0/8/16/24,
  drops, open inventory, spawn time), built by
  `scripts/build-device-hardening.sh`; **it has not been run on hardware, and
  the gate for the mob/drop/inventory cost stays open until it is**
  (`docs/POST_AUDIT_HARDENING.md`).
* The SwedenMC codebase is reference-only because its repository has no
  redistribution license and describes a decompiled-source origin.
* **The Nether dimension is deferred and documented as pending.** Nether generation,
  Obsidian portal ignition (`BLOCK_NETHER_PORTAL`), dimension transitions, Ghasts,
  and Zombie Pigmen are planned and documented in `docs/NETHER_ROADMAP.md`.

