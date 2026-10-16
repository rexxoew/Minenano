# Testing

## Running the suite: fast by default, deep on demand, audits on request

`tests/run.ps1` has three tiers. The default is the gate you run after every
change; `-Deep` adds the expensive correctness gates; `-Audit` adds the
report-only instruments. `tests/run.sh` is the same suite on Linux, with the same three tiers
(`DEEP=1` for the expensive gates, `AUDIT=1` for the report
instruments); CI runs the fast default on PR and `DEEP=1` on schedule.

| | what it runs | measured |
|---|---|---|
| `run.ps1` | the correctness tests: game logic, world/cache/streaming, the chunk-crossing contract (`test_chunk_crossing`: ±X/±Z/diagonal walks, falling, precipice, unready hold, generation failure, return trip, edit persistence, borders, suffocation rule, boat/cart hold), stream failure recovery (`test_stream_recovery`: transient heal, persistent isolation, dead generator, write-fail/clear, evict-and-return, corrupted-region end to end), region store, worldgen derivation, collision, sky, lighting, cave lighting, shapes, crafting, recipe catalog, hotbar, the inventory/hotbar/crafting flow script (`test_inventory_flow`), plant targeting, renderer smoke, the mob-visibility render check, the shade gate, the streaming-black canary (400 frames/leg), the substep-streaming decision gate, the input and menu integration tests, and the Python atlas checks | **~60 s** warm, ~95 s after a full rebuild (12-core host) |
| `run.ps1 -Deep` | everything above **plus** the world-building correctness gates (`test_game`, `test_craft_recipe`, `test_lod2_save`, `test_worldgen`, `test_streaming_order`, `test_lod_temporal`, `test_lod2`, the LOD1 streaming/invalidation/worldgen contracts, the 54-seed worldgen integrity sweep, the floating-structure census, `sky_probe`, the full streaming-black A/B route (1.300 frames/leg), the reach census, the scripted playtest, and the autonomous diagnostic battery `test_autodebug` in both of its variants) | **~4-5 min** (was ~10) |
| `run.ps1 -Audit` | the report instruments, which measure and print but gate nothing: the LOD2 prototype benchmark and image/safety classification, the BETA173 lighting/fog/fog-distance reports, the system-cost report for mobs/drops/UI/audio, and a host smoke of the post-audit device-validation harness (`tests/device_hardening.c`; the device run itself is in `docs/POST_AUDIT_HARDENING.md`). LOD2 is default-OFF in shipping, and together these are the single largest cost in the tree (the LOD2 benchmark alone is ~8 min). | ~25 min |

**Every tier runs in parallel.** `run.ps1` declares every test first (`Add-Test`), then compiles the shared objects, the archives and the test binaries in parallel (a binary newer than its sources, its archive, every header and the script is reused), and runs the tests up to 8 at once, each in `build/tests/par/<name>` with its own freshly emptied `MINENANO_SAVE_DIR`. Runs start longest-first from the durations the previous run recorded in `build/tests/timings.json`, so the makespan is the longest single test (`slice_equiv` in the fast tier, `lod1_reach_census` / `test_autodebug_render` in the deep one). `mob3d_bench` and `test_calib` gate on wall-clock time, so they are declared `-Serial` and run alone after the pool. Passing output is one `[ok] name seconds last-line` row per test; a failure prints the tail of its logs. `-Jobs N` caps concurrency. Measured on 2026-10-16 (12 cores): fast 355 s -> 60 s, deep ~580 s -> 233-293 s (233 s once timings.json has ordered it). `tests/run.sh` (CI, Linux) is still the sequential mirror.

**History: the Deep tier ran its independent tests in parallel first.** The heavy tests are
single-threaded and CPU-bound, so `Add-DeepTest` queues them and
`Invoke-DeepTests` runs up to six at once, each in its own working directory
with a private `MINENANO_SAVE_DIR` (region files are keyed by seed and would
otherwise shadow each other). This is why the Deep tier is minutes rather than
tens of minutes: the makespan is the longest single gate (`test_lod2`, the LOD2
determinism/streaming contract), not the sum of all of them.

**The floating-structure census fills its scan box from whole 16^3 sections**
rather than one `worldgen_block_at` oracle call per cell. The two produce
identical bytes (the agreement is pinned by `test_worldgen_integrity`), and the
section path shares the per-chunk biome/feature work: **309 s → 19 s** over the
100 seeds, with the same category counts. The playtest pins its seed with
`MINENANO_SEED` so the scripted session is reproducible instead of
time-seeded.

