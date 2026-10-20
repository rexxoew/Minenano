#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "$root/build/tests"
# Tier gates mirror tests/run.ps1: the default run is the fast gate (about a
# minute on a warm tree). DEEP=1 adds the expensive correctness gates
# (whole-world sweeps, LOD contracts, playtest); AUDIT=1 adds the
# report-only instruments. CI runs the default on PR and DEEP=1 on schedule.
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
# The game-logic suite is a Deep gate (whole-world sweeps live here in ps1
# terms): PRs run the fast gate below, --deep runs this too.
if [ "${DEEP:-0}" = "1" ]; then
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" "$root/tests/test_game.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/shapes.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_game"
HOME="$root/build/tests" \
"$root/build/tests/test_game"
fi
# Crafting by recipe: select, confirm, consume, produce. The grid is a picture
# and must never be something the player fills in.
if [ "${DEEP:-0}" = "1" ]; then
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" "$root/tests/test_craft_recipe.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/shapes.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_craft_recipe"
HOME="$root/build/tests" \
"$root/build/tests/test_craft_recipe"
fi
# Recipe catalog integrity: 105 enums, 105 table entries, 105 identities.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" "$root/tests/test_recipe_catalog.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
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
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/shapes.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_hotbar"
HOME="$root/build/tests" \
"$root/build/tests/test_hotbar"
# Real-inventory slot pool: boundaries, merge/split, overflow. Pure pool
# logic, but the helpers live in game.c, so this links the game-logic set
# like the hotbar suite above.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" "$root/tests/test_inventory_slots.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/shapes.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_inventory_slots"
HOME="$root/build/tests" \
"$root/build/tests/test_inventory_slots"
# Inventory + hotbar + crafting as one experience: the §17 usage script
# driven through the real input path (game_update) — open, identify, equip,
# select, mark/move/split/drop, craft, and a save/load of a fragmented pool
# plus a fragmented hotbar. It writes a save, so it gets a private directory.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" -I"$root/src/platform/rg_nano" \
  "$root/tests/test_inventory_flow.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/shapes.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_inventory_flow"
rm -rf "$root/build/tests/inv-flow-save"
mkdir -p "$root/build/tests/inv-flow-save"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/inv-flow-save" \
"$root/build/tests/test_inventory_flow"
# The survival pass: chest storage, armor, buckets, arrows, sand/gravel gravity,
# leaf decay and the bed spawn, driven through real button edges. It writes a
# save (the chest round-trip) into its own directory.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_survival_pass.c" "$root/src/game/mobs.c" \
  "$root/src/game/farming.c" "$root/src/game/world_sim.c" "$root/src/game/shapes.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" \
  "$root/src/game/world.c" "$root/src/game/region_store.c" \
  "$root/src/game/worldgen.c" "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" -lm \
  -o "$root/build/tests/test_survival_pass"
