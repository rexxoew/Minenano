# Minenano Spawn and Mining Feedback Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use `superpowers:subagent-driven-development` (recommended) or `superpowers:executing-plans` to implement this plan task-by-task. Steps use checkbox syntax for tracking.

**Goal:** Recover safely from embedded saved player positions and make block mining visibly readable with progressive cracks and a small burst of texture-matched debris.

**Architecture:** Keep spawn validation in the game simulation and make it work for new worlds, loaded worlds, and respawn. Keep particles as a fixed, transient pool in `Game`; successful block removal emits them, and the software renderer projects and occludes them while sampling their color from the existing atlas.

**Tech Stack:** C11, existing Zig host compiler scripts, Python atlas generator, framebuffer software raycaster, ARMv7 musl build.

**Spec:** [`docs/superpowers/specs/2026-09-24-minenano-streaming-world-design.md`](../specs/2026-09-24-minenano-streaming-world-design.md)

## Global Constraints

- RG Nano target stays ARMv7 Cortex-A7, 64 MB RAM, 240×240 display, software rendering.
- Keep the particle pool fixed-size; do not allocate memory per break or save particle state.
- Preserve current save v12 fields; transient visual state is never serialized.
- Use original 16×16 atlas artwork inspired by Beta-era pixel art; do not copy Minecraft assets.
- Do not change chunk/world dimensions in this milestone; MNR2 streaming is a later plan.

## Review Focus

1. A save position inside a solid block or without safe footing is recovered; a valid midair/supported saved position is preserved.
2. The full 0.22-block-radius player footprint and 1.80-block body are checked, including low ceilings and tree canopies.
3. Break effects occur only after a block is actually removed; rejected mining, tool-tier failures that leave blocks intact, and furnace-capacity refusal emit none.
4. Crack masks remain transparent off the fissures and coverage increases monotonically over all ten mining stages.
5. Particles stay bounded, stop aging while gameplay is paused, remain short-lived, and are hidden behind nearer solid blocks.

---

### Task 1: Recover invalid saved player poses

**Files:**
- Modify: `src/game/game.c` (`find_spawn`, `game_new_world`, `game_damage`, `game_load` integration point)
- Modify: `tests/test_game.c` (save/load and collision cases)

**Interfaces:**
- Consumes: current `game_block`, `clear_player_at`, `player_support_surface`, and `find_spawn` helpers.
- Produces: one internal `player_pose_is_safe(const Game *, float x, float y, float z)` predicate and `find_spawn_near(const Game *, float origin_x, float origin_z, float *x, float *z, int *feet_y)` search. A safe saved pose is kept; an invalid one is moved to the closest supported clear surface, then the existing centre search is the fallback.

- [ ] **Step 1: Add the failing load-recovery case**

In `tests/test_game.c`, create a generated game, place a stone block through the saved player's head/body, set `grounded = 1` and zero vertical velocity, call `game_save`, then load into a second `Game`. Assert the loaded position changed and the AABB has no solid overlap. Also save a valid pose and assert all three coordinates remain unchanged after load.

```c
CHECK(game_save(&source));
CHECK(game_load(&loaded));
CHECK(test_player_pose_clear(&loaded));
CHECK(loaded.player.x != saved_x || loaded.player.y != saved_y ||
      loaded.player.z != saved_z);
```

Implement `test_player_pose_clear` in `tests/test_game.c` by iterating the player's four footprint corners and body-height cells through `game_block`; keep it test-only.

- [ ] **Step 2: Run the existing host suite and observe the failure**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: the new embedded-pose assertion fails because v12 loading currently validates numeric bounds only.

- [ ] **Step 3: Implement a shared safe-pose predicate and recovery search**

Check every block intersected by the four horizontal footprint corners from feet to `feet + PLAYER_HEIGHT`; for grounded poses also require support immediately beneath the footprint. In `game_load`, assign validated world data and player fields first, then recover only if this predicate fails. Search outward from the saved X/Z on dry solid surfaces with clearance, then call the deterministic centre spawn fallback. Route death respawn through the same helper. Do not reset inventory, seed, world blocks, drops, health/food defaults, or time as part of relocation.

```c
static int player_pose_is_safe(const Game *g, float x, float y, float z) {
    return clear_player_at(g, x, y, z) &&
           (!g->grounded || player_support_surface(g, x, y, z));
}
```