The report instruments are not what a change is gated on. Those stream dozens
of generated worlds, render hundreds of 240x240 frames, and write capture files
for inspection; running them on every edit is what made the suite take
twenty-five minutes.

**Two things had to change to get there, both measured.**

*The suite recompiled the same sources 31 times.* Every test block passed the
full source list to `zig cc`, so in one run `game.c` was compiled 19 times,
`worldgen.c` 22 times and `voxel_renderer.c` 10 times — about 200
translation-unit compiles where 14 would do. The eleven shared sources are now
compiled once into `build/tests/libminenano.a` (and `libminenano_testing.a` for
the blocks that define `MINENANO_TESTING`; only `sky.c` and `voxel_renderer.c`
read it), and every test links the one it needs. Objects are reused when they
are newer than their source, so editing one file rebuilds one object and
relinks. Measured: the archives cost 8.7 s cold and 0.2 s warm, against the
~5 minutes of redundant compilation they replace.

*Two tests were 138 of the 183 seconds of test execution.* `test_craft_recipe`
calls `new_game()` 14 times and `test_game` 30 times, and each call runs
`game_new_world()` plus a full 5x5 window drain — about 1.7 s (craft) to 6.3 s
per call, because the real generator is streamed every time. `tests/test_world.c`
runs a whole world in 0.8 s because it installs a cheap deterministic generator
through `WorldConfig.generate_section` instead. Giving those two tests the same
treatment is the next win, and it is why they sit in the deep tier for now: they
are correctness tests, not instruments, and they belong in the fast gate once
their world setup stops costing seconds per call.

The suite prints its own total and the archive step's time, so "which step is
slow" is answerable from its output rather than by bisecting it.

## Automated game-logic suite

`tests/test_game.c` runs on the host (`./tests/run.ps1` on Windows,
`./tests/run.sh` on Linux). It builds the world on a **deterministic flat arena**
and an explicit seed so collisions can be asserted exactly, and covers:

1. **Spawn and world sanity** — spawn is dry, supported and not inside a tree;
   the streaming window loads and frees cleanly.
2. **Generated ingredients** — the seed's loaded window contains water, sand,
   grass, stone, wood, leaves and coal in expected quantities, with bedrock at
   y=0.
3. **Section determinism** — regenerating a section (including after generating
   another chunk) is byte-identical; an unsupported generator version writes
   nothing.
4. **Movement** — forward travel, strafing, sprint being faster than walking, and
   a jump returning to the ground.
5. **Camera** — look input changes yaw and pitch, and `invert_x` reverses it.
6. **Pause menu** — opening, cursor navigation, the `Y` invert shortcut, resume,
   render-size / FPS / sensitivity cycling, and `NEW WORLD` requiring two
   confirmations before regenerating.
7. **Inventory and hotbar** — the overlay opens and closes, D-pad selects blocks
   with stock, and the cycle reaches **every** hotbar block (the sand regression)
   and returns to its starting slot.
8. **Mining, placing and crafting** — breaking, held-repeat mining, placement
   consuming inventory, 2x2 quick recipes, contextual 3x3 recipes for furnace,
   construction blocks and pickaxes, stone requiring a wooden pickaxe for
   cobblestone, and tiered drops.
9. **Furnace** — contextual open/close and slot transfers, iron/gold smelting,
   fuel timing for coal/planks/logs/sticks, output handling, burning block state
   and sparse entity removal.
10. **Six collision scenarios** — passage under tree canopy, a one-block ceiling
   blocking movement, a jump clamped by a low ceiling, walking under a cave
   overhang, climbing a one-block step, a two-block wall blocking movement, and
   non-solid water with swimming.
11. **MNR2 round trip** — a block and its metadata edited at the 255/256
    chunk/region border survive save, window unload and reload, along with
    player state, drops and day phase. A failed write keeps the column resident
    and `DIRTY`.
12. **Legacy save policy** — a v12 `minenano-save.dat` marker is left
    byte-for-byte intact and is never parsed; only a missing `world.dat` creates
    a new world, and the legacy file is never removed.
13. **World clock** — a new world starts at sunrise; time advances in play and
    inventory, wraps after a full cycle, and freezes while paused.