rm -rf "$root/build/tests/survival-save"
mkdir -p "$root/build/tests/survival-save"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/survival-save" \
"$root/build/tests/test_survival_pass"
# Feel pass: Beta-paced jump and fall, look acceleration, difficulties and
# creative flight. Private save directory like the survival pass above.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra   -I"$root/src/game"   "$root/tests/test_feel_pass.c" "$root/src/game/mobs.c"   "$root/src/game/farming.c" "$root/src/game/world_sim.c" "$root/src/game/shapes.c"   "$root/src/game/game.c" "$root/src/game/save.c"   "$root/src/game/world.c" "$root/src/game/region_store.c"   "$root/src/game/worldgen.c" "$root/src/game/lod.c"   "$root/src/game/lod2.c" -lm   -o "$root/build/tests/test_feel_pass"
rm -rf "$root/build/tests/feel-save"
mkdir -p "$root/build/tests/feel-save"
HOME="$root/build/tests" MINENANO_SAVE_DIR="$root/build/tests/feel-save" "$root/build/tests/test_feel_pass"
# Opening pose (F-11): beside a tree on grass, with the sand fallback intact
# and a census over generated seed starts. MINENANO_TESTING exposes the
# shipping pick (game_test_pick_spawn).
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING   -I"$root/src/game"   "$root/tests/test_spawn_bias.c" "$root/src/game/mobs.c"   "$root/src/game/farming.c" "$root/src/game/world_sim.c" "$root/src/game/shapes.c"   "$root/src/game/game.c" "$root/src/game/save.c"   "$root/src/game/world.c" "$root/src/game/region_store.c"   "$root/src/game/worldgen.c" "$root/src/game/lod.c"   "$root/src/game/lod2.c" -lm   -o "$root/build/tests/test_spawn_bias"
rm -rf "$root/build/tests/spawn-save"
mkdir -p "$root/build/tests/spawn-save"
HOME="$root/build/tests" MINENANO_SAVE_DIR="$root/build/tests/spawn-save" "$root/build/tests/test_spawn_bias"
# Beta 1.7.3 compliance ledger (F-14): value rows locked against the study
# plus two measured era rows (food never drains, zombie drops feathers).
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra   -I"$root/src/game"   "$root/tests/test_beta_compliance.c" "$root/src/game/mobs.c"   "$root/src/game/farming.c" "$root/src/game/world_sim.c" "$root/src/game/shapes.c"   "$root/src/game/game.c" "$root/src/game/save.c"   "$root/src/game/world.c" "$root/src/game/region_store.c"   "$root/src/game/worldgen.c" "$root/src/game/lod.c"   "$root/src/game/lod2.c" -lm   -o "$root/build/tests/test_beta_compliance"
rm -rf "$root/build/tests/beta-compliance-save"
mkdir -p "$root/build/tests/beta-compliance-save"
HOME="$root/build/tests" MINENANO_SAVE_DIR="$root/build/tests/beta-compliance-save" "$root/build/tests/test_beta_compliance"
# Plant growth: saplings, cane, cactus and bonemeal.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra   -I"$root/src/game"   "$root/tests/test_plant_growth.c" "$root/src/game/mobs.c"   "$root/src/game/farming.c" "$root/src/game/world_sim.c" "$root/src/game/shapes.c"   "$root/src/game/game.c" "$root/src/game/save.c"   "$root/src/game/world.c" "$root/src/game/region_store.c"   "$root/src/game/worldgen.c" "$root/src/game/lod.c"   "$root/src/game/lod2.c" -lm   -o "$root/build/tests/test_plant_growth"
rm -rf "$root/build/tests/plant-save"
mkdir -p "$root/build/tests/plant-save"
HOME="$root/build/tests" MINENANO_SAVE_DIR="$root/build/tests/plant-save" "$root/build/tests/test_plant_growth"
# Thunderstorms: strikes only in storms, difficulty-gated fire, sky flash.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra   -I"$root/src/game" -I"$root/src/renderer"   "$root/tests/test_storms.c" "$root/src/renderer/sky.c" "$root/src/game/mobs.c"   "$root/src/game/farming.c" "$root/src/game/world_sim.c" "$root/src/game/shapes.c"   "$root/src/game/game.c" "$root/src/game/save.c"   "$root/src/game/world.c" "$root/src/game/region_store.c"   "$root/src/game/worldgen.c" "$root/src/game/lod.c"   "$root/src/game/lod2.c" -lm   -o "$root/build/tests/test_storms"
rm -rf "$root/build/tests/storm-save"
mkdir -p "$root/build/tests/storm-save"
HOME="$root/build/tests" MINENANO_SAVE_DIR="$root/build/tests/storm-save" "$root/build/tests/test_storms"
# Mining feel: Beta hardness, pickaxe effective list, gold harvest level.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra   -I"$root/src/game"   "$root/tests/test_mining_feel.c" "$root/src/game/mobs.c"   "$root/src/game/farming.c" "$root/src/game/world_sim.c" "$root/src/game/shapes.c"   "$root/src/game/game.c" "$root/src/game/save.c"   "$root/src/game/world.c" "$root/src/game/region_store.c"   "$root/src/game/worldgen.c" "$root/src/game/lod.c"   "$root/src/game/lod2.c" -lm   -o "$root/build/tests/test_mining_feel"
rm -rf "$root/build/tests/mining-save"
mkdir -p "$root/build/tests/mining-save"
HOME="$root/build/tests" MINENANO_SAVE_DIR="$root/build/tests/mining-save" "$root/build/tests/test_mining_feel"
# Furnace smelt chain: pork, clay, logs and cactus in, cooked pork, brick,
# charcoal and dye out, charcoal burning as fuel, and a pork smelt across a
# save/load with its kind packing intact. Private save directory like the
# survival pass above.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_furnace_smelt.c" "$root/src/game/mobs.c" \
  "$root/src/game/farming.c" "$root/src/game/world_sim.c" "$root/src/game/shapes.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" \
  "$root/src/game/world.c" "$root/src/game/region_store.c" \
  "$root/src/game/worldgen.c" "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" -lm \
  -o "$root/build/tests/test_furnace_smelt"
