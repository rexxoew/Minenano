#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "$root/build/tests"
python3 "$root/tests/test_texture_atlas.py"
python3 "$root/tests/test_visual_catalog.py"
# Block-shape geometry: cell-local collision boxes for the partial blocks
# (slabs, stairs, fences, doors, beds, snow layers, cake, torch) plus the
# solid/passable classification. Pure table lookups with no world state, so it
# links nothing but itself.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_shapes.c" "$root/src/game/shapes.c" \
  -lm -o "$root/build/tests/test_shapes"
"$root/build/tests/test_shapes"
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" "$root/tests/test_game.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_game"
HOME="$root/build/tests" \
"$root/build/tests/test_game"
# Crafting by recipe: select, confirm, consume, produce. The grid is a picture
# and must never be something the player fills in.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" "$root/tests/test_craft_recipe.c" \
  "$root/src/game/shapes.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_craft_recipe"
HOME="$root/build/tests" \
"$root/build/tests/test_craft_recipe"
# Recipe catalog integrity: 46 enums, 46 table entries, 46 identities.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" "$root/tests/test_recipe_catalog.c" \
  "$root/src/game/shapes.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_recipe_catalog"
HOME="$root/build/tests" \
"$root/build/tests/test_recipe_catalog"
# Assignable hotbar: defaults, cycling, pinning, persistence.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" "$root/tests/test_hotbar.c" \
  "$root/src/game/shapes.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_hotbar"
HOME="$root/build/tests" \
"$root/build/tests/test_hotbar"
# Plant targeting: crosshair must stop on geometry-less plants and the click
# must break them (regression guard for the shapes targeting change).
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_target_plants.c" "$root/src/game/shapes.c" \
  "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_target_plants"
"$root/build/tests/test_target_plants"
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_world.c" "$root/src/game/world.c" \
  -lm -o "$root/build/tests/test_world"
"$root/build/tests/test_world"
# Functional lighting: sky occlusion, torch propagation, edit relight and the
# on/off switch, against a synthetic flat world with a carved tunnel. Links the
# world cache only, so it stays independent of the game registry.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_light.c" "$root/src/game/world.c" \
  -lm -o "$root/build/tests/test_light"
"$root/build/tests/test_light"
# Cave darkness on real generated terrain: an enclosed cave goes dark with
# lighting on, the surface above stays at full sky, a placed torch relights
# the cave locally, and the settings toggle round-trips. Links the real game
# layer so the shipping attenuation/emission tables are under test.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_cave_light.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_cave_light"
mkdir -p "$root/build/tests/minenano-cave-test"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/minenano-cave-test" \
  "$root/build/tests/test_cave_light"
rm -rf "$root/build/tests/minenano-cave-test"
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_region_store.c" "$root/src/game/region_store.c" \
  -lm -o "$root/build/tests/test_region_store"
"$root/build/tests/test_region_store"
# The persistence test exercises the real game save path end to end: edits ->
# game_save -> region files on disk -> close storage -> fresh game_alloc ->
# game_load -> byte-identical columns, three sessions deep.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_persistence.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_persistence"
# TMPDIR and MINENANO_SAVE_DIR must resolve to the same directory: the test
# cleans exactly that directory before and after, so nothing leaks into $HOME.
mkdir -p "$root/build/tests"
TMPDIR="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/minenano-persistence-test" \
  "$root/build/tests/test_persistence"
# LOD2 visual-only contract: save -> close -> fresh alloc -> load rebuilds a
# byte-identical distant representation (LOD2 is never persisted itself).
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_lod2_save.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/voxel_renderer.c" \
  -lm -o "$root/build/tests/test_lod2_save"
"$root/build/tests/test_lod2_save"
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_worldgen.c" "$root/src/game/worldgen.c" \
  -lm -o "$root/build/tests/test_worldgen"
"$root/build/tests/test_worldgen"
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_lod.c" "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/game/world.c" "$root/src/game/worldgen.c" \
  -lm -o "$root/build/tests/test_lod"
"$root/build/tests/test_lod"
# test_worldgen_integrity shares this build line: it needs the generator, the
# world cache and the LOD1 derivation, and nothing else.
for name in test_lod_invalidation test_lod_worldgen test_lod_streaming \
            test_lod2 test_worldgen_integrity test_floating_structures; do
  zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
    -I"$root/src/game" \
    "$root/tests/$name.c" "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
    "$root/src/game/world.c" "$root/src/game/worldgen.c" \
    -lm -o "$root/build/tests/$name"
  "$root/build/tests/$name"