14. **Sky layer** — checks the four phase palettes, sun/moon directions and
    visibility, six-face lighting, night stars, deterministic seed variation in
    clouds, cloud distance cutoff, and sky sampling.
15. **Voxel renderer smoke** — loads the atlas, renders a deterministic 240×240
    frame twice, and checks that the result is non-empty and not nearly uniform.
    This catches basic renderer/atlas regressions; it does not replace visual QA.
16. **Settings persistence** — saved, reloaded, and preserved across a new world.
17. **Hotbar exclusions** — air, water and bedrock are never selectable build
    blocks.
18. **RG Nano input mapper** — fkgpiod letter keys and BTN aliases map to the
   expected movement/menu actions; L+A jumps; Select crafts on release and
   firmware chords suppress the game action.
19. **RG Nano evdev processing** — multiple input devices, shared held keys,
   autorepeat edges, both Select aliases, shoulder chord recognition,
   disconnect state, and `SYN_DROPPED` recovery/retry with stale-edge clearing
   through a host-testable event layer.
   The Linux `ioctl` itself and physical hardware are not simulated.
20. **Menu/inventory controls integration** — physical BTN events pass through
   the event aggregator and key mapper into `game_update`; Start opens the menu,
   D-pad moves the cursor, A confirms, L+Y opens the inventory, D-pad changes
   its selection to the next stocked block, and B closes it. The suite also
   checks the only-stocked-block case and confirms L+Y while paused does not
   toggle Y's unmodified aim-inversion shortcut.
21. **Spawn/pose recovery** — a valid saved pose is preserved; a save with a
   solid block through the player's body loads at a clear, supported position
   without losing seed, blocks, inventory or time.
22. **Break particles** — a successful break emits fragments with the block's
   id; a rejected break (under-tier ore, or a furnace refused for a full
   inventory) emits none; the pool never exceeds 16 and ages stop while paused.
23. **Biome tint** — grass rendered in a plains column and a taiga column
   produces different frames, while stone produces identical frames in both.
24. **Immediate movement after spawn** — a freshly created world must let the
   player displace the body in at least one cardinal direction and gain height
   on a grounded jump. This is the regression guard for the legacy 48-block
   ceiling that used to reject every pose above y≈46 and freeze all movement.
25. **Creative mode** — a stone block breaks in a single frame with no pickaxe
   (survival needs real time for the same block), placement succeeds with an
   empty stack and does not consume it (survival refuses), and damage is
   ignored in creative but applied in survival.
26. **Startup menu** — navigation wraps, Continue without a save reports
   `NO WORLD` and keeps the menu open, the Game Mode row toggles the mode used
   by the next world, New World creates a world with that mode and closes the
   menu **without draining it** (the window streams through `game_load_progress`
   and the spawn is chosen when the terrain lands), the settings page toggles
   the first settings entry and B returns to the main list, and Quit requests
   exit.
27. **Game mode persistence** — a creative world reloads as creative, and a
   manifest written without the appended mode byte still loads as survival.
28. **LOD1 post-fog cap** — twelve shared camera scenes render twice (cap off
   and on) and must match pixel for pixel; the cap must remove LOD1 cells in
   every terrain scene while leaving `lod1_fog_steps_down` at 0, and in the
   sky/climbing scenes it must stop nothing, move no cell, and actually reach
   the fog with climbing rays (an exempt pool of zero would prove nothing).
29. **A swing against a dig** — a living body within reach and in open air takes
   the press (its health drops, the block it stands in front of is untouched,
   and holding the button to the kill returns the press to digging), while the
   same body behind one block of dirt is never touched and the dirt is what
   leaves the world.
30. **Mob visibility and overlap** — `tests/test_mob_render.c` renders the real
   240x240 frame with and without the mob and counts the billboard's flat
   colours, so the world and the HUD subtract out: open ground and a roofed
   pocket show the body; a step edge that stops the feet ray but not the head
   ray still shows it; a full wall and a burial show nothing; and two mobs on
   one screen column resolve by depth (the nearer owns the shared pixel, the
   frame is identical with their pool indices swapped). The obscured cases
   also assert the two rays the renderer uses, so the pixel verdict and the
   rule behind it are pinned together.
31. **Every craftable tool has an icon** — `voxel_renderer_tool_icon_has_ink`
   walks the whole tool vocabulary and every `RECIPE_TOOL` recipe (6 kinds, 21
   recipes) and requires sprite-or-glyph ink, so no recipe result can fall back
   to a bare name. The atlas half of the contract (the sprite cells exist) is
   the texture-atlas check's job.
