$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) { throw 'Zig is required to build the host game-logic checks.' }
& python (Join-Path $root 'tests\test_texture_atlas.py')
if ($LASTEXITCODE -ne 0) { throw 'Atlas crack-mask checks failed.' }
$testDir = Join-Path $root 'build\tests'
New-Item -ItemType Directory -Force -Path $testDir | Out-Null
# Block-shape geometry: cell-local collision boxes for the partial blocks
# (slabs, stairs, fences, doors, beds, snow layers, cake, torch) plus the
# solid/passable classification. Pure table lookups with no world state, so it
# links nothing but itself.
$shapesExe = Join-Path $testDir 'test_shapes.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_shapes.c') `
    (Join-Path $root 'src\game\shapes.c') -lm -o $shapesExe
if ($LASTEXITCODE -ne 0) { throw 'Block-shape test build failed.' }
& $shapesExe
if ($LASTEXITCODE -ne 0) { throw "Block-shape checks failed (exit $LASTEXITCODE)." }
$exe = Join-Path $testDir 'test_game.exe'
$env:HOME = $testDir
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_game.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') -lm -o $exe
if ($LASTEXITCODE -ne 0) { throw 'Game-logic test build failed.' }
& $exe
if ($LASTEXITCODE -ne 0) { throw "Game-logic checks failed (exit $LASTEXITCODE)." }
# Crafting by recipe: select, confirm, consume, produce. The grid is a picture
# and must never be something the player fills in, so the test drives only the
# recipe index and the two inventory arrays.
$craftExe = Join-Path $testDir 'test_craft_recipe.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_craft_recipe.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') -lm -o $craftExe
if ($LASTEXITCODE -ne 0) { throw 'Craft-recipe test build failed.' }
& $craftExe
if ($LASTEXITCODE -ne 0) { throw "Craft-recipe checks failed (exit $LASTEXITCODE)." }
# Recipe catalog integrity: 46 enums, 46 table entries, 46 identities, checked
# field by field, plus the thirteen recipes docs/CRAFTING_RECIPES.md documents.
$catalogExe = Join-Path $testDir 'test_recipe_catalog.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_recipe_catalog.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') -lm -o $catalogExe
if ($LASTEXITCODE -ne 0) { throw 'Recipe-catalog test build failed.' }
& $catalogExe
if ($LASTEXITCODE -ne 0) { throw "Recipe-catalog checks failed (exit $LASTEXITCODE)." }
# Assignable hotbar: defaults, cycling, pinning, persistence.
$hotbarExe = Join-Path $testDir 'test_hotbar.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_hotbar.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') -lm -o $hotbarExe
if ($LASTEXITCODE -ne 0) { throw 'Hotbar test build failed.' }
& $hotbarExe
if ($LASTEXITCODE -ne 0) { throw "Hotbar checks failed (exit $LASTEXITCODE)." }
# Plant targeting: crosshair must stop on geometry-less plants (tall grass,
# mushrooms) and the click must break them; slabs keep the geometry rule.
# Regression guard for the shapes targeting change.
$plantsExe = Join-Path $testDir 'test_target_plants.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_target_plants.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') -lm -o $plantsExe
if ($LASTEXITCODE -ne 0) { throw 'Plant-target test build failed.' }
& $plantsExe
if ($LASTEXITCODE -ne 0) { throw "Plant-target checks failed (exit $LASTEXITCODE)." }
$worldExe = Join-Path $testDir 'test_world.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_world.c') `
    (Join-Path $root 'src\game\world.c') -lm -o $worldExe