rm -rf "$root/build/tests/smelt-save"
mkdir -p "$root/build/tests/smelt-save"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/smelt-save" \
"$root/build/tests/test_furnace_smelt"
# Nether crossing: portal ignition, 8:1 travel both ways, arrival ring,
# dimension persistence across save/load. Private save directory like the
# survival pass above.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_nether.c" "$root/src/game/mobs.c" \
  "$root/src/game/farming.c" "$root/src/game/world_sim.c" "$root/src/game/shapes.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" \
  "$root/src/game/world.c" "$root/src/game/region_store.c" \
  "$root/src/game/worldgen.c" "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" -lm \
  -o "$root/build/tests/test_nether"
rm -rf "$root/build/tests/nether-save"
mkdir -p "$root/build/tests/nether-save"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/nether-save" \
"$root/build/tests/test_nether"
# TNT: the era fuse, the blast hole, the refusal without a second spend, the
# self-cancel when the block is mined first, and the chain lit by a blast.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_tnt.c" "$root/src/game/mobs.c" \
  "$root/src/game/farming.c" "$root/src/game/world_sim.c" "$root/src/game/shapes.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" \
  "$root/src/game/world.c" "$root/src/game/region_store.c" \
  "$root/src/game/worldgen.c" "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" -lm \
  -o "$root/build/tests/test_tnt"
rm -rf "$root/build/tests/tnt-save"
mkdir -p "$root/build/tests/tnt-save"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/tnt-save" \
"$root/build/tests/test_tnt"
# Vehicles: cart placement onto rails, boarding, riding, detector power,
# dismount, and a boat sailing and shattering. Private save directory like
# the TNT test above.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_vehicles.c" "$root/src/game/mobs.c" \
  "$root/src/game/farming.c" "$root/src/game/world_sim.c" "$root/src/game/shapes.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" \
  "$root/src/game/world.c" "$root/src/game/region_store.c" \
  "$root/src/game/worldgen.c" "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" -lm \
  -o "$root/build/tests/test_vehicles"
rm -rf "$root/build/tests/vehicles-save"
mkdir -p "$root/build/tests/vehicles-save"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/vehicles-save" \
"$root/build/tests/test_vehicles"
# Era rules: sword/fist damage, tool speeds, ceil falls, trampling, lava and
# burn, cactus and suffocation, plates, note edge, repeater cycle and delay,
# cake slices, wool dyeing, snowball shove, ladders and sneak. Same private
# save pattern as the vehicles test above.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" -I"$root/src/platform/rg_nano" \
  "$root/tests/test_era_rules.c" "$root/src/game/mobs.c" \
  "$root/src/game/farming.c" "$root/src/game/world_sim.c" "$root/src/game/shapes.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" \
  "$root/src/game/world.c" "$root/src/game/region_store.c" \
  "$root/src/game/worldgen.c" "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" -lm \
  -o "$root/build/tests/test_era_rules"
rm -rf "$root/build/tests/era-save"
mkdir -p "$root/build/tests/era-save"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/era-save" \
"$root/build/tests/test_era_rules"
# Streaming wall-clock budget: over-budget world units defer the LOD slice,
# cheap ones run it, and the legacy default never reads the clock. Same
# sources as the nether crossing plus the audio driver for the game build.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/src/game" -I"$root/src/platform/rg_nano" \
  "$root/tests/test_stream_budget.c" "$root/src/game/shapes.c" \
  "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/platform/rg_nano/audio.c" \
  -lm -o "$root/build/tests/test_stream_budget"
