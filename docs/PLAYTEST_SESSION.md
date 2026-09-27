# Playtest session (`tests/playtest_session.c`)

Every other check in `tests/` calls game functions. This one presses buttons.

The handheld has no shell, so the only honest way to exercise a session on the
host is to drive the same chain the device does, one frame at a time:

```
evdev key events -> input_events (L tap/hold, SYN recovery)
                 -> input_map   (buttons -> INPUT_* actions)
                 -> game_update (the shipping fixed 1/60 step)
                 -> game_load_progress (one streaming unit per step)
                 -> voxel_renderer_draw (at every capture point)
```

Nothing in the session reads or writes game state to make something happen; it
only reads state to observe what happened. A flow the script cannot get through
is therefore a flow a player cannot get through.

Run it:

```
# the whole flow set, on the host
./tests/playtest_session build/tests/playtest_session.exe ...   # see tests/run.ps1
python scripts/ppm_to_png.py build/tests/playtest/playtest-first-run-04-spawn.ppm out.png
```

`tests/run.ps1` and `tests/run.sh` build and run it (scenario `all`) with
`MINENANO_SAVE_DIR` pinned to `build/tests/playtest/save`, and it fails the
suite with the number of defects it found. Captures land in
`build/tests/playtest/`. Run it by hand with
`playtest_session <atlas> <out-dir> <scenario>` where scenario is one of
`first-run`, `relaunch`, `survive`, `build`, `craft` or `all`.

## What each scenario is for

| Scenario | Player flow |
|---|---|
| `first-run` | cold start (no save): title screen, CONTINUE refused, NEW WORLD, walk, look, mine by hand, pick the drop up, quick craft, place, inventory browser, pause menu, SAVE, QUIT with confirmation |
| `relaunch` | a second launch against the save the first session wrote: probe, CONTINUE, pose and inventory |
| `survive` | a 20-block fall, a real sea (via the shared water scene), drowning, swimming up with `L+A`, death and respawn feedback |
| `build` | creative mode: one-press breaking, the whole catalog reachable in the inventory, free placement |
| `craft` | table placement, aiming at it, the recipe browser, browsing all recipes |
| `mobs` | ambient life with `mobs_enabled` on: waiting for a spawn, a body in front of the crosshair, eight `R` presses, the wool drop, walking onto it, and a hostile taking health away |

Each scenario ends with `game_save`, and the session reports frames, blocks
walked, frames spent under the LOADING banner, captures and defects, plus the
slowest single frame.

## Defects this session found (all fixed)

1. **Creating a world blocked the frame loop.** `game_new_world` drained the
   whole 5x5 window and ran the spawn search itself. Measured: one frame of
   109–187 ms on the host with nothing drawn, while the title screen stayed
   frozen — the streaming design exists to avoid exactly this. The world is now
   *requested* (`needs_spawn_search`) and streams one unit per frame, with the
   spawn chosen by `settle_pose_after_window` when the terrain lands.
2. **Nothing on the panel said a world was loading.** While `world_ready == 0`
   the renderer drew the world, and an unloaded cell reads as bedrock, so the
   frame was mostly haze for ~354 frames (5.9 s on the host). Now
   `draw_loading_screen` names the transition and shows the real progress.
3. **Dying said "NEW WORLD".** `game_damage` reused the new-world status for
   the respawn; it is now `STATUS_RESPAWNED`.
4. **Refused placements said nothing.** Tapping `L` with no target, with the
   target under the player's own feet, or with an empty stack did nothing and
   said nothing — the most common beginner action is aiming at the ground. Each
   refusal now has its own toast, announced once per press.
5. **Mining something the tool cannot harvest was 15 seconds of silence** (the
   ore does not break at all). The press now reports `NEEDS A PICKAXE`.
6. **Two probes never ran, and said nothing about it.** `find_solid_ground`
   tested `if (!worldgen_block_at(...))` to mean "generation refused" — but
   `WORLDGEN_OK` is 0, so **every success read as a refusal** and the search
   returned nothing, always. The fall probe fell back to "no solid, dry ground
   in range" and the drop was never exercised; the craft probe placed the table
   wherever the player stood. Found while writing the `mobs` scenario, which
   calls the same helper. The test is `!= WORLDGEN_OK` now, the 20-block fall is
   measured for real (17 damage), and the craft probe stands with its feet on
   the found column (`gy + 1`) — with the feet inside the block, the aim ray
   hits the player's own cell and every angle is refused with `TOO CLOSE`.

## Measurements worth keeping (host only — regression signals, not device FPS)

| Flow | Number |
|---|---|
| New world, streaming | 354 units = 5.90 s under the loading screen; slowest frame 109 ms |
| Continue an existing world | 354 units = 5.90 s |
| Edit one block | 94–125 ms in a single frame (region column commit: two `fsync`s) |
| Walk 3 s over the spawn plain | 3.20 blocks/s on open ground; forest spawns weave (the probe walks up to three legs) |
| Falling 20 blocks | 17 damage, survival's threshold reached after ~1.8 s |
| Underwater | 15.4 s of air, then 1 damage per 15 s |
| `L+A` underwater | swims up (y +0.97 over 0.5 s) |
| Ambient spawn (day, one 20 s cycle) | 1–2 mobs in the 10–17 block ring; observed at 20 s and 40 s of game time |
| A body on screen | 2,184 pixels of a 240x240 frame for a two-block body at 1.5 blocks |
| Killing a sheep | 8 `R` presses (bare hands, 8 health), 0 blocks edited, 1 wool dropped and picked up 23 frames later |
| Hostile contact | a zombie staged 2.8 blocks away lands its first hit after 85 frames (1 health) |

The block-edit frame is the open performance item: the commit writes the
payload and then the index with a sync after each. On a microSD that is a
visible hitch on top of an already-60–95 ms frame, and the fix (one sync per
column commit, or a deferred sync policy) changes the durability contract, so
it needs a decision before it is made.

## Known limits of the session

- Host only. It cannot say anything about the RG Nano's frame rate or RAM.
- Every NEW WORLD is a fresh time-based seed (`fresh_seed`), so each run walks
  different terrain. The probes are written for that: the walk takes up to
  three legs (a blocked spawn is a fact about the seed, not a defect, and a
  turn is how a player escapes one), stall counts ignore frames under the
  LOADING banner (holding at the streaming boundary is the game's stated
  behavior, not a silent wall), the fall drop lands on a dry column found with
  the generator oracle (water cancels fall damage by design), the drowning
  probe steps into the oracle's sea when the shoreline is shallow, and the
  craft probe breaks a plant that takes the aim line before the table does.
  It is a session test, not a coverage test.
- The `mobs` scenario is the one place that **writes** state to make something
  happen: it turns `mobs_enabled` on (the line `src/main.c` sets for the
  shipping session), sets noon, and stages the bodies it fights — a random
  spawn is 10–17 blocks away, and the probe is about the press, the drop, the
  damage and the drawn pixels, not the dice. Everything after the body is a
  real button, and the ambient-spawn wait that precedes it is untouched: it only
  complains when the two spawn rings had dry columns to stand on and nothing
  appeared in 160 s of daylight.
- The captures are PPM files for inspection; nothing in the suite asserts on
  their pixels — except the body-on-screen check, which compares one frame
  drawn with the pool against the same frame drawn without it.