if ($LASTEXITCODE -ne 0) { throw 'World test build failed.' }
& $worldExe
if ($LASTEXITCODE -ne 0) { throw "World checks failed (exit $LASTEXITCODE)." }
# Functional lighting: sky occlusion, torch propagation, edit relight and the
# on/off switch, against a synthetic flat world with a carved tunnel. Links the
# world cache only, so it stays independent of the game registry.
$lightExe = Join-Path $testDir 'test_light.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_light.c') `
    (Join-Path $root 'src\game\world.c') -lm -o $lightExe
if ($LASTEXITCODE -ne 0) { throw 'Lighting test build failed.' }
& $lightExe
if ($LASTEXITCODE -ne 0) { throw "Lighting checks failed (exit $LASTEXITCODE)." }
# Cave darkness on real generated terrain: an enclosed cave goes dark with
# lighting on, the surface above stays at full sky, a placed torch relights
# the cave locally, and the settings toggle round-trips. Links the real game
# layer so the shipping attenuation/emission tables are under test.
$caveExe = Join-Path $testDir 'test_cave_light.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_cave_light.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') -lm -o $caveExe
if ($LASTEXITCODE -ne 0) { throw 'Cave-lighting test build failed.' }
$env:MINENANO_SAVE_DIR = Join-Path $testDir 'minenano-cave-test'
New-Item -ItemType Directory -Force -Path $env:MINENANO_SAVE_DIR | Out-Null
& $caveExe
if ($LASTEXITCODE -ne 0) { throw "Cave-lighting checks failed (exit $LASTEXITCODE)." }
Remove-Item -Recurse -Force $env:MINENANO_SAVE_DIR -ErrorAction SilentlyContinue
Remove-Item Env:MINENANO_SAVE_DIR -ErrorAction SilentlyContinue
$regionExe = Join-Path $testDir 'test_region_store.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_region_store.c') `
    (Join-Path $root 'src\game\region_store.c') -lm -o $regionExe
if ($LASTEXITCODE -ne 0) { throw 'Region-store test build failed.' }
& $regionExe
if ($LASTEXITCODE -ne 0) { throw "Region-store checks failed (exit $LASTEXITCODE)." }
# The persistence test exercises the real game save path end to end: edits ->
# game_save -> region files on disk -> close storage -> fresh game_alloc ->
# game_load -> byte-identical columns, three sessions deep. It is the proof the
# in-memory region-store test above cannot give.
$persistenceExe = Join-Path $testDir 'test_persistence.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_persistence.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') -lm -o $persistenceExe
if ($LASTEXITCODE -ne 0) { throw 'Persistence test build failed.' }
& $persistenceExe
if ($LASTEXITCODE -ne 0) { throw "Persistence checks failed (exit $LASTEXITCODE)." }
# LOD2 visual-only contract: save -> close -> fresh alloc -> load rebuilds a
# byte-identical distant representation (LOD2 is never persisted itself).
# Own TEMP directory, like the persistence test above.
$lod2SaveExe = Join-Path $testDir 'test_lod2_save.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\test_lod2_save.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') `
    (Join-Path $root 'src\renderer\sky.c') `
    (Join-Path $root 'src\renderer\voxel_renderer.c') `
    -lm -o $lod2SaveExe
if ($LASTEXITCODE -ne 0) { throw 'LOD2 save test build failed.' }
& $lod2SaveExe
if ($LASTEXITCODE -ne 0) { throw "LOD2 save checks failed (exit $LASTEXITCODE)." }
$worldgenExe = Join-Path $testDir 'test_worldgen.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_worldgen.c') `
    (Join-Path $root 'src\game\worldgen.c') -lm -o $worldgenExe
if ($LASTEXITCODE -ne 0) { throw 'Worldgen test build failed.' }
& $worldgenExe
if ($LASTEXITCODE -ne 0) { throw "Worldgen checks failed (exit $LASTEXITCODE)." }
$lodExe = Join-Path $testDir 'test_lod.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_lod.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\worldgen.c') -lm -o $lodExe
if ($LASTEXITCODE -ne 0) { throw 'LOD test build failed.' }
& $lodExe
if ($LASTEXITCODE -ne 0) { throw "LOD checks failed (exit $LASTEXITCODE)." }

