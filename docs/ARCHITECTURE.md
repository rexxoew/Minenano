# Architecture

Minenano separates its systems into modular layers designed for zero external dependencies and minimal CPU/RAM footprint on the Anbernic RG Nano:

```
+--------------------------------------------------------------+
|                     Linux OS / evdev / fb0                   |
+--------------------------------------------------------------+
                               |
                               v
+------------------+  +-------------------+  +---------------------------+
|  src/main.c      |  | src/platform/     |  | src/game/                 |
|  Fixed-step loop |  | rg_nano/fbdev.c   |  | save.c  (MNR2 world.dat)  |
|  Frame limiter   |  | Framebuffer mmap  |  | region_store.c (r.*.mnr)  |
|  Adaptive res    |  | RGB565 fast-path  |  | world.c (5x5 chunk cache) |
|  Input polling   |  | rg_nano/input_events | | worldgen.c (terrain)   |
|  Firmware guard  |  | input_map.c       |  | mobs.c (24-slot pool)     |
|                  |  |                   |  | shapes.c (block boxes)    |
+------------------+  +-------------------+  +---------------------------+
        |                      ^                      ^
        v                      |                      |
+--------------------------------------------------------------+
|                       src/game/game.c                        |
|  - Finite 864 x 864 x 128 world, addressed by global coords  |
|  - Simulation, collision, mining, crafting, furnaces         |
|  - Leading-edge collision & 1-block step-up                  |
|  - Clearance checks (low ceiling & cave overhangs)           |
|  - Non-solid fluid water, eye-level detection                |
|  - Raycast targeting, hold-to-mine and hold-to-place         |
|  - Spawn/pose recovery, break particles, autosave            |
|  - Pause menu state machine, persisted settings              |
|  - Mob wiring: spawn cadence, world callbacks, the swing     |
+--------------------------------------------------------------+
                               |
                               v
+--------------------------------------------------------------+
|                 src/renderer/voxel_renderer.c                |
|  - Runtime internal resolution (native 240x240 default)      |
|  - Fast path: renders straight into the framebuffer          |
|  - DDA raycaster with an incremental cell index              |
|  - Phase-prepared sky palette and six-face light             |
|  - Pixel clouds, sun/moon and stars on sky-ray misses         |
|  - 128x256 RGBA atlas (PAM P7, cutout + crack tiles), light tables |
|  - Navigable pause menu, inventory overlay, hotbar strip     |
|  - Mob billboards over the world, under every panel          |
+--------------------------------------------------------------+
```

## Module Descriptions

1. **Simulation & Physics (`src/game/game.c`):**
   - `game_alloc` creates the world layer (a 25-column chunk cache, roughly
     1.6 MiB) instead of a full-map array and resets the player state;
     `game_init` connects the generator, and `game_new_world` re-seeds the
     world and requests the spawn window. Nothing allocates the whole map.
   - Terrain comes from `worldgen.c` through the streaming queue, so `game.c`
     holds no generation noise. Reads and writes go through `game_block` /
     `game_set_block` / `game_set_meta`, which delegate to the world layer.
   - Mobs are **not** simulated here. `mobs.c` owns the pool (24 slots, no
     allocation, no `rand()`), the spawn ring and the AI; this layer owns what
     the simulation cannot see — the light volume (`mobs_light_at`), the
     surface a body stands on (`mobs_ground_y`), the damage door
     (`game_damage`) and the line of sight that keeps a swing honest
     (`game_line_of_sight`). `game.mobs_enabled` is the single switch, set by
     `src/main.c` and left off by every host suite.
   - `find_spawn` spirals out from the map centre for a dry, supported, open
     column with two blocks of headroom; `game_recover_player_pose` reuses the
     same clearance test after a load or a death to move an embedded or
     unsupported saved pose to the nearest safe surface.
   - Movement evaluates the leading bounding box edge (`nx ± 0.22f`) to allow a
     smooth one-block step while refusing a two-block ledge without jumping, and
     `clear_player_at` guards the body volume against low ceilings and overhangs.
   - `BLOCK_WATER` is not solid: it resists movement, allows swimming, and is
     detected at the feet, waist and eye so the renderer can tint the screen.
   - Breaking and placing are **separate functions with separate contracts**.
     `break_target` returns nothing: a broken block is its own feedback (it
     disappears, and the crack overlay makes the wait visible). `place_target`
     returns an `InteractResult` — `NO_TARGET`, `BLOCKED` (the player's own
     body), `NO_STOCK` (survival, empty stack), `REFUSED` (occupied, outside
     the world, not placeable) — because a block that never appears is
     invisible without one. `placement_status` is the single mapping from that
     result to the toast, and `game_update` announces a refusal once per press
     (a held button repeats every 0.22 s and must not repeat the sentence).
   - `game_notify` / `game_notify_for` are the only writers of the status
     toast; `game_status_is_bad` is the only list of which messages are
     failures, and both the in-game HUD and the title screen read it.
   - `game_update` also owns the pause-menu state machine, the autosave timer and
     the expiry of the transient status toast.