32. **Partial pickup and pool overflow** — the drop pool stores what fits and
   shrinks the entity to the leftover (3 of a 10-drop, with the total conserved
   across pool and world and the rest landing when room frees), and a full
   36-slot pool refuses nothing it already holds and hands back everything it
   cannot take. The throw-away path drops one unit of the selected stack and
   leaves the pane open.
33. **Mob movement against partial shapes** — `tests/test_mob_shapes.c` drives
   the real `mobs_update` loop over a synthetic world whose clearance test is
   the real shape table, and requires: a body blocked diagonally slides along
   the free axis (a four-tall wall pins x while z still advances), a full-block
   step is climbed by one, a bottom slab by half and a top slab by one, stairs
   by two half steps, an inside corner is entered and never penetrated, a
   one-block corridor is traversable by both body widths, a step-up that would
   not fit under a low ceiling is refused, a body is stopped outside a passage
   it cannot fit in, a fence supports only its post (the open cell corner falls
   through) and a torch supports nothing. `tests/test_game.c` repeats the
   decisive cases through the live wiring (`game_mob_box_free`): a dropped body
   rests on a slab at `y+0.5`, on stone at `y+1`, on a torch's ground at `y`,
   and a walking body slides along a wall built in the real window.

## Dedicated suites

`tests/run.ps1` and `tests/run.sh` also build and run three focused binaries:

- `tests/test_world.c` — coordinate/region math at 0/15/16/255/256/863; a 5x5
  request fills exactly 25 columns; one `world_stream_step` advances at most one
  16^3 section; unloaded and outside reads are distinct from air; a failed write
  keeps the column dirty and resident; and a window shift that would evict a
  dirty column is deferred until the flush makes it durable.
- `tests/test_region_store.c` — column round-trip (uniform, RLE and raw-fallback
  patterns), higher-sequence index selection, fallback to the older slot when
  the newer is corrupt, section corruption returning an error rather than air,
  furnace payloads and compaction.
- `tests/test_worldgen.c` — section determinism, unsupported-version safety,
  bedrock floor, height budget 1–121 with peaks and valleys, caves below the
  surface, section-vs-oracle parity across chunk and region borders, four biomes
  over wide contiguous regions, distinct tint tables, and structure candidates
  that are sorted, unique and independent of query order.
- `tests/test_texture_atlas.py` — the ten crack masks are transparent off the
  fissures and their coverage grows monotonically.
- `tests/test_lod.c` — LOD1 derivation determinism, seed sensitivity,
  unsupported-version and out-of-bounds safety, the structural "below is solid,
  above is air" cases, that the LOD never invents a block the detailed
  generator lacks, that the cache reaches 96 blocks past a 40-block window and
  drops back to `LOD1_UNKNOWN` outside itself — and the invariant the distant
  occupancy skip rests on: every section reported empty really contains nothing
  but air, and `lod1_probe` never disagrees with `lod1_cell`.
- `tests/test_input_tap_hold.c` — the L tap/hold machine end to end through the
  real event parser and mapper: a quick tap places exactly once and never opens
  the modifier; a press and release inside one frame is still a tap; holding
  past the threshold is the modifier and never a tap; the 120/160/200 ms
  thresholds each flip exactly where they say; every documented chord reaches
  its modified action with no placement leaking through; chords decide in
  either order and once decided stay decided until L is released; two taps are
  two placements; 40 spam taps are 40 placements; and a `SELECT`+`L` system
  chord suppresses the tap entirely.
- `tests/playtest_session.c` — the scripted player: five scenarios (cold start,
  relaunch, survival, creative build, crafting table) driven only by button
  events through the real input layer, with a PPM capture at every checkpoint
  and a defect count as its exit code. It is the only check that fails when the
  *player's* path breaks rather than a function's contract. See
  [PLAYTEST_SESSION.md](PLAYTEST_SESSION.md) for what each flow covers, the
  defects it found and the numbers it records.
- `tests/test_controls_integration.c` — menu, inventory and pause behaviour
  driven through the real input layer, plus an end-to-end placement: a tap
  places a block in the world and a hold does not.
