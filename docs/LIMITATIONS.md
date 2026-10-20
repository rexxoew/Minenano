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
* Movement has terrain collision, jump, gravity, step-up and water physics
  (walk 4.3, swim-up and sink at 2, ladders climb, sneak crawls at 1.3 and
  refuses edges), plus era-rounded fall damage, drowning with bubbles,
  lava/fire/cactus/suffocation burns, health/food and a world-spawn respawn
  behind a loading screen. Sprint (L+B) stays as the Nano stand-in for
  double-tap. There is still no full AABB physics (collision is leading-edge
  plus body clearance) and no hunger drain.
* There is a **startup title screen** with continue / select world /
  settings / quit. SELECT WORLD lists **five world slots** (create with a
  picked or typed name and a shown seed, play, delete with confirmation); a
  pre-slot world in the save root moves into slot 1 on boot. Five is a hard
  cap, worlds cannot be renamed or copied after creation, and the list shows
  no play time or last-played date (the handheld has no reliable clock).
  The **Survival/Creative** mode is chosen per world at creation (creative is
  invincible, breaks in one hit, places for free and flies — double-tap jump,
  jump rises, sneak sinks, landing ends it). Creative has no separate item
  picker: it reuses the same inventory list, just without the stock filter.
  The startup menu has no animated background or music.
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
 * **The distance beyond the window is LOD1 plus an LOD2 fallback.** 2x2x2 cells derived
    straight from the seed (805,984 bytes, 224x224 blocks) extend the horizon
   under the FAR preset, and 4x4x4 height-rule cells (392 KiB, 448x448, LOD1-idle
   streaming, window-suppressed) answer LOD1's gaps; LOD3/LOD4 exist as pure
   derivation behind a harness-only switch (off in shipping). At that resolution caves are not resolved, and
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
* The inventory browser lists placeable block types, materials and
  every tool in the pool. Tools live in pool slots (one per tool, each
  with its own wear: wood 60 uses, stone 132, iron 251, diamond 1562, gold
  33; shears
  238, hoe shares its tier's durability) and are held by pointing a hotbar
  shortcut at their slot — the hand follows the focused shortcut, so a tool
  in hand cannot place blocks and a block in hand mines by hand. Every
  tool exists in all five tiers plus shears in iron. The hoe tills grass/dirt
  into farmland on a top-face click; seeds planted on farmland grow through
  eight stages on a bounded random tick with light 9+ and faster on wet
  soil, a hard landing tramples soil back to dirt, and a mature crop drops wheat plus
  seeds (bread bakes from 3 wheat, no furnace). Crafting a tool stocks
  another copy in the pool (a full pool drops it at the player's feet). A contextual furnace accepts iron/gold ore, sand,
  cobblestone, raw pork, clay balls, logs and cactus plus coal, charcoal,
  planks/logs or sticks as fuel, then produces ingots,
  glass, stone, cooked pork, brick, charcoal or dye; up to 16 sparse furnace records persist in v10+ saves.
  Crafting is a recipe-first browser of 105 selectable recipes across five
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
  Still water settling between two sources becomes a source itself (the 2x2
  spring; lava never renews).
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

  **Partial shapes draw their own geometry.** Rays stop at box faces
  (`ray_box_entry`) with box-normalized UVs, gated by
  `tests/shapes_image_gate.c` — collision, aim and drawing agree per box.
* **The survival additions have an honest ceiling, and these are its edges.**
  A chest holds 18 slots (the era’s single chest holds
  27); two adjacent chests open one 36-slot double, up to 16 records
  persist per world, and there is no chest cart or chest on a donkey.
  Armor is four slots with era-table wear per hit (breaking with a
  toast) and damage reduction by defense points
  (`game_armor_defense_total`); there are no enchantments or armor
  stands. A bucket fills from the aimed cell and pours onto the ground
  ahead — milk is drunk, not poured — and lava buckets smelt (20000
  ticks, pail back); dispensers pour from stock, but there is no
  cauldron. The bow fires on the press (no charge time) out of a fixed
  arrow pool shared with skeletons, and a spent arrow comes back as an
  item where it stopped (walk over it to pick it up); eggs hatch and
  snowballs shove. Sand and gravel
  fall as animated entities (one mini-cube each, landing back into the
  world or dropping as an item); a falling block that lands on a head
  crushes for up to 10 half-hearts (a MineNano rule, not verified against
  Beta 1.7.3; see `docs/MECHANICS_PASS.md`), and no
  gravity for any other block. Flint and steel (flint + iron) lights
  fires, portals and TNT. A bed sleeps instantly through to dawn and
  anchors the respawn, but refuses the sleep with a hostile within 8
  blocks ("MONSTERS NEARBY") or with a solid block in either cell above it
  ("BED OBSTRUCTED"); there is no sleep animation. Monster spawn reads the candidate's own light in a
  24–128 ring with packs of four (caves breed hostiles at noon,
  lamplight shelters at midnight); spiders are neutral by day and never
  burn, slimes breed in swamp dark and split, pigmen forgive after 30 s,
  and contact damage follows the era table. Redstone carries levels 0–15
  with attenuation, inverts, delays 1–4 clicks on the repeater, feels
  plates (wood hears drops too) and sings the note block on the edge;
  doors open and shut on power (wire opens both, hand only wood),
  pistons push up to 12 blocks in a line with sticky pull-back of one
  block (an immovable in the line refuses the push), dispensers fire on the
  rising edge, and detector rails read hulls live; there is no torch
  burnout. Fire runs a bounded registry pass in `src/game/world_sim.c`
  (12 flame visits per batch, a flame acts about every 2 s, era burn rates
  per material; numbers in `docs/MECHANICS_PASS.md`), not the era's
  per-chunk tick; netherrack burns forever, rain beats fire down, lightning strikes in
  storms, and snow accumulates and skins water with ice. Lava, fire,
  cactus and suffocation burn the body; water can be swum upward and
  ladders climbed; sneak (L+down) crawls at 1.3 and refuses edges.
  Minecarts run flat rails (powered track boosts, detector reads) and
  boats sail water and shatter on fast walls; both board with Select.
* There is **no multiplayer**, and the entities are the fixed-pool item drops
  plus a fixed pool of 24 mobs. Twelve kinds exist: pig, sheep, cow and chicken
  by day, zombie, skeleton, creeper and spider by night (day-burners despawn at
  dawn; spiders go neutral instead), slimes in swamp dark, pigmen and ghasts
  in the Nether. A hurt pigman turns its pack
  within 16 blocks and forgives after 30 s; ghasts burst deflectable
  fireballs. Cows give leather and milk (a bucket in hand plus a press), chickens
  lay and can be made to throw an egg, spiders climb and leap, skeletons shoot
  arrows from the same fixed arrow pool the player's bow uses, and a creeper
   that closes to 3 blocks lights a 1.5 s fuse, follows while lit and defuses
   past 7 blocks or half a second blind. A hurt animal panics
   (`MOB_AI_FLEE`) in zigzags rather than standing in its hurt state, and
   its kin within 8 blocks bolt with it. Each kind has its own temperament
   (walk pace, pause rhythm, turn speed), calm bodies turn their heads to a
   player within 6 blocks, pigs/cows/sheep graze, chickens glide down
   unhurt, slimes travel only by hopping, and every body flashes red when
   hit. Sheep carry a natural fleece (white, greys, black, brown, rarely
   pink — visual only: the item pool has one wool) and shears take 1-3
   wool; a sheared sheep regrows by grazing a grass block into dirt. No
   breeding, no taming and no baby animals. A struck survivor
   staggers 0.45 blocks along the blow and hops when grounded; the dead do
   not move, so loot lands on the body. Contact damage follows the era table
   (zombie 3, spider 2, pigman 6, big slime 3) and is
   routed through the same respawn path as falls. Mob movement
   resolves collisions per axis, so a body blocked diagonally slides along the
   free axis instead of stopping dead, and its clearance reads the same partial
   shape boxes the player collides against: a slab is a half-block step, stairs
   are two half steps, a fence blocks only its post and a torch blocks nothing
   (`tests/test_mob_shapes.c`, `tests/test_game.c`). Mobs are low-poly 3D
   models, and mob-vs-world occlusion is ray sampling, not a per-pixel depth
   buffer: five rays vote (feet/mid/head plus one per shoulder) and any clear
   sample draws the whole mob, so a mob half behind a wall still draws whole.
   Audio is
   **on by default** (settings v7): the driver configures `/dev/dsp` through
   the OSS ioctls (format, channels, rate — any rate the device answers is
   honoured by a 16.16 resampling step), mixes up to 8 voices of
   deterministic harmonic-plus-noise bakes (34 events; footsteps and digging
   are noise-led per material, ten are mob voices: oink, moo, baa, cluck,
   groan, rattle, chitter, wail, grunt, squish; and eating, drinking, a chest
   lid   and a door have their own voices instead of borrowing `place`; the bakes
   take about 120 KiB of `.bss`) and keeps ~100 ms queued,
   pumped once per frame. Device playback itself is still NOT VERIFIED on an
   RG Nano. Events (break, place, step, hurt, craft, pickup) are centralised and
   cost ~1 ns while off (docs/SYSTEM_COST_REPORT.md). On a 240x240 screen the
   only feedback for
   break and place used to be the pixels, and
   the refusal toasts exist precisely because "nothing happened" is invisible.
   Those toasts are now drawn by the panels as well as by the world HUD — a
   refusal raised from inside the inventory, the craft pane or the furnace takes
   the panel's own hint line, because before that it expired under a panel that
   covered the only place it could appear. Holding mine on hardness also ticks
   the material's dig voice every fourth flake; water crossings splash once per
   edge; rain patters and thunder rumbles on attenuated voices, and each
   mob calls in its own voice on its kind's rhythm (creepers stay silent),
   cries in it when hurt or killed (with a grey puff) — heard only within
   24 blocks.
* **Health is drawn; food heals instead of filling a bar.** The strip above
  the hotbar carries ten hearts (`draw_heart`/`draw_health`) reflecting
  `game->health`, with half hearts for odd values. A submerged head adds ten
  air bubbles draining with `air_timer`, and worn armor adds four gold pips
  above the hearts — both rows exist only in their state, so bare-body
  captures are unchanged. Beta 1.7.3 has no hunger:
  eating an apple (oak leaves; the inventory pane eats one with `Y`)
  restores `APPLE_HEAL` health directly; bread (`BREAD_HEAL`), raw and cooked
  pork, stew (bowl back), cake by the slice and golden apple work the same
  way, smallest heal first. There is no hunger bar, no saturation,
  no stamina and no thirst, and `game->food` is kept in the save only for
  compatibility.
* **Weather is 3D.** Rain and snow are world-space particles projected through
  the camera basis (`draw_precip`), so looking up or down moves them and near
  drops are larger than far ones; a per-column top check keeps caves, houses
  and overhangs dry. The earlier version was a screen-space filter that
  ignored the camera. About a third of rain spells are thunderstorms: only
  those strike, every 6-21 s somewhere within 24 blocks, each strike
  flashing the sky and land toward daylight for 0.3 s with the rumble rolled
  from its bearing, and setting a flammable top alight on Normal/Hard.
  Lightning never hurts the player or mobs. Snow accumulates layers and
  skins water with ice in the cold; ice never melts.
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
  device benchmark. Shifts cost one column (40 sections) in every direction
  since the slide-order fix; the window centres on the player chunk (never a
  movement lead), so the body footprint is always resident and the hold gate
  cannot wedge against an evicted tail column. The hold covers the whole 2x2
  body footprint (current and lead corners), not just the centre ahead, and
  riding holds the same way: a cart or boat waits at an unready border instead
  of driving into it (a fast boat used to shatter on the phantom wall). While
  terrain a move needs is unready the player can neither fall through it nor
  be billed for it:
  unloaded cells block like bedrock but never suffocate (suffocation needs a
  resident solid cell). Fall damage stays the era's `ceil(fall - 3)`.
  Contract, Beta 1.7.3 comparison and host timings:
  `docs/CHUNK_STREAMING_AUDIT.md`. No RG Nano frame/RAM number exists.
* **Saves compact the live item drops first.** `item_count` is a high-water
  mark, so dead slots can sit below live ones after pickups or merges; the
  manifest now carries the live entries (order preserved, tail zeroed) with
  the live count, because the loader rightly requires every entry below the
  count to be alive. Without this, any save taken with a dead slot below a
  live drop refused to load at all.
* **A definitive streaming failure parks the column instead of wedging the
  window.** Generation refusals park at once (deterministic inputs); corrupt
  or I/O section faults get three bounded retries in the same buffers and
  then park with the cause latched (`WORLD_STREAM_GENERATE/READ/WRITE`).
  Healthy columns keep streaming, the window completes with holes (still
  gate-held, never air), and the HUD shows `LOAD FAILED` once per completion
  instead of the plain `LOADING` hold. Recovery is walk-away (a recycled slot
  restarts clean), explicit `world_clear_error` (resumes from the partial
  data), or fixing the media and returning — never an endless silent retry,
  never an arbitrary teleport. A parked dirty column keeps its RAM edits and
  makes the save fail honestly instead of discarding them. Proof:
  `tests/test_stream_recovery.c` (6/6, including a truly corrupted
  `r.0.1.mnr` end to end). Device-side fault rates: NOT VERIFIED.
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
 * **The Nether exists and is linked: obsidian frames light with flint and steel, standing inside crosses at 8:1 after 4 s, and the far side reuses a recorded twin (or adopts a standing frame within 16 before building new).** Generation is its own lineage (bedrock shell, lava lakes, soul sand, glowstone, fortress ruins in one chunk in eight, version 110) sharing the region files by seed+version stamp; Ghasts fly and burst fireballs (0-2 sulphur plus 0-1 tear, edible for 6), Zombie Pigmen stay neutral until struck (then the pack within 16 turns) and a calm one trades one held gold ingot for Nether goods (never gold; the angry do not trade). Limits that remain: 16 portal links, no tear uses beyond eating, and fortress ruins no bigger than bridge plus court. Proof: `tests/test_nether.c`.


* **MineNano Auto Debug Version is a host-validated diagnostic build, not a
  device-validated one.** The separate OPK
  (`dist/minenano-autodebug.opk`, launcher entry `MineNano Auto Debug
  Version`) compiles, packages and verifies, and its battery runs green on the
  host (`tests/test_autodebug.c`, headless and `--render`). Everything the
  battery measures there is host evidence: the RG Nano has never launched it.
  NOT VERIFIED on hardware: OPK launch from the OpenDingux menu, the full
  battery running to `REPORT.txt` on the device, physical FPS/RSS, PNG capture
  inside the real framebuffer path, writes to the SD card, thermals/battery,
  and the automatic self-termination. The report the device writes marks those
  lines `NOT VERIFIED` itself; nothing in the pipeline upgrades them. Proof and
  scope: `docs/AUTO_DEBUG_VERSION.md` §11, extraction steps:
  `docs/AUTO_DEBUG_RUNBOOK.md`.
* **The diagnostic build has its own isolation guarantee, proven on the host
  only.** It refuses any save directory that is not explicitly re-pointed at
  its sandbox (`MINENANO_SAVE_DIR` is set by the build itself to
  `<run>/sandbox`), it creates the world fresh per run, and the host test
  plants a decoy "normal" save directory and asserts it is byte-identical
  after the whole battery (hashes of `world.dat` and `r.0.0.mnr` compared
  before/after). The same guarantee on the RG Nano — that launching the
  auto-debug OPK can never touch the normal game's `world.dat` — follows from
  the same code path but has not been observed on the device.
* **The autopilot drives the game through the public game API, not through
  simulated key events.** That is deliberate (it exercises real movement,
  collision, streaming, persistence and rendering instead of a key injector),
  but it means the physical buttons, the input mapper and the event path are
  *not* covered by the battery. Device input remains covered by
  `tests/test_input_events.c` on host and by manual play on hardware.
* **Screenshots are point-in-time, not per frame.** The collector writes PNGs
  only at scenario milestones, at error boundaries and up to a small capped
  set of abnormal frames, because per-frame capture on 64 MB of RAM would
  spend memory and SD bandwidth for no diagnostic gain. A failure that leaves
  no capture behind can therefore only be reconstructed from the CSVs and the
  event log.
