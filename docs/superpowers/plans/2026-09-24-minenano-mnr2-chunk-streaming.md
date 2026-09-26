# Minenano MNR2 Region Storage and Chunk Streaming Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use `superpowers:subagent-driven-development` (recommended) or `superpowers:executing-plans` to implement this plan task-by-task. Steps use checkbox syntax for tracking.

**Goal:** Replace the full-map v12 arrays with a finite 864×864×128 MNR2 world whose edited chunks persist in microSD region files while only a bounded 5×5 window occupies RAM.

**Architecture:** Add a world accessor/cache and a region-store backend. Store a 16×16 horizontal chunk column (eight 16³ sections) as one indexed region record; keep global player/item state in `world.dat`, chunk-local furnace records beside their blocks, and do all file work through an incremental single-thread queue. Refactor simulation, rendering, and tests to stop indexing `Game.blocks`/`Game.meta` directly.

**Tech Stack:** C11, POSIX/Windows stdio durability helpers already in `save.c`, custom RLE plus raw fallback, Zig host/ARM toolchains, host filesystem fixtures.

**Spec:** [`docs/superpowers/specs/2026-09-24-minenano-streaming-world-design.md`](../specs/2026-09-24-minenano-streaming-world-design.md)

## Global Constraints

- World bounds are exactly 864×128×864; horizontal chunk columns are 16×16 blocks, with 54×54 columns and 4×4 region files.
- A full resident chunk column stores 32,768 block IDs plus 32,768 metadata bytes; default cache is exactly 25 columns (5×5), around 1.56 MiB plus headers/scratch.
- The 7×7 cache remains unavailable until a real RG Nano benchmark passes; no host-only auto-expansion.
- The whole world is never allocated or generated at startup; missing chunks generate on demand in bounded steps.
- New saves use MNR2 only. Keep v12 `minenano-save.dat` untouched and do not import it.
- No chunk write occurs per block edit; edits set `DIRTY`, autosave/manual save/normal exit flush them.
- No GPU, OpenGL, SDL, new third-party runtime library, mesh cache, or graphics-thread requirement.

## Review Focus

1. Block/chunk/region math is correct at negative/outside coordinates, world edges 0/863, chunk edges 15/16 and region edges 255/256.
2. A not-loaded chunk is never returned as air to movement, placement, mining, or rendering; the player waits for its load job.
3. Interrupted record/index publication selects the previous valid record; write/read errors preserve `DIRTY` chunks and the old region data.
4. The 5×5 pool never exceeds its 25 slots, and chunk lookup in the raycaster remains O(1) with no per-block allocation or linear search.
5. Chunk-local furnaces and global bounded drops remain attached to the right world coordinates through eviction, reload, save and restart.

---

### Task 1: Define world coordinates, chunk layout, and accessor contracts

**Files:**
- Create: `src/game/world.h`, `src/game/world.c`
- Add: new `WORLD_WIDTH`, `WORLD_HEIGHT`, `WORLD_DEPTH` geometry constants in `world.h`; keep the old fixed-array `WORLD_X/Y/Z` temporarily until Task 4 removes those arrays.
- Create: `tests/test_world.c`
- Modify: `tests/run.ps1`, `tests/run.sh`