rm -rf "$root/build/tests/budget-save"
mkdir -p "$root/build/tests/budget-save"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/budget-save" \
"$root/build/tests/test_stream_budget"
# Plant targeting: crosshair must stop on geometry-less plants and the click
# must break them (regression guard for the shapes targeting change).
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_target_plants.c" "$root/src/game/shapes.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/game.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_target_plants"
"$root/build/tests/test_target_plants"
# New self-contained modules: mob simulation, farming rules, the best-effort
# beeper and the crafting-browser contract. Pure logic, no saves.
# world_sim.c is NOT linked here: it calls back into game.c, so these three
# stay with the modules they actually exercise (the game-linked suites cover
# world_sim through the full source set below).
for name in test_mobs test_mob_life test_farming; do
  zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
    -I"$root/src/game" -I"$root/src/platform/rg_nano" \
    "$root/tests/$name.c" "$root/src/game/mobs.c" "$root/src/game/farming.c" \
    -lm -o "$root/build/tests/$name"
  "$root/build/tests/$name"
done
# The beeper links the driver only; MINENANO_TESTING exposes the fill
# inspection (lengths, bytes) to the test.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/src/game" -I"$root/src/platform/rg_nano" \
  "$root/tests/test_audio.c" \
  "$root/src/platform/rg_nano/audio.c" \
  -lm -o "$root/build/tests/test_audio"
"$root/build/tests/test_audio"
# Mob movement against partial shapes: a blocked diagonal slides along the
# free axis, and clearance reads the real shape boxes (a bottom slab is half a
# step, an upper slab a whole one, a fence only its post, a torch nothing).
# Links mobs.c + shapes.c only, on a synthetic shape world.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_mob_shapes.c" "$root/src/game/mobs.c" \
  "$root/src/game/shapes.c" \
  -lm -o "$root/build/tests/test_mob_shapes"
"$root/build/tests/test_mob_shapes"
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" -I"$root/src/platform/rg_nano" \
  "$root/tests/test_craft_browser.c" "$root/src/game/shapes.c" \
  "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_craft_browser"
"$root/build/tests/test_craft_browser"
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra \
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
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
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
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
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
# World slots: migration of a single-slot root world into slot 1, create /
# list / select / delete, and the SELECT WORLD screens driven through
# game_update. Private save directory, cleaned by the test itself.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_world_slots.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_world_slots"
rm -rf "$root/build/tests/minenano-world-slots-test"
mkdir -p "$root/build/tests/minenano-world-slots-test"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/minenano-world-slots-test" \
  "$root/build/tests/test_world_slots"
rm -rf "$root/build/tests/minenano-world-slots-test"
# Chunk-crossing contract (P0): while the terrain a move needs is not ready,
# walking, falling, boating and carting hold at the border — never an
# artificial fall, never transition-only damage — and resume when the chunk
# lands. Real worldgen plus the real game loop, private save directory.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_chunk_crossing.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_chunk_crossing"
rm -rf "$root/build/tests/crossing-save"
mkdir -p "$root/build/tests/crossing-save"
MINENANO_SAVE_DIR="$root/build/tests/crossing-save" \
  "$root/build/tests/test_chunk_crossing"
# Stream failure recovery (P1): transient faults heal inside bounded retries;
# persistent faults park the column (cause latched, window completes with
# holes, HUD shows LOAD FAILED); clear and evict-and-return recover.
# Corrupts a real region file mid-run, so it takes a private save directory.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_stream_recovery.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  -lm -o "$root/build/tests/test_stream_recovery"
rm -rf "$root/build/tests/recovery-save"
mkdir -p "$root/build/tests/recovery-save"
MINENANO_SAVE_DIR="$root/build/tests/recovery-save" \
  "$root/build/tests/test_stream_recovery"