# test_worldgen_integrity shares the LOD-worldgen build line: it needs the
# generator, the world cache and the LOD1 derivation, and nothing else. It
# proves what the phase asks for and the existing pair do not: coordinate math
# including negatives, the oracle against every block of every section, five
# generation orders producing one hash, unload/reload byte equality, seam steps
# against interior steps, the floating detector, and 54 stress seeds.
foreach ($name in @('test_lod_invalidation', 'test_lod_worldgen',
                    'test_lod_streaming', 'test_lod2', 'test_worldgen_integrity',
                    'test_floating_structures')) {
    $exe = Join-Path $testDir "$name.exe"
    & $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -I (Join-Path $root 'src\game') `
        (Join-Path $root "tests\$name.c") `
        (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') `
        (Join-Path $root 'src\game\world.c') `
        (Join-Path $root 'src\game\worldgen.c') -lm -o $exe
    if ($LASTEXITCODE -ne 0) { throw "$name build failed." }
    & $exe
    if ($LASTEXITCODE -ne 0) { throw "$name failed (exit $LASTEXITCODE)." }
}

# Streaming-order independence: six load paths reach one window/pose; hashes
# and rendered frames must agree byte for byte. Needs the renderer and takes
# the atlas like the visual probes; the save dir is pinned to the test tree.
$streamingExe = Join-Path $testDir 'test_streaming_order.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\test_streaming_order.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') `
    (Join-Path $root 'src\renderer\sky.c') `
    (Join-Path $root 'src\renderer\voxel_renderer.c') -lm -o $streamingExe
if ($LASTEXITCODE -ne 0) { throw 'Streaming-order test build failed.' }
$env:MINENANO_SAVE_DIR = Join-Path $testDir 'streaming-save'
& $streamingExe $testDir (Join-Path $root 'assets\minenano-atlas.ppm')
Remove-Item Env:MINENANO_SAVE_DIR
if ($LASTEXITCODE -ne 0) { throw "Streaming-order checks failed (exit $LASTEXITCODE)." }

# Temporal LOD transition: fixed camera, moving boundary. Measures the switch
# magnitude, requires every transient frame to equal one of the settled states
# exactly, and times the horizon refill at the real one-chunk-per-frame pace.
$temporalExe = Join-Path $testDir 'test_lod_temporal.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\test_lod_temporal.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') `
    (Join-Path $root 'src\renderer\sky.c') `
    (Join-Path $root 'src\renderer\voxel_renderer.c') -lm -o $temporalExe
if ($LASTEXITCODE -ne 0) { throw 'Temporal LOD test build failed.' }
$env:MINENANO_SAVE_DIR = $testDir
& $temporalExe $testDir (Join-Path $root 'assets\minenano-atlas.ppm')
if ($LASTEXITCODE -ne 0) { throw "Temporal LOD checks failed (exit $LASTEXITCODE)." }

# The completeness and transition probes run the real raycaster, so they need
# the renderer and the atlas path like the renderer smoke test does.
# sky_probe renders the yaw/pitch/preset/LOD/camera matrix and measures the
# framebuffer against the renderer's own per-pixel provenance: every pixel must
# be terrain, water or sky, and a pixel that is none of those must carry the sky
# its ray would have shown. It shares this build line, and takes the atlas the
# same way.
foreach ($name in @('test_lod_complete', 'test_lod_transition', 'sky_probe')) {
    $exe = Join-Path $testDir "$name.exe"
    & $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -DMINENANO_TESTING `
        -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
        -I (Join-Path $root 'src\renderer') `
        (Join-Path $root "tests\$name.c") `
        (Join-Path $root 'src\game\shapes.c') `
        (Join-Path $root 'src\game\game.c') `
        (Join-Path $root 'src\game\save.c') `
        (Join-Path $root 'src\game\world.c') `
        (Join-Path $root 'src\game\region_store.c') `
        (Join-Path $root 'src\game\worldgen.c') `
        (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') `
        (Join-Path $root 'src\renderer\sky.c') `
        (Join-Path $root 'src\renderer\voxel_renderer.c') -lm -o $exe
    if ($LASTEXITCODE -ne 0) { throw "$name build failed." }
    & $exe (Join-Path $root 'assets\minenano-atlas.ppm')
    if ($LASTEXITCODE -ne 0) { throw "$name failed (exit $LASTEXITCODE)." }
}
# The calibration self-test links calib.c, which the renderer deliberately does
# not depend on: the panel reads the struct only. It measures the same twelve
# primitives the device screen measures, and checks that a stage which cannot
# run is reported rather than zeroed.
$calibExe = Join-Path $testDir 'test_calib.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\test_calib.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') `
    (Join-Path $root 'src\game\calib.c') `
    (Join-Path $root 'src\renderer\sky.c') `
    (Join-Path $root 'src\renderer\voxel_renderer.c') `
    -lm -o $calibExe
if ($LASTEXITCODE -ne 0) { throw 'Could not compile the calibration self-test.' }
& $calibExe (Join-Path $root 'assets\minenano-atlas.ppm')
if ($LASTEXITCODE -ne 0) { throw 'PERFORMANCE CALIBRATION checks failed.' }

$skyExe = Join-Path $testDir 'test_sky.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\renderer') -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_sky.c') `
    (Join-Path $root 'src\renderer\sky.c') -lm -o $skyExe
if ($LASTEXITCODE -ne 0) { throw 'Sky test build failed.' }
& $skyExe
if ($LASTEXITCODE -ne 0) { throw "Sky checks failed (exit $LASTEXITCODE)." }
$rendererExe = Join-Path $testDir 'test_renderer.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\test_renderer.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') `
    (Join-Path $root 'src\renderer\sky.c') `
    (Join-Path $root 'src\renderer\voxel_renderer.c') `
    -lm -o $rendererExe
if ($LASTEXITCODE -ne 0) { throw 'Renderer smoke-test build failed.' }
& $rendererExe (Join-Path $root 'assets\minenano-atlas.ppm')
if ($LASTEXITCODE -ne 0) { throw 'Voxel renderer smoke checks failed.' }
$postFogCapExe = Join-Path $testDir 'test_lod_post_fog_cap.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    -I (Join-Path $root 'tests') `
    (Join-Path $root 'tests\lod_post_fog_cap.c') `
    (Join-Path $root 'tests\preview_scenes.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') `
    (Join-Path $root 'src\renderer\sky.c') `
    (Join-Path $root 'src\renderer\voxel_renderer.c') `
    -lm -o $postFogCapExe
if ($LASTEXITCODE -ne 0) { throw 'LOD1 post-fog cap test build failed.' }
& $postFogCapExe (Join-Path $root 'assets\minenano-atlas.ppm')
if ($LASTEXITCODE -ne 0) { throw 'LOD1 post-fog cap checks failed.' }
# LOD2 prototype gates (PROTOTYPE, default off in shipping): image/safety
# classification over the twelve preview scenes (steady gap-fill-only plus
# starved no-gap proof) and the interleaved OFF/ON benchmark/census. Both
# take the atlas like the probes above.
foreach ($name in @('lod2_image', 'lod2_benchmark', 'lod2_early',
                    'lod2_replace')) {
    $exe = Join-Path $testDir "$name.exe"
    & $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -DMINENANO_TESTING `
        -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
        -I (Join-Path $root 'src\renderer') `
        -I (Join-Path $root 'tests') `
        (Join-Path $root "tests\$name.c") `
        (Join-Path $root 'tests\preview_scenes.c') `
        (Join-Path $root 'src\game\shapes.c') `
        (Join-Path $root 'src\game\game.c') `
        (Join-Path $root 'src\game\save.c') `
        (Join-Path $root 'src\game\world.c') `
        (Join-Path $root 'src\game\region_store.c') `
        (Join-Path $root 'src\game\worldgen.c') `
        (Join-Path $root 'src\game\lod.c') `
        (Join-Path $root 'src\game\lod2.c') `
        (Join-Path $root 'src\renderer\sky.c') `
        (Join-Path $root 'src\renderer\voxel_renderer.c') `
        -lm -o $exe
    if ($LASTEXITCODE -ne 0) { throw "$name build failed." }
    & $exe (Join-Path $root 'assets\minenano-atlas.ppm')
    if ($LASTEXITCODE -ne 0) { throw "$name failed (exit $LASTEXITCODE)." }
}
$inputExe = Join-Path $testDir 'test_input_map.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_input_map.c') `
    (Join-Path $root 'src\platform\rg_nano\input_map.c') -o $inputExe
if ($LASTEXITCODE -ne 0) { throw 'RG Nano input-mapper test build failed.' }
& $inputExe
if ($LASTEXITCODE -ne 0) { throw 'RG Nano input-mapper checks failed.' }

$inputEventsExe = Join-Path $testDir 'test_input_events.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_input_events.c') `
    (Join-Path $root 'src\platform\rg_nano\input_events.c') `
    (Join-Path $root 'src\platform\rg_nano\input_map.c') -o $inputEventsExe
if ($LASTEXITCODE -ne 0) { throw 'Could not compile input-event tests.' }
& $inputEventsExe
if ($LASTEXITCODE -ne 0) { throw 'Input-event tests failed.' }

$tapHoldExe = Join-Path $testDir 'test_input_tap_hold.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_input_tap_hold.c') `
    (Join-Path $root 'src\platform\rg_nano\input_events.c') `
    (Join-Path $root 'src\platform\rg_nano\input_map.c') -o $tapHoldExe
if ($LASTEXITCODE -ne 0) { throw 'Could not compile L tap/hold tests.' }
& $tapHoldExe
if ($LASTEXITCODE -ne 0) { throw 'L tap/hold tests failed.' }

$lodInputExe = Join-Path $testDir 'test_lod_input.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_lod_input.c') `
    (Join-Path $root 'src\platform\rg_nano\input_events.c') `
    (Join-Path $root 'src\platform\rg_nano\input_map.c') -o $lodInputExe