**Interfaces:**
- `World` is opaque to `Game`; a cache slot owns one `WorldChunkColumn` with global chunk X/Z, 32,768 block bytes, 32,768 metadata bytes and a dirty flag.
- `WorldStepResult` is `WORLD_STEP_PENDING`, `WORLD_STEP_READY` or `WORLD_STEP_ERROR`; `WorldChunkState` distinguishes empty, loading, ready and dirty slots.
- `WorldAccess world_get_block(const World *, int x, int y, int z, uint8_t *out)` returns exactly `WORLD_ACCESS_OK`, `WORLD_ACCESS_UNLOADED`, `WORLD_ACCESS_OUTSIDE`, or `WORLD_ACCESS_ERROR`.
- `WorldAccess world_set_block(World *, int x, int y, int z, uint8_t id)` and `WorldAccess world_set_meta(World *, int x, int y, int z, uint8_t value)` only mutate an already loaded in-bounds column and mark it dirty.
- `world_chunk_coords(int block, int *chunk, int *local)` uses nonnegative finite-world coordinates and power-of-two arithmetic; callers test outside bounds before conversion.
- `WorldColumnView` contains `int chunk_x, chunk_z; const uint8_t *blocks, *meta;`. Its payload layout is eight sections in ascending Y, each section indexed as `local_y * 256 + local_z * 16 + local_x`.
- `world_resolve_column(const World *, int chunk_x, int chunk_z, WorldColumnView *out)` returns pointers to a loaded column's contiguous block/meta payload and its chunk coordinates for the renderer's DDA fast path. Pointers remain valid until the frame ends; streaming/eviction only run between draw calls.

```c
int chunk, local;
assert(world_chunk_coords(255, &chunk, &local));
assert(chunk == 15 && local == 15);
```

- [ ] **Step 1: Pin coordinate mapping with failing unit checks**

In `tests/test_world.c`, assert block X 0, 15, 16, 255, 256 and 863 map to chunk/local `(0,0)`, `(0,15)`, `(1,0)`, `(15,15)`, `(16,0)` and `(53,15)`. Assert chunk 0/15/16/53 map to regions 0/0/1/3 and block -1/864 is outside.

- [ ] **Step 2: Build and run the focused world test**

Add `test_world.c` and `src/game/world.c` to both host runners.

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: the new test fails until the coordinate mapper and access result enum exist.

- [ ] **Step 3: Implement the fixed geometry and exact coordinate helpers**

Define `WORLD_WIDTH 864`, `WORLD_HEIGHT 128`, `WORLD_DEPTH 864`, `WORLD_CHUNK_SIZE 16`, `WORLD_CHUNKS_X 54`, `WORLD_CHUNKS_Z 54`, `WORLD_REGION_SIZE 16`, and the derived 4×4 region count. Do not change the legacy `WORLD_X/Y/Z` aliases while existing game arrays still use them; Task 4 switches the game to the new world constants while deleting `WORLD_VOLUME` and the arrays. Add the API above and explicit handling for `OUTSIDE` versus `UNLOADED`.

```c
if (x < 0 || x >= WORLD_WIDTH || z < 0 || z >= WORLD_DEPTH ||
    y < 0 || y >= WORLD_HEIGHT)
    return WORLD_ACCESS_OUTSIDE;
```

- [ ] **Step 4: Re-run coordinate tests**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: all coordinate boundaries and status codes pass without allocating a world.

### Task 2: Implement the MNRG region record codec and crash-safe index

**Files:**
- Create: `src/game/region_store.h`, `src/game/region_store.c`
- Create: `tests/test_region_store.c`
- Modify: `tests/run.ps1`, `tests/run.sh`

**Interfaces:**
- `RegionStatus` is `REGION_OK`, `REGION_MISSING`, `REGION_PENDING`, `REGION_CORRUPT`, `REGION_IO_ERROR` or `REGION_INVALID`; `RegionStore` owns one region handle and a decoded 256-entry index. `region_store_open(root, rx, rz, &store)` and `region_store_close(store)` return explicit status. `World` retains at most one open region store at a time and closes/reopens it when the streaming job changes region.
- The fixed on-disk header uses explicit little-endian fields and magic/version `MNRG`; each index entry has two 32-byte slots with sequence, 64-bit payload offset, stored length, flags, record checksum and slot checksum.
- Each column record has a fixed directory for eight 16³ sections plus bounded furnace records keyed by global block coordinates. Every section stores blocks and metadata with RLE; if encoded data is not smaller than its raw 8 KiB pair, store it raw. The index record checksum covers the fixed record header/directory; each section has its own payload checksum, so one stream step validates only the section it reads.
- `region_store_read_section(store, local_x, local_z, section_y, blocks_4096, meta_4096)` reads/verifies exactly one section; the column stays unavailable until all eight sections validate.
- If a selected index slot references a corrupt section, the reader tries the older valid slot for that column/section. If both fail, return `REGION_CORRUPT` and never regenerate over the entry. `region_store_read_furnaces` validates the bounded entity payload after all eight sections.
- Dirty writes are incremental: `region_store_begin_write_column(store, local_x, local_z)` appends a record prefix; `region_store_write_section(store, section_y, blocks_4096, meta_4096)` writes one encoded section per call; `region_store_write_furnaces(store, records, count)` appends the bounded entity payload; and `region_store_commit_write_column(store)` backpatches the directory, syncs payload, then publishes/syncs the inactive index slot. A partial record is unreachable after restart.

