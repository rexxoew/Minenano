# Minenano 128-Block Terrain, Biomes, Structures and Visual Polish Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use `superpowers:subagent-driven-development` (recommended) or `superpowers:executing-plans` to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** After MNR2 streaming and boundary persistence are accepted, replace the flat streaming baseline with deterministic 128-block terrain, recognizable biomes, varied caves/mountains, small generated villages/towers and an original Beta-era texture polish pass.

**Architecture:** Keep terrain generation independent of save files and keyed only by world seed, generator version and global coordinates. Generate one vertical section at a time through the streaming queue. Apply deterministic features in global coordinates so adjacent chunks agree; saved chunk edits override generated results. The existing raycaster, alpha cutout, ambient occlusion, water blend and sky remain the rendering foundation.

**Tech Stack:** C11 deterministic integer/hash and value-noise helpers, existing 16×16 RGBA atlas generator, software renderer, current host worldgen/renderer scripts and ARMv7 build.

**Spec:** [`docs/superpowers/specs/2026-09-24-minenano-streaming-world-design.md`](../specs/2026-09-24-minenano-streaming-world-design.md)

**Depends on:** The MNR2/streaming plan's 5×5 traversal/save/reload acceptance. Do not start this plan until crossing chunk and region boundaries survives restart.

## Global Constraints

- World dimensions remain 864×128×864; sea/biome/structure generation cannot write beyond Y 0–127 or horizontal 0–863.
- Generation runs only for missing in-bounds chunks and advances at most one 16³ section per stream step.
- Same seed, generator version and global coordinate produce identical blocks independent of load order.
- Saved chunk records always override generated content; generation never overwrites a dirty or persisted player edit.
- Towers, village pieces and textures are original; Minecraft assets are references only.
- No new recipes, mobs, audio, GPU renderer or uncapped effect/entity pools in this plan.
- 7×7 cache stays disabled until a real Nano benchmark separately authorizes it.

## Review Focus

1. Height and biome noise are continuous at chunk/region borders and use global coordinates, not local chunk coordinates.
2. Mountains leave playable headroom below Y 127; caves stay bounded and do not accidentally hollow the bedrock floor or open arbitrary surface holes.
3. Structure candidates are selected once from seed/global anchor cells, clip correctly across chunks, and never duplicate or change with load order.
4. Regenerating a missing chunk cannot overwrite a saved player-edited chunk; generator-version mismatch is an error that preserves the world files.
5. The atlas and biome tints remain readable at 240×240 and do not add expensive noise evaluation to each ray-hit pixel.

---

### Task 1: Extract deterministic world generation behind a section API

**Files:**
- Create: `src/game/worldgen.h`, `src/game/worldgen.c`
- Modify: `src/game/game.c` (remove fixed-world generation helpers after call sites migrate)
- Modify: `src/game/world.c`, `src/game/world.h` (replace the flat baseline callback)
- Create: `tests/test_worldgen.c`
- Modify: `tests/run.ps1`, `tests/run.sh`, `build.ps1`, `scripts/build.sh`

**Interfaces:**
- `#define MINENANO_WORLDGEN_VERSION 1u` is stored in MNR2 `world.dat`.
- `worldgen.h` defines `WORLDGEN_OK 0`, `WORLDGEN_UNSUPPORTED_VERSION -1` and `WORLDGEN_INVALID_COORD -2`.
- `int worldgen_generate_section(uint32_t seed, uint32_t version, int chunk_x, int section_y, int chunk_z, uint8_t blocks[4096], uint8_t meta[4096])` fills exactly one 16³ section in local `[y][z][x]` order using global block coordinates; it returns one of the constants above.
- `int worldgen_generate_section_callback(void *context, uint32_t seed, uint32_t version, int chunk_x, int section_y, int chunk_z, uint8_t blocks[4096], uint8_t meta[4096])` adapts the `WorldConfig` callback and forwards to `worldgen_generate_section`.
- `uint8_t worldgen_biome_at(uint32_t seed, uint32_t version, int global_x, int global_z)` returns a stable enum; the first set is plains, forest, desert and taiga.
- Unsupported generator versions return `WORLDGEN_UNSUPPORTED_VERSION` before any region file is changed. `int worldgen_block_at(uint32_t seed, uint32_t version, int x, int y, int z, uint8_t *out)` uses the same return codes and performs no disk I/O.