- `tests/test_renderer.c` — the 240x240 voxel-renderer smoke, plus the LOD
  probes that prove the detailed→LOD1 handoff: inside the 5x5 window the
  cast must equal a LOD-disabled cast cell by cell (G1); sweeping the whole
  frame across LOD off/on finds no gap, no duplicated surface and no
  `LOD1_UNKNOWN` shown as air, with "left the finite world" separated from
  "no data" by the reported exit cell (G2); the handoff landing cell is
  continuous across the border (G6); a probe deliberately aimed outside the
  window must return haze, never sky (G5, 4,760 rays from mid-air, zero
  misses); and 9,800 rays fired from a section corner (camera exactly on the
  x/z section faces) must return the same hit, block, distance and cell with
  the empty-section skip on and off, with zero ray-budget burns — the
  regression for the stall where the skip's exit `t` was measured from the
  camera origin and cycled between two cells forever. Seven views are then
  rendered with the *distant* occupancy skip on and off and must hash
  identically, the same guard one level up.
- `tests/lod_post_fog_cap.c` — the adopted LOD1 post-fog cap, A/B over the
  twelve scenes of `tests/preview_scenes.c` under the shipping preset (240
  steps, fog 96): any differing pixel fails, the terrain scenes must show the
  cap firing with cells removed and no surviving level/descending post-fog
  step, and the exempt scenes must show zero stops, identical cell counts and
  a non-empty climbing pool. `tests/post-fog-cap.ps1` produces the same A/B as
  PPM/PNG pairs plus `build/postfog/summary.csv`.
- `tests/test_worldgen_integrity.c` — the contracts the phase asks for and the
  existing pair do not state. Coordinate math including negatives (864 accepted,
  160 rejected, every round-trip exact); **the oracle against the shipping
  generator**, every block of every section of eight chunks (262 144 cells, 0
  disagreements); generation order (the same chunk after its neighbours in
  **five different orders**, all hashing to one value) plus idempotence;
  regeneration from negative chunks refused; seam steps against interior steps
  (boundary max 17 ≤ interior max 20, region 7) and 2 048 blocks either side of
  x=431/432 against the oracle; unload/reload byte equality after proving the
  column was evicted; a **floating-material detector** for both the detail
  blocks (solid with air below and no lateral neighbour) and the distant cells
  (non-air with all six neighbours air), reporting seed, coordinate, material,
  the column's surface height and whether the block is above it; and 54 stress
  seeds. The above-surface count and the detached-cell count must both be zero,
  which is what makes "material hanging in the air" a regression rather than a
  report. See `docs/WORLDGEN_INTEGRITY.md`.
- `tests/sky_probe.c` — the sky-integrity matrix. 103 views (5 yaw × 7 pitch,
  three presets, the distant level on and off, five camera sites: ground, 40
  blocks up, feet height, and the last column of the finite world) rendered
  through the real `voxel_renderer_draw`, then read back and measured against
  the renderer's own per-pixel provenance. It asserts that no pixel is left
  unwritten (sentinel fill, with the cosmetic overlays off **and** on), that no
  pixel's provenance disagrees with a re-cast of the same ray, that a haze pixel
  above the horizon matches the sky its ray would have shown (tolerance 16 of
  765, L1 RGB), that no row above the horizon is one flat colour where the sky
  is not, and that no FAR ray ends on its step budget. The flat-row rule is
  computed from the framebuffer alone so it cannot be satisfied by a matching
  error on both sides. With an output directory it writes each horizon view as
  PPM twice — what is drawn, and the same frame under the pre-fix fill — which
  is where the evidence images in `docs/images/minenano-sky-cut-*.png` come
  from. See `docs/SKY_INTEGRITY.md`.
- `tests/streaming_black_ab.c` — the transient black-region gate. One fixed
  seed-`0x51ed2701` sprint route (four legs of 1.300 frames, 120×120) runs
  twice, scheduler OFF and ON, and neither arm may render a single exact-black
  pixel. It is the permanent guard for the LOD1 cutout-alpha fix: this route's
  frame 272 reproduced the artifact before it, and the binary exits 1 if any
  frame goes black, failing the suite. Captures (before/after ring, the magenta
  `BLOCK_UNLOADED` marker and the no-void-darkening variant) and per-pixel
  detail land under `build/tests/streaming-black-ab` for inspection. See
  `docs/SD_STREAMING_BLACK_ROOT_CAUSE.md`.