# LOD2 visual-only contract: save -> close -> fresh alloc -> load rebuilds a
# byte-identical distant representation (LOD2 is never persisted itself).
# Deep gate: LOD persistence across unload/reload.
if [ "${DEEP:-0}" = "1" ]; then
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_lod2_save.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" \
  -lm -o "$root/build/tests/test_lod2_save"
"$root/build/tests/test_lod2_save"
fi
# Deep gate: whole-world generation sweep.
if [ "${DEEP:-0}" = "1" ]; then
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_worldgen.c" "$root/src/game/worldgen.c" \
  -lm -o "$root/build/tests/test_worldgen"
"$root/build/tests/test_worldgen"
fi
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_lod.c" "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/game/world.c" "$root/src/game/worldgen.c" \
  -lm -o "$root/build/tests/test_lod"
"$root/build/tests/test_lod"
# Generator memos: memo ON byte-identical to memo OFF.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_worldgen_memo.c" "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/game/world.c" "$root/src/game/worldgen.c" \
  -lm -o "$root/build/tests/test_worldgen_memo"
"$root/build/tests/test_worldgen_memo"
# Generator v10 rules measured against Beta 1.7.3.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_worldgen_beta.c" "$root/src/game/worldgen.c" \
  -lm -o "$root/build/tests/test_worldgen_beta"
"$root/build/tests/test_worldgen_beta"
# Monster dungeons (generator v11): placement, room/oracle agreement, spawner
# activation, dungeon loot and the chest record across a save. Private save dir.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_dungeons.c" "$root/src/game/mobs.c" \
  "$root/src/game/farming.c" "$root/src/game/world_sim.c" "$root/src/game/shapes.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" \
  "$root/src/game/world.c" "$root/src/game/region_store.c" \
  "$root/src/game/worldgen.c" "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" -lm \
  -o "$root/build/tests/test_dungeons"
rm -rf "$root/build/tests/dungeons-save"
mkdir -p "$root/build/tests/dungeons-save"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/dungeons-save" \
"$root/build/tests/test_dungeons"
# test_worldgen_integrity shares this build line: it needs the generator, the
# world cache and the LOD1 derivation, and nothing else. Deep gates: slow
# whole-world and LOD sweeps, skipped by the fast default.
if [ "${DEEP:-0}" = "1" ]; then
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
fi
# The calibration self-test links calib.c, which the renderer deliberately does
# not depend on: the panel reads the struct only. It measures the same twelve
# primitives the device screen measures, and checks that a stage which cannot
# run is reported rather than zeroed.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_calib.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" "$root/src/game/calib.c" \
  "$root/src/renderer/sky.c" "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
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
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/test_renderer"
"$root/build/tests/test_renderer" "$root/assets/minenano-atlas.ppm"
# Mob rendering under occlusion (audit §6): behind a wall, partially hidden by
# a step edge, in a roofed pocket, buried in rock, on open ground, and two mobs
# overlapping on one screen column resolving by depth rather than pool order.
# Each case renders the frame with and without the mob and counts the mob's
# flat billboard colours, and the obscured cases assert the feet/head rays the
# renderer actually uses. Hermetic save directory like the other staged tests.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_mob_render.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/test_mob_render"
rm -rf "$root/build/tests/mob-render-save"
mkdir -p "$root/build/tests/mob-render-save"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/mob-render-save" \
  "$root/build/tests/test_mob_render" "$root/assets/minenano-atlas.ppm"
# Partial-shape image gate (FASE shapes): slabs/stairs/fences draw real
# geometry (documented pixel difference vs shapeless, byte-identical control
# without partial blocks) plus the interleaved cost A/B. Hermetic save
# directory like the other staged tests.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/shapes_image_gate.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/shapes_image_gate"
rm -rf "$root/build/tests/shapes-gate-save"
mkdir -p "$root/build/tests/shapes-gate-save"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/shapes-gate-save" \
  "$root/build/tests/shapes_image_gate" "$root/assets/minenano-atlas.ppm"