done
# The calibration self-test links calib.c, which the renderer deliberately does
# not depend on: the panel reads the struct only. It measures the same twelve
# primitives the device screen measures, and checks that a stage which cannot
# run is reported rather than zeroed.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_calib.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" "$root/src/game/calib.c" \
  "$root/src/renderer/sky.c" "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/test_calib"
# Held in the test directory like the game-logic suite: the calibration writes
# nano_profile.txt into the save directory, and a test must not put one in the
# real home directory.
HOME="$root/build/tests" MINENANO_SAVE_DIR="$root/build/tests" \
  "$root/build/tests/test_calib" "$root/assets/minenano-atlas.ppm"
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" -I"$root/src/renderer" \
  "$root/tests/test_sky.c" "$root/src/renderer/sky.c" \
  -lm -o "$root/build/tests/test_sky"
"$root/build/tests/test_sky"
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_renderer.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/test_renderer"
"$root/build/tests/test_renderer" "$root/assets/minenano-atlas.ppm"
# LOD1 interior-prune gate (E.1): prune OFF vs ON over the same poses must
# produce byte-identical rays, exactly 4 fewer resident chunks and 64 KiB
# fewer bytes, and a window shift must regenerate the un-suppressed chunks.
# Same build line and atlas argument as the renderer smoke test.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/lod1_prune_gate.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/lod1_prune_gate"
"$root/build/tests/lod1_prune_gate" "$root/assets/minenano-atlas.ppm"
# LOD1 post-fog cap: the cap must remove work without removing picture, and
# the climbing pool (ry > 0) must stay untouched. Twelve shared scenes, two
# draws each (cap off/on) compared pixel for pixel. Same build line and atlas
# argument as the renderer smoke test, plus the shared scene module.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" -I"$root/tests" \
  "$root/tests/lod_post_fog_cap.c" "$root/tests/preview_scenes.c" \
  "$root/src/game/shapes.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/test_lod_post_fog_cap"
"$root/build/tests/test_lod_post_fog_cap" "$root/assets/minenano-atlas.ppm"
# LOD2 prototype gates (PROTOTYPE, default off in shipping): image/safety
# classification over the twelve preview scenes plus the interleaved OFF/ON
# benchmark/census. Same build line and atlas argument as above.
for name in lod2_image lod2_benchmark lod2_early lod2_replace; do
  zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
    -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" -I"$root/tests" \
    "$root/tests/$name.c" "$root/tests/preview_scenes.c" \
    "$root/src/game/shapes.c" \
    "$root/src/game/game.c" "$root/src/game/save.c" "$root/src/game/world.c" \
    "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
    "$root/src/game/lod.c" \
    "$root/src/game/lod2.c" \
    "$root/src/renderer/sky.c" \
    "$root/src/renderer/voxel_renderer.c" -lm \
    -o "$root/build/tests/$name"
  "$root/build/tests/$name" "$root/assets/minenano-atlas.ppm"
done
# Streaming-order independence: six load paths reach one window/pose; hashes
# and rendered frames must agree byte for byte. Renderer build line, atlas
# argument, save dir pinned to the test tree.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_streaming_order.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/test_streaming_order"
MINENANO_SAVE_DIR="$root/build/tests" \
  "$root/build/tests/test_streaming_order" "$root/build/tests" \
  "$root/assets/minenano-atlas.ppm"
# Transient black-region gate: the same fixed sprint route with scheduler OFF
# and ON must render no exact-black pixel in either arm. Permanent guard for
# the LOD1 cutout-alpha fix — the route's frame 272 reproduced the artifact
# before it — and the binary exits non-zero if any frame goes black. Captures
# land under build/tests/streaming-black-ab; the route pins its own save
# directories there, and the directory starts empty so a previous run's region
# files cannot shadow this one's generation.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/streaming_black_ab.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/streaming_black_ab"
rm -rf "$root/build/tests/streaming-black-ab"
mkdir -p "$root/build/tests/streaming-black-ab"
"$root/build/tests/streaming_black_ab" "$root/assets/minenano-atlas.ppm" \
  "$root/build/tests/streaming-black-ab"
# Substep-streaming decision gate (§8 of docs/UX_GAMEPLAY_REVIEW_APPLIED.md):
# the shipping policy (one streaming unit per substep) against one unit per
# frame, in the device's own frame-cost regime. The binary exits non-zero if
# either premise of the refusal stops holding — the alternative blocks the
# player less during the walk, or is no longer slower to make the window
# resident — and `set -e` fails the suite. The whole A/B is ~4 s; no renderer
# and no atlas.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/include" -I"$root/src/game" \
  "$root/tests/substep_stream_ab.c" "$root/src/game/shapes.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" "$root/src/game/lod2.c" -lm \
  -o "$root/build/tests/substep_stream_ab"