- `tests/substep_stream_ab.c` — the substep-streaming decision gate (§8 of
  `docs/UX_GAMEPLAY_REVIEW_APPLIED.md`). It runs the shipping policy (one
  streaming unit per simulation substep) and the refused alternative (one unit
  per frame) over the same world and the same walk at the device's measured
  67,04 ms frame cost, and exits 1 if either premise of the refusal stops
  holding: the alternative must not block the player less during the walk, and
  the shipping policy must make the window resident in strictly fewer frames.
  Both tiers run the full 3.000-frame walk (the whole A/B is ~4 s).
- **Debug hooks, test builds only.** `voxel_renderer_debug_cast` runs one ray
  outside the draw loop; `LodStats` counts `rays`, LOD0/LOD1 cells,
  `lod1_fog_steps`, `lod0_hit_pixels`/`lod1_hit_pixels`,
  `lod1_hit_max_blocks`, `miss_init/miss_world/miss_budget/miss_lod1` and the
  final budget cell, plus a host-only wall-clock split (`ns_cast`,
  `ns_cast_lod1`, `ns_shade`) measured in a separate counter-on pass;
  `voxel_renderer_trace_cast(n)` prints the next `n` DDA steps (t, cell,
  section, branch) with `!! STALLED` / `!! BACKWARDS` markers whenever `t`
  fails to advance; and `voxel_renderer_set_source_map` makes the next frame
  record, per pixel, which path produced it (`MISS` / `LOD0` / `LOD1` / `HAZE`
  / `WATER`), which is what turns "the near field looks the same" into a set
  comparison and a byte comparison. All of it sits behind `MINENANO_TESTING`,
  which `build.ps1`/`scripts/build.sh` never define; a string scan of the ARMv7
  binary confirms none of the names are present.

`tests/test_calib.c` covers the device instrument itself: every stage the
machine can run must report work and a positive cost per unit, a stage that
cannot run (no world, no atlas, no distant cache) must be reported as
**unavailable** rather than zeroed, the pure stages' unit counts must be exact
multiples of their fixed chunk size, and `nano_profile.txt` must carry every
measured key. The renderer does not link `calib.c` — the panel reads the struct
only — so the renderer suites stay free of it.

`tests/test_shapes.c` covers the block-shape geometry (it runs first, right
after the atlas check, and links nothing but `shapes.c`): every shape's boxes
must sit inside the cell with `lo < hi` on every axis, the default and
`BLOCK_DOUBLE_SLAB` must read as a full cube, `BLOCK_SLAB` must flip between the
lower and upper half through `SHAPE_META_SLAB_TOP`, stairs must return exactly
two boxes, a fence at least three, a door must stay a thin panel of the
documented thickness, a snow layer must grow monotonically with its metadata
layers, the passable table must list air, plants, fluids, rails, wires, ladders
and signs as non-solid, and an out-of-range id must degrade to a full cube
without crashing. It is a description module: nothing in the shipping path reads
it yet (see `docs/LIMITATIONS.md`).

Not part of the suite, but kept for reproducibility:

- `./run-performance-suite.sh` (and `.ps1`) — builds and runs
  `tests/automated_benchmark.c`: ten deterministic scenarios x five
  configurations, no player input, CSV plus a human summary, and optionally the
  calibrated model (`--model`) and an ARMv7 build for `qemu-arm` (`--device`).

- `tests/lod-benchmark.ps1` — the LOD A/B, the 2x2 switch matrix, the
  interleaved A/B that gives the trustworthy cost figure, the detailed-band
  equivalence report, and the occupancy-skip pixel comparison
  (`docs/LOD1_PERFORMANCE.md`).
- `scripts/height_profile.c` — prints the generator's surface height along a
  line, so a silhouette seen in a capture can be checked against real terrain
  instead of being blamed on the renderer (`docs/LOD1_DEBUG.md`).
- `tests/benchmark-device.md` §6-7 — the on-device measurement matrix (the
  `PERF OVERLAY` pause-menu row) and the physical L tap/hold checklist. **Not
  yet run on hardware.**

Run it with:

```powershell
./tests/run.ps1
```

## Release checks

The automated release script additionally checks that:

1. Zig produces a 32-bit ARM ELF executable.
2. `mksquashfs` produces a gzip-compressed SquashFS archive.
3. `unsquashfs` confirms gzip compression, reads, and extracts the OPK.
4. The executable, PAM P7 atlas, PNG icon and `.desktop` entry are present.
5. The desktop metadata ends with a blank line required by the FunKey SDK
   tutorial.