# Mob 3D animation and visual/collision consistency (same hermetic save rule
# as the occlusion check above).
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_mob_anim.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/test_mob_anim"
rm -rf "$root/build/tests/mob-anim-save"
mkdir -p "$root/build/tests/mob-anim-save"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/mob-anim-save" \
  "$root/build/tests/test_mob_anim" "$root/assets/minenano-atlas.ppm"
# Mob 3D cost: full frames with 0/1/4/8/16/24 visible mobs, with the stage
# split and the stage tripwire. Same hermetic save rule.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/mob3d_bench.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/mob3d_bench"
rm -rf "$root/build/tests/mob3d-bench-save"
mkdir -p "$root/build/tests/mob3d-bench-save"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/mob3d-bench-save" \
  "$root/build/tests/mob3d_bench" "$root/assets/minenano-atlas.ppm"
# Shade gate: landing/source-map invariants plus renderer determinism (same
# pose twice gives the same frame, hits and provenance). Hermetic save rule
# like the other staged harnesses.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  -I"$root/tests" \
  "$root/src/game/shapes.c" \
  "$root/tests/shade_gate.c" "$root/tests/preview_scenes.c" \
  "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/shade_gate"
rm -rf "$root/build/tests/shade-save"
mkdir -p "$root/build/tests/shade-save"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/shade-save" \
  "$root/build/tests/shade_gate" "$root/assets/minenano-atlas.ppm"
# LOD1 interior-prune gate (E.1): prune OFF vs ON over the same poses must
# produce byte-identical rays, exactly 4 fewer resident chunks and 64 KiB
# fewer bytes, and a window shift must regenerate the un-suppressed chunks.
# Same build line and atlas argument as the renderer smoke test.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/lod1_prune_gate.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/lod1_prune_gate"
"$root/build/tests/lod1_prune_gate" "$root/assets/minenano-atlas.ppm"
# LOD3/LOD4 pure derivation + sampling: aggregation against 8x LOD2,
# determinism, bounds, an LOD3 terrain hit byte-equal to the derivation and
# a full-budget LOD3+LOD4 walk over open sky. Same build line and atlas
# argument as the prune gate.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_lod34.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/test_lod34"
rm -rf "$root/build/tests/lod34-save"
mkdir -p "$root/build/tests/lod34-save"
HOME="$root/build/tests" \
MINENANO_SAVE_DIR="$root/build/tests/lod34-save" \
"$root/build/tests/test_lod34" "$root/assets/minenano-atlas.ppm"
# LOD1 post-fog cap: the cap must remove work without removing picture, and
# the climbing pool (ry > 0) must stay untouched. Twelve shared scenes, two
# draws each (cap off/on) compared pixel for pixel. Same build line and atlas
# argument as the renderer smoke test, plus the shared scene module.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" -I"$root/tests" \
  "$root/tests/lod_post_fog_cap.c" "$root/tests/preview_scenes.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/shapes.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/test_lod_post_fog_cap"
"$root/build/tests/test_lod_post_fog_cap" "$root/assets/minenano-atlas.ppm"
# LOD2 prototype report instruments (PROTOTYPE, default off in shipping):
# image/safety classification over the twelve preview scenes plus the
# interleaved OFF/ON benchmark/census. They measure and print; a change is not
# gated on them, and together they are the single largest cost in the tree, so
# they run only with AUDIT=1 (matching the PowerShell -Audit tier).
if [ "${AUDIT:-0}" = "1" ]; then
for name in lod2_image lod2_benchmark lod2_early lod2_replace; do
  zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
    -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" -I"$root/tests" \
    "$root/tests/$name.c" "$root/tests/preview_scenes.c" \
    "$root/src/game/shapes.c" \
    "$root/src/game/game.c" "$root/src/game/save.c" "$root/src/game/world.c" \
    "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
    "$root/src/game/lod.c" \
    "$root/src/game/lod2.c" \
    "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
    "$root/src/renderer/sky.c" \
    "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
    -o "$root/build/tests/$name"
  "$root/build/tests/$name" "$root/assets/minenano-atlas.ppm"