MINENANO_SAVE_DIR="$root/build/tests" "$root/build/tests/substep_stream_ab"
# Temporal LOD transition: fixed camera, moving boundary; switch magnitude,
# transient determinism and the horizon refill pace.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_lod_temporal.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/test_lod_temporal"
MINENANO_SAVE_DIR="$root/build/tests" \
  "$root/build/tests/test_lod_temporal" "$root/build/tests" \
  "$root/assets/minenano-atlas.ppm"
# The completeness and transition probes run the real raycaster and the atlas
# path, like the renderer smoke test, so they share its build line.
# sky_probe renders the pose/preset/LOD/camera matrix and measures the
# framebuffer against the renderer's own per-pixel provenance, so "no pixel is
# left undefined and nothing above the horizon is filled flat" is a measured
# claim rather than an eyeballed one. Same build line, same atlas argument.
for name in test_lod_complete test_lod_transition sky_probe; do
  zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
    -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
    "$root/src/game/shapes.c" \
    "$root/tests/$name.c" "$root/src/game/game.c" \
    "$root/src/game/save.c" "$root/src/game/world.c" \
    "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
    "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
    "$root/src/renderer/sky.c" \
    "$root/src/renderer/voxel_renderer.c" -lm \
    -o "$root/build/tests/$name"
  "$root/build/tests/$name" "$root/assets/minenano-atlas.ppm"
done
# LOD1 reach census: the prune's permanent regression guard. Re-measures that
# the 2x2 fully-inside chunks are never probed (152 positions, shipping FAR
# preset, fully resident windows) and fails on any interior probe. Same build
# line and atlas argument as the probes above.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/lod1_reach_census.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/lod1_reach_census"
"$root/build/tests/lod1_reach_census" "$root/assets/minenano-atlas.ppm"
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" -I"$root/src/platform/rg_nano" \
  "$root/tests/test_input_map.c" "$root/src/platform/rg_nano/input_map.c" \
  -o "$root/build/tests/test_input_map"
"$root/build/tests/test_input_map"

zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" -I"$root/src/platform/rg_nano" \
  "$root/tests/test_input_events.c" \
  "$root/src/platform/rg_nano/input_events.c" \
  "$root/src/platform/rg_nano/input_map.c" \
  -o "$root/build/tests/test_input_events"
"$root/build/tests/test_input_events"

zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" -I"$root/src/platform/rg_nano" \
  "$root/tests/test_input_tap_hold.c" \
  "$root/src/platform/rg_nano/input_events.c" \
  "$root/src/platform/rg_nano/input_map.c" \
  -o "$root/build/tests/test_input_tap_hold"

zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" -I"$root/src/platform/rg_nano" \
  "$root/tests/test_lod_input.c" \
  "$root/src/platform/rg_nano/input_events.c" \
  "$root/src/platform/rg_nano/input_map.c" \
  -o "$root/build/tests/test_lod_input"
"$root/build/tests/test_lod_input"

"$root/build/tests/test_input_tap_hold"

# The scripted session drives the shipping chain through real button presses:
# cold start, new world, walk, mine, place, craft, save, relaunch, a fall, a
# drowning and a creative build. Every other suite here calls game functions;
# this one is the only check that fails when the *player's* path breaks. Its
# captures land in build/tests/playtest, and the save directory is pinned so a
# session cannot leak into the test tree.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  -I"$root/src/platform/rg_nano" -I"$root/tests" \
  "$root/tests/playtest_session.c" "$root/tests/preview_scenes.c" \
  "$root/src/game/shapes.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" "$root/src/renderer/voxel_renderer.c" \
  "$root/src/platform/rg_nano/input_events.c" \
  "$root/src/platform/rg_nano/input_map.c" \
  -lm -o "$root/build/tests/playtest_session"
playtest_dir="$root/build/tests/playtest"
# The scenarios chain through one save and the first-run probes need a cold
# start; a leftover save from a previous run turns them into false defects.
rm -rf "$playtest_dir/save"
mkdir -p "$playtest_dir/save"
MINENANO_SAVE_DIR="$playtest_dir/save" \
  "$root/build/tests/playtest_session" "$root/assets/minenano-atlas.ppm" \
  "$playtest_dir" all

zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" -I"$root/src/platform/rg_nano" \
  "$root/tests/test_controls_integration.c" \
  "$root/src/game/shapes.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" \
  "$root/src/game/world.c" "$root/src/game/region_store.c" \
  "$root/src/game/worldgen.c" "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/platform/rg_nano/input_events.c" \
  "$root/src/platform/rg_nano/input_map.c" \
  -lm -o "$root/build/tests/test_controls_integration"
HOME="$root/build/tests" "$root/build/tests/test_controls_integration"