2. **World layer (`src/game/world.c`, `src/game/worldgen.c`):**
   - `World` owns a fixed pool of 25 chunk columns (5x5 window), a scratch
     buffer and an incremental work queue. `world_request_window` shifts the
     window origin inside the 0–53 chunk range, but **defers** the shift while
     any resident column is still `DIRTY`, so an unflushed edit is never
     evicted; the caller retries once the flush completes.
   - `world_stream_step` performs at most one bounded unit of work per call: a
     single 16^3 section load, generation, write, or an index publication. It
     never sleeps, scans a whole window, or starts a thread.
   - `world_get_block` / `world_set_block` / `world_get_biome` /
     `world_resolve_column` are the only block entry points. `UNLOADED` and
     `OUTSIDE` are distinct from air: reads return bedrock, writes are
     rejected and the renderer stops the ray in haze.
   - `worldgen.c` generates one section from `(seed, version, global
     coordinates)` only: 128-block relief, beaches, 3D-noise caves, depth-based
     ore veins, four biomes, deterministic trees whose crowns cross chunk
     borders, and rare tower/village anchors on a 128-block grid.
     `worldgen_block_at` is a complete single-cell oracle (terrain + trees +
     structures) that matches section generation byte for byte, which is what
     keeps chunk borders seam-free.

3. **Starting and loading a world (one owner each):**
   - `game_new_world(game, seed)` **requests** a world and returns: it re-keys
     the region layer and the distant cache, resets the player state and sets
     `needs_spawn_search`. It does not stream, and it does not choose a spawn.
     Choosing a spawn reads terrain, so it waits for the window like every
     other decision that needs resident data.
   - `game_load_progress` is the single streaming entry point. One call is one
     unit of world work plus one of distant work; when the requested window is
     resident it runs the deferred pose decision (`settle_pose_after_window`:
     the spawn search for a new world, the safe-pose recovery for a load) and
     sets `world_ready`, which is what lets physics resume. The frame loop, the
     boot/continue overlay and the save/exit drains all pump this one function;
     there is deliberately no second, "raw" streaming call, because a caller
     that pumped the world without it would leave the player at an unresolved
     pose (the two-function split used to hide exactly that).
   - Consequence: creating a world no longer blocks the frame loop for the
     whole 5x5 window. `game_init` still returns a playable world by draining
     through the same function, so a headless caller keeps its contract while
     the interactive path stays frame-by-frame.

4. **Persistence (`src/game/save.c`, `src/game/region_store.c`):**
   - **MNR2** replaces the old full-world v12 format. `world.dat` holds the
     global manifest (magic/version, 864/128/864 dimensions, seed, generator
     version, player pose, inventories, tools, bounded drops and day phase)
     with a checksum; each `r.<x>.<z>.mnr` covers 16x16 chunk columns with a
     header, a two-slot alternating index and per-section checksums, so an
     interrupted index write leaves the previous record readable.
   - Dirty columns are written incrementally, one section per stream step.
     A failed write keeps the column resident and `DIRTY` and surfaces the
     existing save-error path; it never clears the flag or drops the chunk.
   - The legacy `minenano-save.dat` (v5–v12) is left untouched and never
     parsed. `resolve_save_dir` still probes a ladder of writable directories,
     and player preferences stay in `minenano.cfg`.

