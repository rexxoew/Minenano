# Minenano

**An original voxel sandbox engineered for the Anbernic RG Nano.** A compact, native-resolution 3D world built around software rendering, bounded memory, deterministic terrain, responsive handheld controls and persistent worlds.

Designed for the RG Nano and the FunKey/OpenDingux ecosystem. Minenano is an independent project: it is not Minecraft and contains no Minecraft code, official assets or sounds.

## Project snapshot

| Area | Current status |
|---|---|
| Target | Anbernic RG Nano · FunKey/OpenDingux · ARMv7-A |
| Display | Native 240 × 240 software-rendered 3D |
| World | Seeded 864 × 864 × 128 voxel world with streamed chunks and MNR2 region saves |
| Gameplay | Survival and Creative, mining/building, crafting, inventory, mobs and core survival systems |
| Validation | Latest recorded host run: **81/81 fast + deep checks passed** (2026-10-21) |
| Package | ARM OPK rebuilt and verified separately from the host test run |
| Hardware status | **RG Nano end-to-end validation remains open**; controls, launch, save path and on-device performance are not yet verified |

**Current focus:** close the gap between the broad playable software slice and reliable operation on the actual handheld; improve Beta-era block fidelity, crafting and survival parity without exceeding the Nano's CPU and memory budgets. The block catalog is a scope reference, not a claim of complete Beta 1.7.3 parity.

**Project navigation:** [Roadmap](ROADMAP.md) · [Changelog](docs/CHANGELOG.md) · [Controls](docs/CONTROLS.md) · [Architecture](docs/ARCHITECTURE.md) · [Performance](docs/PERFORMANCE.md) · [Testing](docs/TESTING.md)

## Current state

The repository has an audited, playable software voxel slice running at native
240x240:

- **World:** a finite **864 x 864 x 128** map (54 x 54 chunk columns of 16x16,
  grouped into 4 x 4 region files) generated from a **32-bit world seed**. Only a
  bounded **5 x 5 column cache** (about 1.6 MiB) is resident; the rest lives in
  MNR2 region files on the microSD, so the full map is never allocated. Terrain
  has continents and seas, sandy beaches, rolling hills, carved caves,
  depth-distributed coal, iron, gold, lapis, redstone and diamond ore,
  sandstone, four biomes (plains, forest, desert, taiga), deterministic trees
  whose crowns cross chunk borders, and rare original lookout towers and small
  villages. Streaming advances one 16^3 section per loop step; a chunk that is
  not loaded never acts as air.
- **Rendering:** a true 3D camera (pitch and yaw) software raycaster that renders
  at the display's native resolution with no upscale, plus a distance LOD that
  skips texture fetches once the haze takes over. An original 128x256 RGBA atlas
  (PAM P7) of 16x16 tiles covers the expanded block catalog with binary cutout
  for leaves/glass/plants and ten mining-crack stages; the sky
  has pixel clouds, square sun/moon, stars, and a 20-minute day/night cycle with
  changing face light and fog.
- **Play:** collision-aware movement with authentic Beta 1.7.3 dimensions
  (2-block player height, 1.62 eye level, 0.22 collision radius) and the
  era's jump and fall pacing (1.25-block apex, 0.6 s airborne, ten blocks in
  0.9 s), a camera that accelerates while a look button is held (a tap aims
  finely, a hold turns fast), smooth step-up
  and edge descent, falling off ledges without getting stuck, ceiling clearance,
  and overhang support; non-solid water with swimming and an underwater screen
  tint; raycast mining and placement with a wireframe target highlight; **hold to
  mine and hold to place** with auto-repeat.
- **Blocks and inventory:** 97 stable internal block IDs map to Beta block IDs
  0–96; a **36-slot item pool** backs the 9-slot hotbar (each shortcut
  references a pool slot, never a copy) and a read-only **CATALOG** pane lists
  every block and material with its `HAVE` count. Catalog coverage is
  nominal: textures, metadata/states, geometry, drops and behavior are not yet
  faithful across the registry. Basic progression includes sticks, four
  pickaxe tiers, per-slot tool wear and tier-gated ore drops — tools live in
  pool slots (held by pointing a shortcut at them; a tool in hand works but
  never places) instead of a separate equipped slot. Grass, glass, gravel and
  leaves have Beta-era drop rules, including flint and saplings. A furnace supports iron and
  gold smelting through up to 16 sparse saved furnace records. A contextual
  crafting-table recipe browser previews furnace, chest, torch, building-block
  and pickaxe recipes on a 3x3 grid; the D-pad
  browses, A crafts, and B closes. It is recipe-first, not a manual grid for
  moving items. Full Beta crafting, other drop rules and remaining block
  behaviors are unfinished.