```c
assert(worldgen_generate_section(seed, MINENANO_WORLDGEN_VERSION, cx, sy, cz,
                                 section_blocks, section_meta) == WORLDGEN_OK);
```

- [ ] **Step 1: Add deterministic section tests before replacing the flat baseline**

In `tests/test_worldgen.c`, generate section `(seed=0x51ed2701, chunk=(0,0), section_y=0)` twice and compare all 4096 block and metadata bytes. Generate it after another chunk in a separate buffer and compare again. Assert bedrock is stable at y=0, output IDs are valid, and an unsupported version returns `WORLDGEN_UNSUPPORTED_VERSION` without changing output buffers. The MNR2 integration case also confirms this error occurs before a region entry is published.

```c
uint8_t a[4096], b[4096], am[4096], bm[4096];
assert(worldgen_generate_section(seed, 1, 0, 0, 0, a, am) == WORLDGEN_OK);
assert(worldgen_generate_section(seed, 1, 0, 0, 0, b, bm) == WORLDGEN_OK);
assert(memcmp(a, b, sizeof a) == 0 && memcmp(am, bm, sizeof am) == 0);
memset(a, 0xA5, sizeof a);
assert(worldgen_generate_section(seed, 999, 0, 0, 0, a, am) ==
       WORLDGEN_UNSUPPORTED_VERSION);
assert(a[0] == 0xA5);
```

- [ ] **Step 2: Run the focused worldgen test**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: the test fails to link until the section generator API is added.

- [ ] **Step 3: Move seeded coordinate/noise helpers into `worldgen.c`**

Implement `worldgen_generate_section` so each output cell derives from `global_x = chunk_x*16 + local_x`, `global_z = chunk_z*16 + local_z`, and `global_y = section_y*16 + local_y`. Preserve the existing hash/noise determinism and do not allocate during generation. For this task, keep the safe flat playable surface from the streaming milestone; detailed terrain comes next.

```c
const int gx = chunk_x * 16 + lx;
const int gy = section_y * 16 + ly;
const int gz = chunk_z * 16 + lz;
size_t i = (size_t)ly * 256 + (size_t)lz * 16 + (size_t)lx;
```

- [ ] **Step 4: Connect the stream queue to the new section API**

Set `WorldConfig.generate_section` to `worldgen_generate_section_callback`. Leave missing saved columns generated only through `world_stream_step`; do not generate the whole world from `game_new_world`.

- [ ] **Step 5: Run worldgen/streaming tests and ARM compile**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1`

Expected: deterministic section, cache step budget and existing MNR2 traversal tests pass with the production generator entry point.

### Task 2: Generate 128-high landforms, beaches and caves

**Files:**
- Modify: `src/game/worldgen.c`, `src/game/worldgen.h`
- Modify: `tests/test_worldgen.c`

**Interfaces:**
- Add `int worldgen_surface_height(uint32_t seed, uint32_t version, int global_x, int global_z)` with result 1–121, leaving room for trees/structures.
- Add `int worldgen_block_at(uint32_t seed, uint32_t version, int x, int y, int z, uint8_t *out)` as a deterministic test oracle for a generated cell; it performs no disk I/O.
- Sea level is a named constant `WORLD_SEA_LEVEL 64`; terrain and water logic use this constant rather than `WORLD_Y`-relative magic numbers.

```c
int peak_seen = 0;
for (int i = 0; i < sample_count; ++i) {
    int h = worldgen_surface_height(seed, version, xs[i], zs[i]);
    assert(h >= 1 && h <= 121);
    if (h > 80) peak_seen = 1;
}
assert(peak_seen);
uint8_t block = BLOCK_AIR;
assert(worldgen_block_at(seed, version, x, 0, z, &block) == WORLDGEN_OK);
assert(block == BLOCK_BEDROCK);
```

- [ ] **Step 1: Add failing height, cave and boundary assertions**

Test thousands of fixed coordinates across all 54×54 chunk positions. Assert heights stay in 1–121, at least one peak exceeds 80, at least one valley is below sea level, and at least one cave air cell occurs at `1 < y < surface_height - 4`. For each tested chunk edge, compare samples generated via neighboring section calls with `worldgen_block_at` at the same global coordinate.

```c
const int h = worldgen_surface_height(seed, version, x, z);
assert(h >= 1 && h <= 121);
```

- [ ] **Step 2: Run the focused worldgen test and observe terrain assertions fail**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: height/peak/cave checks fail against the flat baseline.

- [ ] **Step 3: Implement broad continental height and mountain detail**

Combine low-frequency continental value noise with a medium-frequency ridge field and a small high-frequency detail field. Keep all frequencies and seeds fixed by `version`; clamp to 1–121. Sample only global X/Z so the edge between chunk 15 and 16 is the same surface as a monolithic reference field.

```c
height = clamp_height(base_noise(gx, gz) + ridge_noise(gx, gz) +
                      detail_noise(gx, gz), 1, 121);