done
# System-cost report for the phase's new systems (§10): mob simulation, the
# shipping game path with real LOS, drops, entity/UI frames, the inventory
# pool and the audio events. Report-generating only.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  -I"$root/src/platform/rg_nano" \
  "$root/tests/mob_cost.c" "$root/src/game/shapes.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" "$root/src/game/lod2.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/platform/rg_nano/audio.c" \
  "$root/src/renderer/sky.c" "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/mob_cost"
mkdir -p "$root/build/tests/mob-cost-save"
MINENANO_SAVE_DIR="$root/build/tests/mob-cost-save" \
  "$root/build/tests/mob_cost" "$root/assets/minenano-atlas.ppm"
# Post-audit hardening device harness: host build and one smoke run so it
# cannot rot between device passes. The numbers here are desktop numbers; the
# device run and its record sheet are in docs/POST_AUDIT_HARDENING.md.
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  -I"$root/src/platform/rg_nano" \
  "$root/tests/device_hardening.c" "$root/src/game/shapes.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" "$root/src/game/lod2.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/platform/rg_nano/audio.c" \
  "$root/src/renderer/sky.c" "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/device_hardening"
mkdir -p "$root/build/tests/device-hardening-save"
MINENANO_SAVE_DIR="$root/build/tests/device-hardening-save" \
  "$root/build/tests/device_hardening" "$root/assets/minenano-atlas.ppm" \
  40 240
fi
# Streaming-order independence: six load paths reach one window/pose; hashes
# and rendered frames must agree byte for byte. Renderer build line, atlas
# argument, save dir pinned to the test tree. Deep gate (slow sweep).
if [ "${DEEP:-0}" = "1" ]; then
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_streaming_order.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/test_streaming_order"
MINENANO_SAVE_DIR="$root/build/tests" \
  "$root/build/tests/test_streaming_order" "$root/build/tests" \
  "$root/assets/minenano-atlas.ppm"
fi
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
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/streaming_black_ab"
rm -rf "$root/build/tests/streaming-black-ab"
mkdir -p "$root/build/tests/streaming-black-ab"
# Fast default runs the 400-frame canary (covers frame 272); Deep plays the
# full 1.300-frame route like the PowerShell tier does.
if [ "${DEEP:-0}" = "1" ]; then
  "$root/build/tests/streaming_black_ab" "$root/assets/minenano-atlas.ppm" \
    "$root/build/tests/streaming-black-ab"
else
  "$root/build/tests/streaming_black_ab" "$root/assets/minenano-atlas.ppm" \
    "$root/build/tests/streaming-black-ab" 400
fi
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
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" "$root/src/game/lod2.c" -lm \
  -o "$root/build/tests/substep_stream_ab"
MINENANO_SAVE_DIR="$root/build/tests" "$root/build/tests/substep_stream_ab"
# Temporal LOD transition: fixed camera, moving boundary; switch magnitude,
# transient determinism and the horizon refill pace. Deep gate.
if [ "${DEEP:-0}" = "1" ]; then
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/test_lod_temporal.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/test_lod_temporal"
MINENANO_SAVE_DIR="$root/build/tests" \
  "$root/build/tests/test_lod_temporal" "$root/build/tests" \
  "$root/assets/minenano-atlas.ppm"
fi
# The completeness and transition probes run the real raycaster and the atlas
# path, like the renderer smoke test, so they share its build line.
# sky_probe renders the pose/preset/LOD/camera matrix and measures the
# framebuffer against the renderer's own per-pixel provenance, so "no pixel is
# left undefined and nothing above the horizon is filled flat" is a measured
# claim rather than an eyeballed one. Same build line, same atlas argument.
# Deep gates.
if [ "${DEEP:-0}" = "1" ]; then
for name in test_lod_complete test_lod_transition sky_probe; do
  zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
    -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
    "$root/src/game/shapes.c" \
    "$root/tests/$name.c" "$root/src/game/game.c" \
    "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
    "$root/src/game/save.c" "$root/src/game/world.c" \
    "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
    "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
    "$root/src/renderer/sky.c" \
    "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
    -o "$root/build/tests/$name"
  "$root/build/tests/$name" "$root/assets/minenano-atlas.ppm"