- **Survival content:** the classic set the audit named as missing is in. A
  placed chest opens real storage (18 slots, its cursor runs over the chest and
  the 36-slot pool together, up to 16 chests persist); armor occupies four
  slots and reduces incoming damage by defense points, with at least one point
  always taken; buckets carry water, lava and milk; a bow fires ballistic
  arrows out of a fixed pool that skeletons share, and an egg is thrown (one in
  eight hatches a chick). Dying in Survival scatters the pool where the body
  fell and the respawn honours a bed. Sand and gravel fall, an orphaned leaf
  canopy decays, water and lava flow (obsidian on a source, cobblestone on a
  flowing cell), fire spreads and burns out, redstone wire conducts with the
  torch inverter, and grass creeps back over bare dirt. Eight mob kinds — pig,
  sheep, cow, chicken, zombie, skeleton, creeper and spider — are articulated
  low-poly bodies out of a 24-mob pool, and a hurt animal flees. Damage flashes
  the screen. These rules run in `src/game/world_sim.c`, on a bounded deferred
  pass, so they never eat a frame.
- **Game modes:** **Survival** (damage, drops, tool wear, finite stock) and
  **Creative** (invincible, one-hit breaking of any block, unlimited placement,
  the whole catalog selectable, and **flight** on a double-tap of jump).
  Beta's four **difficulties** (Peaceful clears hostiles and regenerates;
  Easy/Hard scale mob damage by the era's rule) live in both settings menus.
  The mode is picked per world when it is created, switchable from the pause
  menu and stored in the save.
- **Menus:** a **startup title screen** (continue the last world played, open
  **SELECT WORLD** — five world slots to play, create with a name and a shown
  seed, or delete — open settings or quit; nothing is generated or loaded
  before the choice), a navigable pause menu (resume, save, load, new
  world, invert axes, camera sensitivity, internal render size, FPS limit,
  render distance, game mode, quit) and an inventory list that also selects the
  active block. Every HUD label sits on a dark contrast bar and the status
  feedback uses a larger font, so the 240x240 screen stays readable over any
  terrain.
- **Persistence:** **MNR2** saves — a small `world.dat` manifest (dimensions,
  seed, generator version, player pose, inventories, tools, drops, time) plus
  one `r.<x>.<z>.mnr` region file per 16 x 16 chunk columns, with a two-slot
  alternating index and per-section checksums so an interrupted write keeps the
  previous record readable. Dirty columns flush incrementally and a failed write
  keeps the chunk resident and dirty. The legacy `minenano-save.dat` is kept on
  disk but never imported; preferences stay in `minenano.cfg`, and autosave runs
  every 90 seconds.
- **Frame loop:** fixed 60 Hz physics stepping so a heavy frame never becomes
  slow motion, a 30 / 60 / uncapped frame limiter for battery life, and an
  optional adaptive internal resolution that holds the frame budget.

Package verification is automated locally: ARMv7-A hard-float static executable
via Zig, SquashFS gzip compression, and desktop launcher metadata in
`dist/minenano.opk`. Framebuffer launch, physical controls, save path and
performance are **not yet tested on the handheld** (`DEVICE NOT TESTED`). The latest recorded host validation (2026-10-21) reports **81/81 fast + deep
checks passed**, exit 0. The ARM OPK was rebuilt and verified separately; this
does not certify operation on the handheld. RG Nano launch, physical controls,
save location and on-device performance remain **NOT VERIFIED**. The catalog
is not gameplay parity: faithful metadata, geometry, textures and behavior,
full crafting, remaining drop rules and survival remain on the roadmap.

![Minenano full demonstration scene with all blocks](docs/images/minenano-demo-all-blocks.png)

![Minenano 240x240 renderer preview](docs/images/minenano-preview-240.png)

![Minenano original 16x16-tile atlas enlarged 8x](docs/images/minenano-atlas-8x.png)

### Day/night sky previews

| Sunrise | Noon |
|---|---|
| ![Sunrise with warm horizon and pixel clouds](docs/images/minenano-sky-dawn-240.png) | ![Noon with square sun and clouds](docs/images/minenano-sky-noon-240.png) |

| Sunset | Midnight |
|---|---|
| ![Sunset with evening palette](docs/images/minenano-sky-dusk-240.png) | ![Midnight with stars and crescent moon](docs/images/minenano-sky-midnight-240.png) |

## Build

On Windows 11, install Zig and MSYS2. In an MSYS2 UCRT64 shell, install the
SquashFS packer with `pacman -S --needed squashfs-tools`. Then run:

```powershell
./build-release.ps1
```

The release script runs the game logic, world and collision test suite,
cross-compiles a static ARM Linux executable, packages it with the 128x256 atlas,
a 32x32 PNG icon and FunKey desktop metadata, verifies the SquashFS OPK, and
writes `dist/minenano.opk` plus a SHA-256 checksum in `dist/SHA256SUMS.txt`.
`./build.ps1` builds only the ARM executable. Linux shell wrappers are also
provided under `scripts/`.