## Tools

- `./tests/render-preview.ps1` renders a host preview at the native 240x240
  resolution and converts it to PNG.
- `./tests/render-demo.ps1` renders the nine-block showcase scene.
- `./tests/profile-stages.ps1` breaks a frame into simulation, render and present
  at 240 and 160.
- `./tests/benchmark-renderer.ps1` measures the whole adaptive ladder
  (240 / 200 / 176 / 160) in dawn, day, dusk and night with a simulated
  240x240 framebuffer.
- `./tests/render-preview.ps1` accepts `-DayPhase` for deterministic sky
  captures; `-DayPhase` 0, 0.25, 0.5 and 0.75 represent midnight, sunrise,
  noon and sunset.
- `./tests/render-preview.ps1 -Overlay worldgen -OutputName minenano-worldgen`
  stands on the highest column of a fixed search box and looks across the
  terrain, giving a deterministic worldgen showcase at
  `build/minenano-worldgen.png`. Other overlays are `mining`, `crafting`,
  `furnace` and `inventory`. New captures go to `build/`, never over the
  committed screenshots in `docs/images/`.
- `./tests/render-preview.ps1 -RenderDist 2 -Lod 0 -OutputName lod-off` and
  the same with `-Lod 1 -OutputName lod-on` capture the **LOD A/B**: identical
  viewpoint, preset and budget, only the hierarchy toggled. The committed
  comparison is `build/lod-off.png` / `build/lod-on.png` plus the amplified
  difference `build/lod-ab-diff.png` (2.38% of pixels, all in the horizon
  band).
- `tests/benchmark-device.md` documents cross-compiling
  `benchmark_renderer` and `profile_stages` (with real `/dev/fb0` present) for
  the RG Nano and the exact commands to run them on the device. Not yet run on
  hardware.
- `./run-performance-suite.ps1` (and `.sh`) runs the render benchmark plus
  the traversal corpus: `tests/traverse_bench.c` walks boot, ±X/±Z/diagonal/
  strafe, revisit, pressure, entities, inventory, combined, soak and storage
  over the real loop with per-frame distributions, scheduler telemetry and
  per-frame safety invariants. CSV to stdout (`build/traverse-<mode>.csv`),
  JSON summary (`--json`), optional per-frame trace (`--per-frame`).
  `scripts/compare_bench.py <baseline> <candidate>` judges with
  PASS/WARNING/REGRESSION/FAIL/NOT VERIFIED/INCONCLUSIVE verdicts and
  absolute floors against host jitter; `--baseline` wires it into the run.
  Numbers and method: `docs/PERF_BASELINE.md`. Host only — never device FPS.
- The in-game PERF OVERLAY adds `P95` (128-frame ring, `--` until full) and a
  `LD pending AGE / F failed + cause` streaming line beside FPS/MS, RAM,
  STALL and IO: the panel a device session is measured with.

## Status

On 2026-09-24, `tests/run.ps1` passed the full host suite: game logic, world
cache/streaming, region store, worldgen, collision, sky, deterministic
voxel-renderer smoke (including the biome-tint scene), the Python atlas
crack-mask checks, normalized-key mapping, host-testable evdev events, and the
menu/inventory integration suite. `zig cc -Wall -Wextra` compiles the game,
world, region-store, worldgen and renderer sources with **no warnings**.

The ARMv7 static build and `dist/minenano.opk` were produced and the SHA-256 in
`dist/SHA256SUMS.txt` matches the package. The ELF is 32-bit little-endian ARM
(`e_machine` 40) with no dynamic interpreter.

No RG Nano or emulator is available in this workspace, so nothing on this page is
a device run. Device boot, framebuffer rendering and menu input are no longer
open questions — the handheld produced two `nano_profile.txt` files from its own
CALIBRATE screen while that entry still existed in the pause menu — and FPS and
peak RAM are measured there (`docs/NANO_PERFORMANCE_PROFILE.md` §2,
`docs/NANO_MEMORY.md` §5). The CALIBRATE menu entry has since been removed on
request; `src/game/calib.c`, the renderer stages and `tests/test_calib.c` remain
and still run in this suite, so the instrument can be reattached to any debug
build without re-deriving it. **`CALIBRATE` is not a game feature**: there is no
calibration screen, button, enum or `Game` field in the shipping build, and
`src/game/calib.c` is excluded from the ARM sources in `build.ps1` /
`scripts/build.sh` precisely because nothing in the game calls it. The only
device instrument the shipping game exposes is `START` → `PERF OVERLAY`.
microSD save latency, region compaction and the
7x7 cache remain NOT RUN / NOT MEASURED. A successful host suite and a valid OPK
are not device validation.