5. **Software Renderer (`src/renderer/voxel_renderer.c`):**
   - Builds the camera basis (`fw`, `rt`, `up`) once per frame and walks the screen
     with an affine per-pixel ray increment.
   - `cast` resolves the resident chunk column once and indexes its contiguous
     32,768-byte payload with local coordinates, swapping the pointer only when
     the DDA crosses a horizontal chunk boundary. A ray that reaches an
     unloaded column stops in haze rather than sampling a bogus tile. The four
     per-face AO probes reuse that same resolved column, so they cost no
     out-of-line lookups except at chunk borders.
   - **Empty-section skip (FAR preset only).** A section flagged "entirely air"
     is walked as air and the ray jumps straight to the plane where it leaves
     the 16^3 box. The jump is taken only when that exit `t` is strictly ahead
     of the current `t`; otherwise the walk falls back to a single-cell step.
     The guard matters: the exit is measured from the camera origin, so an
     origin sitting exactly on a section face would otherwise compute `t = 0`,
     land back in the box it just left and cycle between two cells forever
     (regression test: 9,800 rays fired from a section corner).
   - **Detailed -> LOD1 handoff.** When the DDA resolves a column outside the
     5x5 window, the *same ray* continues in LOD1 space (position / 2, one LOD
     unit of `t` = 2 blocks), re-deriving the landing cell from the exact
     crossing point. Missing distant data renders as haze, never as sky; sky is
     reserved for leaving the finite world. `LOD1_MAX_STEPS` (384) caps the
     walk at the 112-cell cache box so a ray can always finish naturally.
   - The distant cells come from `src/game/lod.c`: a 7x7 cache of 16x64x16
     chunks of 2x2x2 cells (805,984 bytes) whose contents are derived straight
     from `(seed, version, coords)` by the pure `lod1_derive_cell`, so the
     horizon grows **without** adding detailed columns — the 25-column resident
     window is untouched.
   - **Distant occupancy skip.** Each LOD1 chunk carries four occupancy bytes,
     one per 16^3-cell section of its 16x64x16 cells, cleared the moment
     `generate_chunk` writes a non-air cell into that section. The distant DDA
     treats such a section as air and jumps to the plane where the ray leaves
     it, with the same strict-progress guard as the detailed skip. The flag can
     never go stale (a LOD1 chunk is generated once and never edited in place),
     and it is checked against the cell data by `tests/test_lod.c`, not against
     its own bookkeeping. `lod1_probe` returns the cell value and the section
     flag from one chunk lookup; asking separately cost a second resolution per
     distant step. Measured: this removes 49% of the distant steps on `relief`
     at **0 of 57,600 pixels different** (`LOD1_PERFORMANCE.md`).
   - **Shading is resolved per hit, not per probe.** `shade_hit` resolves the
     hit's own column once: a hit the detailed walk produced always resolves, a
     hit the LOD1 level produced never does. When it does not resolve there are
     no neighbours to consult, so there is no contact shading and no biome
     lookup — the plains tint is what the accessor would have returned anyway.
     Counting `UNLOADED` neighbours as solid is correct at a streaming border
     and wrong for a whole horizon; doing it there darkened every distant pixel
     by 28%, which is what made the far terrain read as a wall.
   - The internal resolution is a runtime value; when it matches the framebuffer
     the frame is written directly into the back buffer, otherwise the allocated
     scaling tables resample it.
   - **`world_ready == 0` draws the loading screen, not the world.** While a
     window streams, every unloaded cell reads as bedrock, so a world frame is
     mostly haze and cannot tell the player whether the microSD is slow or the
     process is wedged. `draw_loading_screen` shows which transition is running
     (`needs_spawn_search` → GENERATING, otherwise LOADING) and the real
     progress: `world_ready_count` out of `WORLD_CACHE_COLUMNS`.
   - `src/renderer/sky.c` prepares palette, sun/moon directions and six face
     lights once per frame. Missed rays sample the sky gradient, moving pixel
     clouds, square sun/moon and night stars; DDA hits naturally cover these
     objects, so terrain occludes the sky layer.
   - Sky, ground haze and distance fog use the same phase-driven horizon colour,
     keeping the horizon continuous even though the traversal budget is short.
     `MAX_FOG` is 1.00, so terrain at the fog distance is exactly the fog colour
     — the same value the haze path returns for unloaded data. The distant cache
     edge is therefore invisible by construction, not by coincidence.
   - Textures run to the same distance as the fog. A texture cutoff before the
     fog has swallowed the detail is itself a straight horizontal line on level
     ground, because on level ground a constant distance is a constant screen
     row.
   - Grass tops and leaves are tinted from the hit column's cached 16x16 biome
     mask (an O(1) lookup); no noise is evaluated per pixel.
   - HUD, hotbar, inventory and the pause menu are drawn with a 5x7 bitmap font
     plus 8x8 textured item icons sampled from the atlas.

6. **Framebuffer Interface (`src/platform/rg_nano/fbdev.c`):**
   - Memory-maps `/dev/fb0` and queries its geometry and channel bitfields.
   - Uses a dedicated 16-bit RGB565 fast path with bit shifts (eliminating 172,800
     integer divisions per frame), a 32-bit XRGB8888 path, and an arbitrary
     bitfield fallback.

7. **Frame Loop & Input (`src/main.c`, `src/platform/rg_nano/input_events.c`,
   `input_map.c`):**
   - Accumulates real time into fixed 1/60 s simulation steps (capped at five per
     frame), passing button edges only to the first step, so physics stays
     deterministic and a heavy frame loses frames instead of slowing time.
   - Paces the loop with the frame limiter from the settings and sleeps the
     remainder.
   - In `RENDER SIZE: AUTO` it measures the render + present time and steps the
     internal resolution along 240 / 200 / 176 / 160.
   - `main.c` polls Linux evdev nodes and owns the ioctl key snapshot. The
     host-testable `input_events.c` aggregates keys across devices, handles
     autorepeat, releases, firmware chords, disconnects and `SYN_DROPPED`
     recovery; `input_map.c` converts normalized state to game actions. Held
     state drives continuous actions while pressed edges drive menu actions.
   - Isolates firmware shortcuts (`Select + L/R`) and saves on `SIGTERM`.
   - Advances exactly one world-streaming unit per simulation step (boot, play
     and save drains), so loading, generation and dirty writes never block a
     frame. The boot/load overlay keeps drawing while the first 5x5 window
     fills, a shift waits for the dirty flush, and an exit request keeps
     servicing the queue until the save completes or errors.