The internal render resolution is a **runtime** setting, so there is no
`RENDER_WIDTH` define to pass: the build defaults to native 240x240 and the
pause menu (or `RENDER SIZE: AUTO`) adjusts it on the device.

## Texture preview and benchmark

`assets/minenano-atlas.ppm` is a generated 128x256 RGBA atlas (PAM P7, kept
under the `.ppm` filename for existing scripts). The original twelve
tiles retain their base textures, each remaining block ID has a procedural
tile, and extra slots carry face details. Two grid cells are reserved.
Regenerate it with
`python scripts/generate_texture_atlas.py`.

- Capture showcase view: `./tests/render-preview.ps1 -Yaw 0.9 -Pitch 0.12`
- Capture 9-block demonstration scene: `./tests/render-demo.ps1`
- Run stage profiler: `./tests/profile-stages.ps1`
- Run resolution benchmark: `./tests/benchmark-renderer.ps1`

### Automated performance suite

`./run-performance-suite.sh` (Windows: `./run-performance-suite.ps1`) builds and
runs `tests/automated_benchmark.c`: ten deterministic scenarios x five
configurations, with **no player input**, writing `build/perf-host.csv` and a
human summary. `--model` applies a device profile to produce a **calibrated
model**; `--device` cross-compiles the same suite for ARMv7 and runs it under
`qemu-arm` when one is installed.

On the handheld the measurement instrument is the panel itself:
`START` → **PERF OVERLAY** for live FPS / ms / RSS / stalls, and
`START` → **CALIBRATE** to run 14 timed stages and write `nano_profile.txt`
(device nanoseconds per unit of work, plus resident memory and the render
configuration the frames ran under) into the save directory. Every stage's setup
runs **outside** the timed region and the renderer refuses to measure a stage that
was not prepared, so a `ns/unit` is the operation and not the preparation of its
inputs. That property is what `profile_version 2` marks; a v1 file's `dda_ns`,
`cast_ns` and `section_skip_ns` are inflated by setup and must not be used for
decisions. See [docs/NANO_PERFORMANCE_PROFILE.md](docs/NANO_PERFORMANCE_PROFILE.md)
for which numbers are device measurements, which are a model, and what each may
be used for.

### Host benchmark (Windows desktop — not RG Nano)

The renderer was timed for 1,000 frames at each resolution and sky phase on
**2026-09-24** (AMD Ryzen 5 4600G, Windows 11, Zig 0.13 `-O2`). Median ranges
across midnight, sunrise, noon and sunset:

| Internal resolution | Median ms | Host mean FPS |
|---|---:|---:|
| 240x240 (Native) | 6.76–6.93 | 140–146 |
| 200x200 | 4.84–5.00 | 190–205 |
| 176x176 | 3.83–3.98 | 233–260 |
| 160x160 | 3.21–3.28 | 289–308 |

**Host numbers only.** The RG Nano has since been measured directly, and it is not
a scale factor on these: a whole frame at 240x240 on the handheld is **57.8 ms
with the distant level off and 89.3 ms with it on**. See
[docs/NANO_PERFORMANCE_PROFILE.md](docs/NANO_PERFORMANCE_PROFILE.md) §2. These
figures are also **not comparable** to the
earlier 3.26–3.39 ms 240p figure: the benchmark now renders the new
864x864x128 world's spawn (an open grass plain with a cliff) instead of the old
world's tree-canopy view, so far more pixels take a full texture fetch and
shading instead of cheap sky sampling. The workstation also hit memory pressure
during this session, so run-to-run variance was high. See
[docs/PERFORMANCE.md](docs/PERFORMANCE.md) for stage breakdowns, memory
confirmation and the device checklist, and
[tests/benchmark-device.md](tests/benchmark-device.md) for cross-compiling the
benchmarks to the handheld.

## Controls

The RG Nano controls follow the Nintendo button diamond (confirmed in
`src/platform/rg_nano/input_map.c`: X top, B bottom, Y left, A right):
- **D-pad:** Move forward/back, strafe left/right (hold-to-repeat in menus).
- **A / B / X / Y:** Camera rotation (Twin-Stick virtual: X up, B down, Y left, A right).
- **R (hold):** Mine the targeted block — hold builds hardness-based progress;
  instant blocks auto-repeat every 0.18 s. With a living body within four
  blocks and in your line of sight, the same press is a swing instead.
- **Select (tap, fires on release):** Opens the targeted crafting table's
  recipe browser or furnace; elsewhere opens the inventory on the recipe
  pane for browsing — it never auto-crafts. All 54 recipes (including the
  2x2 essentials: planks, sticks, crafting table, plus bread and four hoe
  tiers) live in the browser.