```c
for (int sy = 0; sy < 8; ++sy)
    assert(region_store_read_section(store, lx, lz, sy, blocks[sy], meta[sy]) == REGION_OK);
```

- [ ] **Step 1: Add codec round-trip and corruption tests**

In `tests/test_region_store.c`, use `uint8_t blocks[8][4096]` and `meta[8][4096]` to write an all-air column, a column with repeated IDs, a worst-case alternating block/meta pattern that triggers raw fallback, and sparse metadata. Read all eight sections after reopen and verify exact bytes. Truncate one section and flip a payload byte; assert that section returns corruption rather than air.

```c
assert(region_store_begin_write_column(store, lx, lz) == REGION_OK);
for (int sy = 0; sy < 8; ++sy) {
    size_t offset = (size_t)sy * 4096;
    assert(region_store_write_section(store, sy, blocks + offset,
                                      meta + offset) == REGION_OK);
}
assert(region_store_write_furnaces(store, NULL, 0) == REGION_OK);
assert(region_store_commit_write_column(store) == REGION_OK);
```

- [ ] **Step 2: Add index recovery and write-failure cases**

Write the same local chunk twice and reopen; assert the higher sequence is returned. Corrupt the newer index slot and assert the earlier valid slot is selected. Corrupt one section referenced by the newer slot and assert that section falls back to the older slot. Create a directory at the would-be region filename; assert write returns I/O failure and does not report success.

- [ ] **Step 3: Run the new region-store tests and observe missing API/codec failures**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: region tests fail to compile until the record/index API exists, then fail on round-trip/recovery until implemented.

- [ ] **Step 4: Implement bounded section encoding and alternating index commits**

Serialize fields explicitly rather than writing C structs with ABI padding. For updates: append the complete payload; `fflush` and sync; write the inactive index slot; `fflush` and sync again. Read chooses the newest slot whose slot checksum and referenced record checksum both validate. Keep the prior slot untouched. Treat absent region/entry as “generate from seed”; treat corrupt/I/O failure as an error. Do not silently regenerate a corrupt indexed record.

```text
append record prefix → append section N per stream step → write directory
→ sync payload → write inactive index slot → sync index → clear DIRTY
```

- [ ] **Step 5: Implement region compaction with atomic replacement**

Count bytes occupied by obsolete records. When they exceed half the file, copy only live records and both valid index slots to a sibling `.tmp`, sync it, validate the rebuilt header/index/payloads, then use the existing durable replacement helper. On any failure keep the old file and return an error. Add a test with multiple rewrites that compacts and reopens the latest values.

- [ ] **Step 6: Re-run region tests and host suite**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: missing entries, raw/RLE records, fallback index selection, compaction and I/O failure behavior all pass.

### Task 3: Add the 25-column cache and incremental stream queue

**Files:**
- Modify: `src/game/world.h`, `src/game/world.c`
- Modify: `tests/test_world.c`