```

- [ ] **Step 4: Build surface layers, sea fill, caves and existing ore veins per section**

Place bedrock at y=0; stone in deep layers; dirt/sandstone under the surface; grass, sand or biome placeholder at the top; water up to `WORLD_SEA_LEVEL`. Use deterministic 3D noise for caves only below the surface and above bedrock. Reuse the current ore rules at their global Y ranges. Section generation writes only its 4096 cells and clips at y=127.

- [ ] **Step 5: Re-run deterministic terrain tests and generate a 240p terrain preview**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\render-preview.ps1 -OutputName minenano-terrain-128`

Expected: peak/valley/cave/ore checks pass; screenshot shows tall relief without a flat world ceiling or chunk seams.

### Task 3: Add four deterministic biomes and biome-aware surface color

**Files:**
- Modify: `src/game/worldgen.h`, `src/game/worldgen.c`
- Modify: `src/game/world.h`, `src/game/world.c` (derived 16×16 biome IDs in loaded columns and `WorldColumnView.biomes`)
- Modify: `src/renderer/voxel_renderer.c` (cached biome tint only for grass/leaves)
- Modify: `tests/test_worldgen.c`, `tests/test_renderer.c`

**Interfaces:**
- Biome IDs are a stable enum: `BIOME_PLAINS`, `BIOME_FOREST`, `BIOME_DESERT`, `BIOME_TAIGA`.
- Each loaded chunk column derives a `uint8_t biome[256]` mask once; the mask is rebuilt from seed/version after load and does not enlarge persisted block payloads.
- `uint32_t worldgen_grass_tint(uint8_t biome)` and `uint32_t worldgen_leaf_tint(uint8_t biome)` return packed RGB tints; the raycaster does not evaluate noise per pixel.

```c
column->biome[z * 16 + x] = worldgen_biome_at(seed, version,
                                               chunk_x * 16 + x,
                                               chunk_z * 16 + z);
```

- [ ] **Step 1: Add biome distribution and tint tests**

Across the fixed acceptance seed's 864×864 coordinate field, assert each of the four biome IDs appears over a minimum contiguous 32×32 area. Assert same global coordinates return the same ID and neighboring samples change only through defined climate thresholds. Add renderer tests that plains/forest/taiga grass hashes differ while stone hashes remain identical.

```c
uint8_t expected = worldgen_biome_at(seed, version, x, z);
(void)worldgen_biome_at(seed, version, x + 97, z - 53);
assert(worldgen_biome_at(seed, version, x, z) == expected);
assert(render_material_hash(BLOCK_GRASS, BIOME_PLAINS) !=
       render_material_hash(BLOCK_GRASS, BIOME_TAIGA));
assert(render_material_hash(BLOCK_STONE, BIOME_PLAINS) ==
       render_material_hash(BLOCK_STONE, BIOME_TAIGA));
```

`render_material_hash` is a test helper in `tests/test_renderer.c` that constructs a one-face scene with a selected biome tint and returns its framebuffer hash.

- [ ] **Step 2: Run tests and confirm new-biome assertions fail**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: biome distribution fails while the height-only generator returns the placeholder biome.

- [ ] **Step 3: Add temperature/moisture fields and deterministic classification**