- **Start:** Pause menu (D-pad moves the cursor, A activates or changes the
  value, B resumes, Y inverts the Y axis). Options cover invert X/Y,
  sensitivity, internal render size, FPS limit, render distance, game mode and
  a `PERF OVERLAY` (live FPS, ms/frame, resident memory and stall counter).
  Preferences persist in `minenano.cfg`; the overlay is a runtime instrument
  and is never persisted. The `CALIBRATE` entry was removed from this menu on
  request; `src/game/calib.c` and its host self-test remain for a debug build
  that links them directly.
- **Tap L (release):** Place the selected block — no chord needed. On desktop
  the `M` key is the L shoulder (tap-`M` places, `M`+key chords work).
- **Hold L (Action Modifier, shown as `[L]` in the HUD):**
  - `L + A`: Jump
  - `L + B`: Sprint
  - `L + X`: Place the selected block, repeating while held
  - `L + Y`: Open inventory (B closes)
  - `L + D-pad Left/Right`: Cycle hotbar (strafe is suppressed while L is held)
- **Inventory (`L + Y`, or `E`):** one screen, three panes cycled with
  `Select` — **INVENTORY** (the 36 real slots plus the nine hotbar
  references), **CATALOG** (every block and material, read-only) and
  **CRAFT** (the recipe browser). On INVENTORY: `Up/Down/Left/Right` moves
  the cursor, `A` marks and moves a stack (twice = place, matching stack
  merges, different stack swaps), `L+X` splits half (tools refuse), `L+A`
  drops one (tools drop whole and worn), `R` points the focused hotbar
  shortcut at the slot (blocks and tools), `Y` eats, `B` closes.
  `L`+arrows (or `-`/`=`) walks the 9 assignable hotbar slots. The hand
  follows the focused shortcut: a tool in hand works but never places.

`Select + L/R` is preserved for firmware volume/brightness shortcuts (the
chord suppresses all game input until released).
See [docs/CONTROLS.md](docs/CONTROLS.md) for the full button-by-button
reference, screen-by-screen bindings, desktop keyboard map and accessibility
options.

## Documentation

- [docs/CHANGELOG.md](docs/CHANGELOG.md) — What changed in the current iteration.
- [docs/LOD1_FINAL_REPORT.md](docs/LOD1_FINAL_REPORT.md) — The LOD1 phase's thirteen questions, answered with the evidence for each.
- [docs/LOD1_FINAL_AUDIT.md](docs/LOD1_FINAL_AUDIT.md) — What exists for LOD1, what the tests prove, what is partial, and the named risks.
- [docs/NANO_PERFORMANCE_PROFILE.md](docs/NANO_PERFORMANCE_PROFILE.md) — Host vs calibrated model vs device: the three levels of evidence and the rules for each.
- [docs/NANO_MEMORY.md](docs/NANO_MEMORY.md) — Static, pool and RSS: the memory budget and how to measure the real one on the device.
- [docs/FULL_PROJECT_AUDIT.md](docs/FULL_PROJECT_AUDIT.md) — Comprehensive 23-axis audit report.
- [docs/SWEDENMC_AUDIT.md](docs/SWEDENMC_AUDIT.md) — The consolidation phase: SwedenMC vs MineNano system by system, the §9 regression map, and the closing verdict.
- [docs/SYSTEM_COST_REPORT.md](docs/SYSTEM_COST_REPORT.md) — Host cost of mobs, drops, the inventory pane and audio, measured by `tests/mob_cost.c`.
- [docs/IMPROVEMENT_PLAN.md](docs/IMPROVEMENT_PLAN.md) — Prioritized improvement matrix (P0 to P4).
- [docs/CONTROLS.md](docs/CONTROLS.md) — Complete RG Nano control reference.
- [docs/CRAFTING_RECIPES.md](docs/CRAFTING_RECIPES.md) — Recipe browser scope and
  historical recipe references.
- [docs/MINING_DROPS.md](docs/MINING_DROPS.md) — Beta-era mining/drop rules and
  historical source caveats.
- [docs/BETA_1_7_3_BLOCKS.md](docs/BETA_1_7_3_BLOCKS.md) — Full historical block registry and Minenano implementation priorities.
- [docs/BETA_1_7_3_ROADMAP.md](docs/BETA_1_7_3_ROADMAP.md) — Phased plan toward a Beta 1.7.3-style survival sandbox.
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — Engine architecture and data flow.
- [docs/PERFORMANCE.md](docs/PERFORMANCE.md) — Profiling and benchmark breakdown.
- [docs/MEMORY.md](docs/MEMORY.md) — Source-level memory budget.
- [docs/TESTING.md](docs/TESTING.md) — What the automated checks cover.
- [ROADMAP.md](ROADMAP.md) — Project milestones and next steps.