**Interfaces:**
- `WorldGenerateSectionFn` has signature `int (*)(void *context, uint32_t seed, uint32_t version, int chunk_x, int section_y, int chunk_z, uint8_t blocks[4096], uint8_t meta[4096])`; zero means success and nonzero means generation error. `WorldConfig` carries save root, seed, generator version, callback and context. `world_create(const WorldConfig *, World **out)` allocates a 5×5 pool; `world_destroy(World *)` releases it.
- `world_request_window(World *, int center_chunk_x, int center_chunk_z)` queues needed columns in deterministic near-first order.
- `world_stream_step(World *)` performs at most one 16³ section read, generation, compression or write per call; bounded furnace payload write, record-directory/index publication and one compaction record are separate bounded operations. It returns `WorldStepResult`; it never sleeps or processes an entire window/column in one call.
- `world_get_block` uses the 5×5 direct window table; ray traversal does not scan all slots.

- [ ] **Step 1: Add cache-state and per-step progress tests**

Use a temporary directory and a test generator that fills one requested section at a time with a deterministic flat floor. Assert a 5×5 request has exactly 25 resident columns when ready, a single `world_stream_step` advances no more than one section, and queries distinguish loaded, unloaded and outside cells. Test code observes the callback count; do not add a production-only debug counter.

```c
const int before = generator_calls;
WorldStepResult result = world_stream_step(world);
assert(result == WORLD_STEP_PENDING || result == WORLD_STEP_READY);
assert(generator_calls - before <= 1);
```

- [ ] **Step 2: Run tests and verify the step budget fails before the queue exists**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: cache/progress assertions fail until the queue and slot table are implemented.

- [ ] **Step 3: Implement fixed slots, direct lookup, and nearest-first work**

Allocate exactly 25 columns for the default configuration. Map block X/Z to a window slot in O(1) using the window origin and chunk-local coordinates. Shift the window origin near finite world edges so it remains inside chunk coordinates 0–53. Queue missing columns; load saved region records or invoke a temporary flat test generator for absent records. Process one vertical section per call. Keep 7×7 disabled in production configuration.

```c
int wx = center_chunk_x - 2;
int wz = center_chunk_z - 2;
if (wx < 0) wx = 0;
if (wz < 0) wz = 0;
if (wx > WORLD_CHUNKS_X - WORLD_CACHE_SIDE)
    wx = WORLD_CHUNKS_X - WORLD_CACHE_SIDE;
if (wz > WORLD_CHUNKS_Z - WORLD_CACHE_SIDE)
    wz = WORLD_CHUNKS_Z - WORLD_CACHE_SIDE;
slot = (chunk_z - wz) * WORLD_CACHE_SIDE + (chunk_x - wx);
```

- [ ] **Step 4: Preserve dirty data on eviction failure**

Add a test that edits a block, makes the next region write fail, requests a window that would evict it, and asserts the column remains resident and dirty. Restore the test path, process eviction again, and assert the column becomes evictable only after successful flush.

- [ ] **Step 5: Re-run cache tests**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: pool count, incremental section budget, direct lookup, and dirty-eviction behavior pass.

### Task 4: Move game, renderer, furnace, and test code onto world accessors

**Files:**
- Modify: `src/game/game.h`, `src/game/game.c`
- Modify: `src/renderer/voxel_renderer.c`
- Modify: `tests/test_game.c`, `tests/test_renderer.c`, `tests/render_preview.c`, `tests/render_demo_scene.c`
- Modify: `tests/render-preview.ps1`, `tests/render-demo.ps1` (link world/cache/store sources and keep scene edits on accessors)
- Modify: all four build lists in `build.ps1`, `scripts/build.sh`, `tests/run.ps1`, `tests/run.sh`

**Interfaces:**
- `Game` owns `World *world`; `game_block` delegates to `world_get_block`; add `WorldAccess game_set_block(Game *, int x, int y, int z, uint8_t id)` and `WorldAccess game_set_meta(Game *, int x, int y, int z, uint8_t value)` wrappers for edits and host scenes.
- Furnaces store global `x/y/z` instead of flat `block_index`; lookup/removal takes global coordinates and persists inside the containing column. Fuel/cook changes mark that column dirty. `Game.items[ITEM_ENTITY_LIMIT]` remains a bounded world-level pool of global positions.
- Renderer recognizes `BLOCK_UNLOADED` as an opaque streaming boundary/fog stop, never samples it as atlas tile 255, and returns to normal DDA when a loaded column begins.