done
fi
# LOD1 reach census: the prune's permanent regression guard. Re-measures that
# the 2x2 fully-inside chunks are never probed (152 positions, shipping FAR
# preset, fully resident windows) and fails on any interior probe. Same build
# line and atlas argument as the probes above. Deep gate (minutes).
if [ "${DEEP:-0}" = "1" ]; then
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  "$root/src/game/shapes.c" \
  "$root/tests/lod1_reach_census.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" \
  "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" -lm \
  -o "$root/build/tests/lod1_reach_census"
"$root/build/tests/lod1_reach_census" "$root/assets/minenano-atlas.ppm"
fi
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
# session cannot leak into the test tree. Deep gate (slow scripted walk).
if [ "${DEEP:-0}" = "1" ]; then
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  -I"$root/src/platform/rg_nano" -I"$root/tests" \
  "$root/tests/playtest_session.c" "$root/tests/preview_scenes.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/shapes.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/renderer/sky.c" "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" \
  "$root/src/platform/rg_nano/input_events.c" \
  "$root/src/platform/rg_nano/input_map.c" \
  -lm -o "$root/build/tests/playtest_session"
playtest_dir="$root/build/tests/playtest"
# The scenarios chain through one save and the first-run probes need a cold
# start; a leftover save from a previous run turns them into false defects.
rm -rf "$playtest_dir/save"
mkdir -p "$playtest_dir/save"
MINENANO_SAVE_DIR="$playtest_dir/save" MINENANO_SEED=0x51ed2701 \
  "$root/build/tests/playtest_session" "$root/assets/minenano-atlas.ppm" \
  "$playtest_dir" all
fi

zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" -I"$root/src/platform/rg_nano" \
  "$root/tests/test_controls_integration.c" \
  "$root/src/game/shapes.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/game.c" "$root/src/game/save.c" \
  "$root/src/game/world.c" "$root/src/game/region_store.c" \
  "$root/src/game/worldgen.c" "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/platform/rg_nano/input_events.c" \
  "$root/src/platform/rg_nano/input_map.c" \
  -lm -o "$root/build/tests/test_controls_integration"
HOME="$root/build/tests" "$root/build/tests/test_controls_integration"

# Shared AUTO policy: fast gate with controlled samples (no hardware timing).
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" \
  "$root/tests/test_adapt_resolution.c" \
  -lm -o "$root/build/tests/test_adapt_resolution"
"$root/build/tests/test_adapt_resolution"

# MineNano Auto Debug Version: the autonomous diagnostics battery, run on the
# host exactly as the OPK runs it on the device (real world, real streaming,
# real persistence, real renderer) and then validating its own artifacts.
# Deep gate: the battery needs the engine compiled a second time with
# -DMINENANO_AUTO_DEBUG, and the --render variant costs minutes in the
# raycaster. A single run for a quick loop:
#   build/tests/test_autodebug [--render]
if [ "${DEEP:-0}" = "1" ]; then
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -DMINENANO_TESTING -DMINENANO_AUTO_DEBUG \
  -I"$root/include" -I"$root/src/game" -I"$root/src/renderer" \
  -I"$root/src/platform/rg_nano" \
  "$root/tests/test_autodebug.c" "$root/src/game/autodebug.c" \
  "$root/src/game/shapes.c" "$root/src/game/game.c" "$root/src/game/save.c" \
  "$root/src/game/world.c" "$root/src/game/region_store.c" \
  "$root/src/game/worldgen.c" "$root/src/game/lod.c" "$root/src/game/lod2.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/renderer/sky.c" "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" \
  -lm -o "$root/build/tests/test_autodebug"
# Headless pass: the sequence, the isolation and every text/CSV artifact.
"$root/build/tests/test_autodebug" --out "$root/build/tests/autodebug-artifacts"
# Render pass: the same battery with a 240x240 framebuffer, so the PNG
# screenshot path is exercised and validated (structure, CRCs, adler32,
# dimensions, and that the frames are not blank).
"$root/build/tests/test_autodebug" --render \
  --out "$root/build/tests/autodebug-render" \
  "$root/assets/minenano-atlas.ppm"
fi