## The autonomous diagnostic battery (`test_autodebug`)

`tests/test_autodebug.c` is the host gate for **MineNano Auto Debug Version**:
it runs the whole battery against the real world, streaming, persistence and
renderer, and then validates every artifact the battery claims to have produced.
It is the only test that exercises the diagnostic build, and it lives in the
**Deep** tier because it needs a second build of the engine
(`-DMINENANO_AUTO_DEBUG`) and the `--render` variant costs a few minutes in the
raycaster.

```bash
# one-off, quick loop (build once, then run as often as needed)
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra \
  -DMINENANO_TESTING -DMINENANO_AUTO_DEBUG \
  -I include -I src/game -I src/renderer -I src/platform/rg_nano \
  tests/test_autodebug.c src/game/autodebug.c src/game/game.c src/game/save.c \
  src/game/world.c src/game/region_store.c src/game/worldgen.c src/game/lod.c \
  src/game/lod2.c src/game/shapes.c src/game/mobs.c src/game/farming.c \
  src/game/world_sim.c src/renderer/sky.c src/renderer/mob_model.c \
  src/renderer/voxel_renderer.c -lm -o build/tests/test_autodebug.exe

build/tests/test_autodebug.exe                                   # headless, ~8 s
build/tests/test_autodebug.exe --render assets/minenano-atlas.ppm # ~3 min
```

What each variant proves:

* **headless** — the battery reaches a terminal state inside its frame cap; the
  scenario table is complete; `REPORT.txt`/`SUMMARY.txt`/`summary.json`/
  `environment.json`/the six CSVs/`progress.txt`/`MANIFEST.txt` exist and carry
  the fields the report promises; the isolated world really was created and
  persisted (`world.dat` + at least one `r.*.mnr` inside the sandbox); and the
  **decoy save directory the test planted is byte-identical afterwards** (hashes
  of `world.dat` and `r.0.0.mnr` compared before and after), which is the
  machine-checked form of "the diagnostic build never reads or writes normal
  saves".
* **`--render`** — everything above, plus the capture path: at least three PNGs,
  the on-disk count matching what the report claims, the manifest listing them,
  and **every PNG opened and validated** (signature, chunk CRCs, zlib wrapper,
  stored-deflate block walk, adler32 over the scanlines, exact 240×240 scanline
  count, filter bytes, not a blank frame) plus the check that the captures differ
  from one another.

What it deliberately does **not** prove: anything about the RG Nano. Frame
times, RSS, streaming holds and the screenshots here are host numbers; the
report marks the device-only items `NOT VERIFIED`. See
[docs/AUTO_DEBUG_VERSION.md](AUTO_DEBUG_VERSION.md) §11 and
[docs/LIMITATIONS.md](LIMITATIONS.md).

The artifacts of a suite run land in
`build/tests/par/test_autodebug/autodebug-artifacts` and
`build/tests/par/test_autodebug_render/autodebug-render` (one run directory
each), which is also the fastest way to look at a real report without a device.

### Recorded run (2026-10-13)

* `tests/run.ps1` (fast): **passed in 287,4 s**.
* `tests/run.ps1 -Deep`: **passed in 580,4 s**, including `test_autodebug`
  (9,8 s, headless) and `test_autodebug_render` (180,9 s, `--render`).
* ARMv7 rebuild via `build-autodebug.ps1` → `build/armv7/minenano-autodebug`,
  `build-opk-autodebug.ps1` → `dist/minenano-autodebug.opk`,
  `verify-opk-autodebug.ps1` **passed** (gzip SquashFS, ARM EABI5 hard-float
  static ELF, the four launcher files present, no `minenano` entry inside,
  diagnostic markers in the image, `Name=MineNano Auto Debug Version`, and
  `dist/minenano.opk` still hashing `03c31099…`).
* Shipping parity: `minenano` rebuilt from the current tree is **byte-identical**
  to the binary inside `dist/minenano.opk` (`7e8686f9…`), and none of the
  diagnostic markers appear in it.