- [ ] **Step 1: Convert deterministic test scene writes to accessor calls**

Replace `flat_arena`'s whole-world fill with the deterministic flat section callback and edit only the test's loaded chunks. Change save fixtures, renderer preview and all direct test writes from `game.blocks[idx]`/`game.meta[idx]` to `game_set_block`/`game_set_meta`; preview programs pump streaming to ready before drawing. Replace whole-map scans with bounded sample/chunk tests; no test may allocate or iterate `WORLD_VOLUME`.

```c
CHECK(game_set_block(&game, 15, 40, 8, BLOCK_STONE) == WORLD_ACCESS_OK);
CHECK(game_set_meta(&game, 15, 40, 8, 3) == WORLD_ACCESS_OK);
```

- [ ] **Step 2: Refactor game reads and edits behind `game_block`/setters**

Replace direct reads/writes in `game.c`, including terrain/interactions and furnace block changes. Convert furnace records to coordinates before removing the old linear `index_of` mapping. Mark chunks dirty only through the setters.

- [ ] **Step 3: Refactor the DDA hot path and AO neighbor reads**

At ray origin, resolve the loaded column pointer once. Keep section/local flat-cell stepping within a 16×16×16 section and update the cached pointer only when the DDA crosses a horizontal chunk boundary. For AO, use accessor reads with a direct slot lookup. If any read returns `UNLOADED`, stop the ray with haze; if it returns `OUTSIDE`, stop at the finite world boundary. Do not allocate or search a linked list in the pixel loop.

```c
if (world_resolve_column(world, chunk_x, chunk_z, &view) != WORLD_ACCESS_OK)
    return trace_streaming_boundary(ray);
```

- [ ] **Step 4: Compile and run all host checks**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: existing collision, mining, crafting, furnace, renderer and input tests pass against accessor-backed chunks.

- [ ] **Step 5: Compare the 240p host renderer baseline**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\benchmark-renderer.ps1`

Record median and P95 beside the existing baseline in `docs/PERFORMANCE.md`. Optimize any linear slot search or repeated file/region lookup before proceeding. Host numbers are only a regression signal, not Nano FPS evidence.

### Task 5: Introduce MNR2 `world.dat`, dirty flush, and first-run policy

**Files:**
- Modify: `src/game/save.c`, `src/game/game.c`, `src/game/game.h`, `src/main.c`
- Modify: `tests/test_game.c`, `tests/test_world.c`, `tests/run.ps1`, `tests/run.sh`
- Modify: `docs/MEMORY.md`, `docs/ARCHITECTURE.md`, `docs/LIMITATIONS.md`

**Interfaces:**
- Keep public `game_save`, `game_load`, and `game_has_save`; they now operate only on MNR2 `world.dat` plus region store. Settings remain `minenano.cfg`.
- Add `GameSaveProbe game_probe_save(void)` with `SAVE_PROBE_MISSING`, `SAVE_PROBE_VALID`, `SAVE_PROBE_CORRUPT`, `SAVE_PROBE_IO_ERROR`. Startup creates a new world only for `MISSING`; corrupt/I/O cases show an error and preserve existing files.
- `game_save(Game *)` queues a full/manual save and returns whether it was accepted; autosave queues dirty chunks only. `SaveProgress game_save_progress(const Game *)` returns `SAVE_IDLE`, `SAVE_PENDING`, `SAVE_COMPLETE` or `SAVE_ERROR`. `game_load(Game *)` reads the small global manifest and requests the initial chunk window; `WorldStepResult game_load_progress(const Game *)` stays pending until the first 5×5 window is ready and spawn recovery has run.
- Add explicit `STATUS_LOADING` and `STATUS_SAVING` presentation states; corrupt region data and write failure retain the visible save/load error path.
- MNR2 global metadata contains dimensions, seed, generator version, player pose/yaw/pitch, day phase, inventory/materials/tools, bounded drops and checksum. Region records contain blocks, metadata and coordinate-based furnaces.
- `int world_flush_dirty(World *, int all)` queues the requested section writes; `WorldStepResult world_flush_progress(const World *)` reaches ready only after all requested records and global metadata are durable. A failed column remains dirty.

- [ ] **Step 1: Add MNR2 metadata and save/load round-trip cases**

Save and reload a world with a changed block at global `(256, 32, 255)`, nonzero metadata, a furnace at a region edge, a drop, player state and day phase. Drain `game_world_stream_step` until save completes, destroy the game, load the manifest into a fresh instance, pump until the spawn neighborhood is ready, then assert exact restoration.

```c
CHECK(game_set_block(&game, 256, 32, 255, BLOCK_GOLD_ORE) == WORLD_ACCESS_OK);
CHECK(game_set_meta(&game, 256, 32, 255, 7) == WORLD_ACCESS_OK);
CHECK(game_save(&game));
while (game_save_progress(&game) == SAVE_PENDING)
    (void)game_world_stream_step(&game);