Use separate low-frequency global-coordinate fields from the terrain height field. Classify thresholds into the four stable IDs. Generate a chunk's 16×16 IDs once when its column enters the cache; store them only in RAM because they are a deterministic function of world seed/version/coordinates.

```c
column->biome[z * 16 + x] = worldgen_biome_at(seed, version,
                                               chunk_x * 16 + x,
                                               chunk_z * 16 + z);
```

- [ ] **Step 4: Apply surface and tree rules by biome**

Use grass/trees in plains and forest, sand with deeper sandstone and sparse original cactus features in desert, and snow/taiga foliage with conifers in taiga. Keep water/shore transitions deterministic. Select trees from a stable 16×16-block global anchor grid; when generating a chunk, inspect adjacent anchor cells for tree trunks/crowns whose bounded footprint overlaps it. Clip each write to the requested section and world bounds, so generation order cannot create seams.

- [ ] **Step 5: Apply cached surface tint and run tests**

Use the derived biome mask to tint grass/leaves in `shade_hit` using a table lookup by hit X/Z. Do not call `worldgen_biome_at` or noise functions inside the per-pixel hot loop. Run `tests/run.ps1` and render the same seed in two neighboring chunks; expect stable biome/textures and no frame nondeterminism.

### Task 4: Place small seed-deterministic towers and villages

**Files:**
- Modify: `src/game/worldgen.h`, `src/game/worldgen.c`
- Create or modify: `tests/test_worldgen.c`

**Interfaces:**
- `WorldFeature` stores `uint8_t type, rotation; int16_t anchor_x, anchor_z; uint32_t id;`.
- `FEATURE_CELL_SIZE` is 128 blocks and templates are at most 32×32 blocks. Each cell has at most one candidate; anchors sit at a seed-derived offset within the cell and out-of-world anchors are rejected. `#define WORLDGEN_FEATURE_LIMIT 9`; `size_t worldgen_features_for_chunk(uint32_t seed, uint32_t version, int chunk_x, int chunk_z, WorldFeature out[WORLDGEN_FEATURE_LIMIT])` enumerates sorted candidates whose footprint intersects the requested chunk and examines a fixed 3×3 neighborhood of anchor cells.
- Feature stamping remains inside `worldgen_generate_section`; enumerate candidates once per section, then clip each template to that section and world bounds. `world.c` only transports the section callback and does not contain structure rules.
- First release has two small templates: a wooden lookout tower and a village of at most four houses, allowed only on appropriate low-slope biomes.

```c
WorldFeature features[WORLDGEN_FEATURE_LIMIT];
size_t count = worldgen_features_for_chunk(seed, version, cx, cz, features);
assert(count <= WORLDGEN_FEATURE_LIMIT);
```

- [ ] **Step 1: Add order-independence and border feature tests**

For a fixed seed, collect all candidates for chunk pairs on either side of X=255/256 and Z=255/256. Assert candidate IDs are unique, sorted identically regardless of query order, every candidate's clipped cells fall in its target chunk, and repeated generation gives identical blocks.

```c
WorldFeature features[WORLDGEN_FEATURE_LIMIT];
WorldFeature neighbor_features[WORLDGEN_FEATURE_LIMIT];
size_t count = worldgen_features_for_chunk(seed, version, cx, cz, features);
assert(feature_ids_are_unique(features, count));
uint32_t before = test_feature_list_hash(seed, version, cx, cz);
(void)worldgen_features_for_chunk(seed, version, neighbor_x, cz, neighbor_features);
assert(test_feature_list_hash(seed, version, cx, cz) == before);
```

`feature_ids_are_unique` checks the returned array; `test_feature_list_hash(seed, version, cx, cz)` calls the enumerator and hashes its sorted IDs. These helpers verify that querying neighboring chunks does not mutate deterministic results.

- [ ] **Step 2: Run the test and observe that no feature candidates exist**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: the nonempty-feature assertion fails before the candidate enumerator exists.

- [ ] **Step 3: Add a deterministic feature-anchor grid**