- [ ] **Step 4: Re-run the host suite**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: the embedded save loads at a clear supported position; the valid save retains its pose; existing tree, cave, step and save checks pass.

- [ ] **Step 5: Inspect the focused diff**

Run: `git diff -- src/game/game.c tests/test_game.c`

Expected: only spawn validation, recovery wiring and its tests are present in this task's diff.

### Task 2: Make the ten crack stages legible and progressive

**Files:**
- Modify: `scripts/generate_texture_atlas.py` (`CRACK_TILES`, `special_color`, crack alpha handling)
- Create: `tests/test_texture_atlas.py`
- Modify: `tests/run.ps1`, `tests/run.sh` (invoke the Python atlas test)
- Regenerate: `assets/minenano-atlas.ppm`

**Interfaces:**
- Consumes: tile IDs 112–121 and the current `alpha_for(tile, x, y, rgb)` / `special_color(tile, x, y, base, noise)` pipeline.
- Produces: ten 16×16 transparent masks with a shared branching crack skeleton; later stages reveal additional branches and thicken existing branches without replacing the block texture background.

- [ ] **Step 1: Add failing coverage tests for crack masks**

In `tests/test_texture_atlas.py`, count pixels where `alpha_for` returns 255 for all 16×16 pixels of tiles 112–121. Assert every later stage has at least as many crack pixels as the prior stage, stage 0 has 1–25 pixels, stage 9 has at least 64, and every pixel outside `crack_mask` has alpha 0.

```python
coverage = []
for tile in range(112, 122):
    coverage.append(sum(alpha_for(tile, x, y,
                                  special_color(tile, x, y, (0, 0, 0), 0)) == 255
                        for y in range(16) for x in range(16)))
assert all(a <= b for a, b in zip(coverage, coverage[1:]))
assert 1 <= coverage[0] <= 25 and coverage[-1] >= 64
```

Import `alpha_for` and `special_color` from `scripts/generate_texture_atlas.py`; each crack tile's `special_color` result is the RGB pixel passed into its existing alpha pipeline.

- [ ] **Step 2: Run the focused Python test**

Run: `python tests/test_texture_atlas.py`

Expected: the monotonic coverage assertion fails against the current unrelated per-stage modulo patterns.

- [ ] **Step 3: Generate crack masks from one deterministic topology**

Replace the current stage-dependent unrelated modulo lines with `crack_mask(stage, x, y)`, built from a shared fixed set of 16×16 branching paths rooted near the face centre. Reveal paths by stage, then widen selected path pixels for the final stages. Make `alpha_for` return 255 exactly where `crack_mask` is true and 0 elsewhere; `special_color` returns dark crack RGB on the same mask and black for the transparent field. This avoids inferring alpha from RGB darkness. Keep each tile exactly 16×16 and retain all atlas IDs.

```python
visible_paths = [path for path in CRACK_PATHS if path.reveal_stage <= stage]
crack_pixels = {(x, y) for path in visible_paths for x, y in path.pixels}
return (x, y) in widen_for_stage(crack_pixels, stage)
```

- [ ] **Step 4: Run the atlas test and regenerate the asset**

Run: `python tests/test_texture_atlas.py`

Run: `python scripts/generate_texture_atlas.py`

Expected: all ten coverage checks pass, atlas dimensions remain 128×256 RGBA, and the P7 file is regenerated from the source generator.

### Task 3: Emit bounded debris on successful block removal

**Files:**
- Modify: `src/game/game.h` (`BreakParticle`, pool limit and `Game` field)
- Modify: `src/game/game.c` (particle lifetime update and successful-break emission)
- Modify: `src/renderer/voxel_renderer.c` (projection, texture-color sampling and occlusion)
- Modify: `tests/test_game.c`, `tests/test_renderer.c`

**Interfaces:**
- Produces: `#define BREAK_PARTICLE_LIMIT 16` and `BreakParticle { float x,y,z,vx,vy,vz,age,lifetime; uint8_t block_id,alive; }`; `Game` stores `BreakParticle break_particles[BREAK_PARTICLE_LIMIT]`. `game_update` advances the pool. `interact` calls an internal emitter only after writing `BLOCK_AIR` for a successful break. The renderer draws the pool immediately before HUD overlays.
- Consumes: block ID and global hit coordinates; the renderer uses `tile_for_block` / `atlas_sample` to choose deterministic texels from that block's tile.