```

- [ ] **Step 2: Add the v12 no-import preservation case**

Create `minenano-save.dat` with a known v12 marker byte sequence but no `world.dat`. Assert `game_probe_save()` returns `SAVE_PROBE_MISSING`, first-run initialization creates MNR2 separately, the UI reports the legacy save was kept but not imported, and the original v12 file remains byte-for-byte identical. Remove the existing v5–v10 migration expectations from `tests/test_game.c`; replace them with legacy-marker cases that prove all old formats remain untouched and are never parsed.

- [ ] **Step 3: Run the save tests and observe the MNR2 failure**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: round-trip checks fail until the MNR2 manifest and region calls are connected.

- [ ] **Step 4: Replace v12 full-world serialization with MNR2 global metadata**

Write `world.dat` to a temporary sibling with magic `MNR2`, version, dimensions `864/128/864`, seed, generator version, player/survival/inventory fields, bounded global drops, and checksum. Sync then durably replace. Do not attempt to parse v12 or older legacy formats and do not remove `minenano-save.dat`. Keep preferences serialization independent.

On first-run creation, atomically publish the new seed and world metadata before allowing gameplay; region columns can remain absent and regenerate from that saved seed.

```text
world.dat.tmp → encode fields + checksum → fflush/fsync → durable replace → world.dat
```

- [ ] **Step 5: Wire autosave, manual save, exit, and error UI to dirty flushing**

Autosave enqueues dirty columns only. Manual Save and normal exit flush all resident dirty columns before publishing `world.dat`. A failed flush leaves dirty flags set, keeps the chunk loaded and displays the existing save-failed status. Block setters never call file I/O. The main loop advances save work incrementally while showing `SAVING`; normal exit waits for completion before freeing the game.

- [ ] **Step 6: Run host tests and the ARM build**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1`

Expected: MNR2 round-trip/no-import checks and the ARMv7 static build pass; OPK packaging follows after world traversal validation.

### Task 6: Connect incremental streaming, loading feedback, and boundary traversal

**Files:**
- Modify: `src/game/game.c`, `src/game/game.h`, `src/main.c`, `src/renderer/voxel_renderer.c`
- Modify: `tests/test_world.c`, `tests/test_game.c`, `tests/run.ps1`, `tests/run.sh`
- Modify: `docs/TESTING.md`, `docs/PERFORMANCE.md`

**Interfaces:**
- `game_world_stream_step(Game *)` delegates one bounded world-stream operation and publishes ready/pending/error state for HUD/boot overlay.
- `game_init`, `game_new_world` and `game_load` request the spawn-centered 5×5 window. `game_load_progress` becomes ready only after the saved player's section and collision neighborhood are loaded and the shared safe-pose recovery from Plan 1 has run.
- Horizontal movement requests the next window before entering an unloaded chunk. The target chunk becomes traversable only after its required sections are loaded.

- [ ] **Step 1: Add cross-chunk and cross-region round-trip tests**