Hash `(seed, generator_version, anchor_cell_x, anchor_cell_z)` to select a rare tower/village candidate, stable rotation and feature ID. Reject steep or water-covered village locations by sampling global terrain. Sort candidate IDs before application; do not depend on chunk load order or random state carried from a previous chunk.

```c
id = hash4(seed, version, anchor_x, anchor_z);
if ((id & FEATURE_RARITY_MASK) == 0)
    append_feature_candidate(out, capacity, id, anchor_x, anchor_z);
```

- [ ] **Step 4: Stamp original templates clipped to the requested section**

Represent small buildings as compact arrays of block IDs, not heap objects or external assets. For each requested global cell, apply only the highest-priority feature that covers it. Save edited columns as usual; generated neighboring columns reproduce the remaining pieces from the same anchor.

- [ ] **Step 5: Re-run determinism, border and persistence checks**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: query-order and border cases pass; save/edit/reopen preserves player changes over generated structures.

### Task 5: Polish original textures and validate the complete world frame

**Files:**
- Modify: `scripts/generate_texture_atlas.py`, `assets/minenano-atlas.ppm`
- Modify: `src/renderer/voxel_renderer.c` only where the existing alpha/AO/water/sky needs visible correction
- Modify: `tests/render_preview.c`, `tests/render-preview.ps1`, `tests/test_renderer.c`
- Modify: `docs/BETA_1_7_3_ROADMAP.md`, `docs/ARCHITECTURE.md`, `docs/MEMORY.md`, `docs/PERFORMANCE.md`, `docs/LIMITATIONS.md`, `docs/CHANGELOG.md`

**Interfaces:**
- Preserve 16×16 tile UV layout, RGBA cutout rules and existing tile IDs; add original per-biome surface variants only in unused atlas slots after confirming the atlas capacity.
- Add a `worldgen` overlay to the preview runner and save only to `build/minenano-worldgen.png`; do not overwrite existing user screenshots in `docs/images/`.
- Keep cloud, sun, moon, day/night, AO, alpha cutout and water blend paths already in the renderer; this task changes their palette/contrast only when a preview demonstrates a problem.

- [ ] **Step 1: Capture the complete seed showcase before art changes**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\render-preview.ps1 -OutputName minenano-worldgen -Overlay worldgen`

Save `build/minenano-worldgen.png` as the visual baseline for textures, mountains, caves and one nearby structure.

```powershell
render-preview.ps1 -OutputName minenano-worldgen -Overlay worldgen
```

- [ ] **Step 2: Add atlas sampling checks for the core Beta-era materials**

Extend `tests/test_renderer.c` to render grass top/side, dirt, stone, wood bark/end grain, leaves, sand, sandstone and snow. Assert distinct face/material hashes, alpha holes on foliage, no atlas overrun for the highest tile, and stable rendering on repeated frames.

- [ ] **Step 3: Refine original 16×16 pixel patterns**

Edit the procedural atlas source, not hand-edited generated output. Make grass top/side and dirt visually distinct, add readable stone/cobble noise, vertical wood bark and correct end grain, stronger but sparse ore pixels, and biome foliage palettes. Keep colors legible at 1× 240p. Retain transparent alpha on existing cutout tiles.

- [ ] **Step 4: Compare deterministic preview after each palette batch**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\render-preview.ps1 -OutputName minenano-worldgen-final -Overlay worldgen`

Inspect the new image beside the baseline. If water or AO is unreadable at native size, adjust the existing blend/light tables; do not add a second transparency or AO pipeline.

- [ ] **Step 5: Run host acceptance, benchmarks and release package**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\benchmark-renderer.ps1`

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\build-opk.ps1`

Expected: generation/structure tests and 240×240 smoke pass, host median/P95 and section-generation time are recorded, and the ARM OPK/checksum verify. State explicitly that Nano FPS, microSD latency and RSS remain unverified until a device run.

- [ ] **Step 6: Update roadmap and limitations**

Record which terrain, biome and structure rules landed, exact generator version, texture/sky changes, and device-only checks still pending. Do not mark physical performance or RG Nano input as validated from host output.

## Workspace constraint

The current sandbox permits project-file writes but denies writes to `.git/index`; leave existing project edits untouched and do not stage or commit files unless a later workspace grants Git write access.