- [ ] **Step 1: Add tests that distinguish successful and rejected breaks**

In `tests/test_game.c`, break an instantly-mined plant and assert one or more particles are alive with that block ID. Attempt an under-tier ore break and a furnace break refused for full inventory; assert particle count does not increase. Emit more than 16 successful breaks and assert the pool never exceeds 16. Advance simulation past the maximum lifetime and assert every slot is inactive; hold the pool through pause and inventory frames and assert particle ages do not change.

```c
for (int step = 0; step < 500; ++step) {
    game_update(&game, INPUT_BREAK, step == 0 ? INPUT_BREAK : 0, 0.05f);
    if (game_block(&game, hit_x, hit_y, hit_z) == BLOCK_AIR) {
        CHECK(count_live_break_particles(&game) > 0);
        break;
    }
}
```

The test drives the public `game_update` input path; `interact` is `static` and remains private to `game.c`.

- [ ] **Step 2: Run the host suite and observe the missing effect**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: the new particle assertions fail to compile until the pool exists, then fail until successful-break emission and aging are implemented.

- [ ] **Step 3: Implement fixed-pool emission and aging**

Use a deterministic hash of world seed, block coordinates, `changed_blocks`, and particle slot to assign small bounded velocities and atlas sample coordinates. Give fragments a short lifetime, apply a small gravity term, and recycle expired slots. Never call `malloc` in the break path. Emit in both successful removal paths, including stone broken without the required pickaxe; do not emit on any early return.

```c
if (remove_block_succeeded) {
    emit_break_particles(g, block_id, hit_x, hit_y, hit_z);
}
```

- [ ] **Step 4: Draw particles as pixel fragments with depth checks**

Project each live global position through the same camera basis as the world. Skip particles behind the camera or outside the framebuffer. Cast one visibility ray per particle and hide it if a solid hit is nearer than the particle. Draw a 1–2 pixel square from the atlas color belonging to its `block_id`; draw before the HUD. Pause menu/inventory states do not advance particle ages.

- [ ] **Step 5: Assert deterministic renderer output**

In `tests/test_renderer.c`, render the same game/particle state twice and compare the framebuffer hash. Render a state with particles and assert its hash differs from the no-particle scene. Add a solid wall between camera and particle and assert the hidden-particle frame matches the equivalent no-particle frame.

- [ ] **Step 6: Re-run the host suite**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Expected: game particle lifecycle and renderer visibility/determinism assertions pass.

### Task 4: Add an inspectable 240×240 mining preview and release build

**Files:**
- Modify: `tests/render_preview.c` (a deterministic `mining` overlay scene)
- Modify: `tests/render-preview.ps1` (allow `Overlay = 'mining'`)
- Modify: `docs/CHANGELOG.md`, `docs/TESTING.md`, `docs/LIMITATIONS.md`
- Build: `dist/minenano.opk`, `dist/SHA256SUMS.txt`

**Interfaces:**
- Consumes: updated atlas and the renderer's mining/particle draw path.
- Produces: repeatable 240×240 capture command: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\render-preview.ps1 -OutputName minenano-mining -Overlay mining`.

- [ ] **Step 1: Add the mining overlay preview mode**

Construct a small deterministic block face in front of the camera, set target coordinates, `mining_progress = 0.8f`, and seed several live particles. Do not alter the default preview or generated gameplay world.

```powershell
render-preview.ps1 -OutputName minenano-mining -Overlay mining
```

- [ ] **Step 2: Generate and inspect the preview**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\render-preview.ps1 -OutputName minenano-mining -Overlay mining`

Expected: `build/minenano-mining.png` clearly shows a recognizable original block texture, progressive dark fissures, and a few visible pixel fragments at native display scale.

- [ ] **Step 3: Run the full host suite and build the OPK**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File .\build-opk.ps1`

Expected: host checks pass; OPK verification reports ARMv7 executable, RGBA atlas and matching SHA-256. This does not count as a physical Nano test.

- [ ] **Step 4: Update project notes**

Record the spawn recovery, crack stages, pool limit, preview path and the fact that the Nano performance pass remains pending in the listed docs.

## Workspace constraint

The current sandbox permits project-file writes but denies writes to `.git/index`; leave all pre-existing edits untouched and do not stage or commit files unless a later workspace grants Git write access.