With the fixed 5×5 test cache and deterministic test generator, edit blocks at X 15/16 and 255/256, walk the simulated player in both directions across both boundaries, force dirty eviction/reload, save, destroy and reopen the game. Assert every block/meta value is unchanged and that the player never enters `UNLOADED` space. Move a saved drop into an unloaded column and assert its position/velocity stop changing until that column is loaded again.

```c
for (int x = 15; x <= 16; ++x)
    CHECK(game_block(&game, x, 32, 8) == expected[x - 15]);
```

- [ ] **Step 2: Add incremental-frame budget checks**

Call `game_world_stream_step` once per simulated frame while moving toward an unloaded edge. Assert no call processes more than one 16³ section, movement remains inside loaded columns, and pending state clears after the queued sections finish.

- [ ] **Step 3: Run the new traversal checks and confirm they fail before integration**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: the initial store/cache checks pass, but game traversal and loading-state assertions fail until the game loop uses the queue.

- [ ] **Step 4: Integrate the queue without a worker thread**

Advance one section operation from the fixed-step loop. Queue the first 5×5 under the boot screen; during play, prefetch the next movement-side ring. Freeze movement at the loaded boundary while work is pending, display a compact `LOADING` indicator, and resume when the destination chunk is ready. Never sleep, scan, generate, decompress or write an entire ring in one frame.

```c
WorldStepResult stream = game_world_stream_step(game);
if (stream == WORLD_STEP_PENDING && movement_enters_unloaded_column(game, input))
    hold_horizontal_motion(game);
```

During boot/load, keep drawing the existing framebuffer with a small loading indicator while the main loop calls `game_world_stream_step`. Manual save similarly shows progress; an exit request keeps servicing the queue until save completes or reaches an explicit error. Do not block inside `game_load`, `game_save`, or the frame loop with a whole-window operation.

- [ ] **Step 5: Enforce finite world edges and absent-chunk behavior**

Treat global coordinates outside 0..863/0..127 as `OUTSIDE`; prevent player movement and block placement beyond horizontal bounds. For `UNLOADED`, reject mining/placing and stop renderer rays at haze. Only missing, valid in-bounds MNR2 entries invoke generation.

- [ ] **Step 6: Re-run acceptance tests, profile, and produce the traversal build**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\benchmark-renderer.ps1`

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\build-opk.ps1`

Expected: both block and region boundaries survive travel/save/restart, no missing column acts as air, chunk RAM stays 25 columns, renderer timing is recorded, and the OPK checksum is verified. The 7×7 option remains disabled pending a real Nano benchmark.

### Task 7: Finish save fault cases and documentation

**Files:**
- Modify: `tests/test_region_store.c`, `tests/test_world.c`, `tests/test_game.c`
- Modify: `README.md`, `ROADMAP.md`, `docs/ARCHITECTURE.md`, `docs/MEMORY.md`, `docs/PERFORMANCE.md`, `docs/LIMITATIONS.md`, `docs/BUILD.md`, `docs/TESTING.md`

- [ ] **Step 1: Exercise interrupted writes and low-storage behavior**

Use a region fixture with a valid old slot and a truncated newer record/index. Assert reopening returns the prior valid chunk and that runtime write failure leaves edited memory resident and dirty. Assert corrupted indexed chunks display an error and are not regenerated over.

```c
assert(world_stream_step(world) == WORLD_STEP_ERROR);
assert(world_get_chunk_state(world, chunk_x, chunk_z) == WORLD_CHUNK_DIRTY);
```

- [ ] **Step 2: Re-run full host suite and release verification**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\build-opk.ps1`

Expected: all host tests, ARM ELF, region/store packaging checks and SHA-256 verification pass.

- [ ] **Step 3: Record measured host data and remaining device gate**

Document exact cache bytes, startup/section-load time, dirty-flush time, median/P95 renderer times, and that RG Nano storage latency, RAM and FPS still require physical verification. State that 7×7 remains experimental and disabled until that measurement.

## Workspace constraint

The current sandbox permits project-file writes but denies writes to `.git/index`; leave pre-existing edits untouched and do not stage or commit files unless a later workspace grants Git write access.