if ($LASTEXITCODE -ne 0) { throw 'Could not compile the LOD input scenario.' }
& $lodInputExe
if ($LASTEXITCODE -ne 0) { throw 'LOD input scenario failed.' }

# The scripted session drives the shipping chain through real button presses:
# cold start, new world, walk, mine, place, craft, save, relaunch, a fall, a
# drowning and a creative build. Every other suite here calls game functions;
# this one is the only check that fails when the *player's* path breaks. Its
# captures are written to build\tests\playtest for inspection, and the save
# directory is pinned so a session cannot leak into the test tree.
$playtestExe = Join-Path $testDir 'playtest_session.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    -I (Join-Path $root 'tests') `
    (Join-Path $root 'tests\playtest_session.c') `
    (Join-Path $root 'tests\preview_scenes.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') `
    (Join-Path $root 'src\renderer\sky.c') `
    (Join-Path $root 'src\renderer\voxel_renderer.c') `
    (Join-Path $root 'src\platform\rg_nano\input_events.c') `
    (Join-Path $root 'src\platform\rg_nano\input_map.c') `
    -lm -o $playtestExe
if ($LASTEXITCODE -ne 0) { throw 'Playtest session build failed.' }
$playtestDir = Join-Path $testDir 'playtest'
New-Item -ItemType Directory -Force -Path $playtestDir | Out-Null
$env:MINENANO_SAVE_DIR = Join-Path $playtestDir 'save'
# The session's scenarios chain through one save directory and its first-run
# probes require a cold start; a leftover save from a previous suite run turns
# `first-run` and the survival probes into false defects. Start from nothing.
Remove-Item -Recurse -Force $env:MINENANO_SAVE_DIR -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $env:MINENANO_SAVE_DIR | Out-Null
& $playtestExe (Join-Path $root 'assets\minenano-atlas.ppm') $playtestDir all
Remove-Item Env:MINENANO_SAVE_DIR
if ($LASTEXITCODE -ne 0) { throw "Playtest session reported $LASTEXITCODE defect(s)." }

$controlsExe = Join-Path $testDir 'test_controls_integration.exe'
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_controls_integration.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') `
    (Join-Path $root 'src\platform\rg_nano\input_events.c') `
    (Join-Path $root 'src\platform\rg_nano\input_map.c') `
    -lm -o $controlsExe
if ($LASTEXITCODE -ne 0) { throw 'Could not compile menu/inventory integration tests.' }
& $controlsExe
if ($LASTEXITCODE -ne 0) { throw 'Menu/inventory integration tests failed.' }
