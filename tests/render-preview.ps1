param(
    [double]$Yaw = 0.0,
    [double]$Pitch = -0.18,
    [double]$DayPhase = 0.35,
    [string]$OutputName = 'renderer-preview',
    [ValidateSet('none', 'mining', 'crafting', 'craft', 'craftmissing', 'furnace', 'inventory', 'items', 'catalog', 'worldgen', 'seam', 'region', 'flat', 'low', 'high', 'far', 'sky', 'climbing', 'descending', 'water', 'border', 'grass', 'beach', 'overlook', 'forest', 'cave', 'cave-torch', 'deep-cave', 'dungeon', 'village', 'falls', 'shallows', 'mainmenu', 'worlds', 'world-create', 'world-edit', 'world-delete', 'settings', 'status', 'hint', 'modifier', 'perf', 'health', 'health-hurt', 'health-low', 'furnace-refused', 'inventory-refused', 'craft-refused', 'craft-multi', 'craft-multi3', 'pause', 'furnace-sand')]
    [string]$Overlay = 'none',
    [ValidateRange(0, 2)]
    [int]$RenderDist = 0,
    # -1 keeps the renderer default; 0/1 force LOD1 off/on for an A/B capture.
    [ValidateRange(-1, 1)]
    [int]$Lod = -1,
    # Diagnostic overrides. Fog <= 0 and Steps <= 0 leave the preset alone.
    # A large Fog (e.g. 1000) turns the haze off so a hard edge at the horizon
    # shows up instead of being masked by the fog colour. Passing either pins
    # the ray budget, which is also what makes -Skip stick.
    [double]$Fog = -1,
    [int]$Steps = -1,
    [ValidateRange(-1, 1)]
    [int]$Skip = -1,
    # Camera eye height in blocks; 0 keeps the scene's own position.
    [double]$Height = 0,
    [ValidateRange(96, 240)]
    [int]$Size = 240,
    # Distance past which faces stop being textured (the flat-colour cutoff).
    # <= 0 keeps the preset value. Raising it toward -Fog is what removes the
    # flat band at the horizon.
    [double]$LodDist = -1,
    # Experimental LOD1 post-fog cap: -1 leaves the renderer default (off),
    # 0/1 force the shipping walk / the capped walk. Capture A and B must
    # differ in this flag only.
    [ValidateRange(-1, 1)]
    [int]$PostFogCap = -1,
    # Frame camera-column cache: -1 leaves the shipping default (on), 0/1
    # force it off/on. Capture A and B must differ in this flag only, and the
    # two frames must be byte-identical.
    [ValidateRange(-1, 1)]
    [int]$FrameCache = -1,
    # Water re-cast continuation: -1 leaves the shipping default (on), 0/1 force
    # it off/on. Capture A and B must differ in this flag only, and the two
    # frames must be byte-identical.
    [ValidateRange(-1, 1)]
    [int]$WaterResume = -1,
    # HUD layer: -1 leaves it on, as the device shows it; 0 takes it off so a
    # material capture is world pixels only. The staged `grass` scene asks for
    # 0: the hotbar sits exactly where its near ground is.
    [ValidateRange(-1, 1)]
    [int]$Hud = -1,
    # Per-orientation lighting factors (BETA173 lighting pass 1): -1 leaves the
    # shipping set, 0 forces the pre-pass set so a BETA173 A/B capture pair
    # comes from this one binary with only this flag differing.
    [ValidateRange(-1, 1)]
    [int]$FaceShade = -1
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) { throw 'Zig is required to build the renderer preview.' }
$testDir = Join-Path $root 'build\tests'
New-Item -ItemType Directory -Force -Path $testDir | Out-Null
# Hermetic captures: every preview runs against a FRESH save directory.
# Scenes write resident edits (the grass material platform, staged blocks)
# and the streamer flushes dirty columns to the region store on disk keyed
# by (seed, generator version). Sharing one directory across captures let a
# previous capture's edits shadow generation in the next one with the same
# key — a sea camera was found standing inside grass written by an older
# grass capture, painting the whole frame one flat colour.
$previewSave = Join-Path $root 'build\preview-save'
Remove-Item -Recurse -Force $previewSave -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $previewSave | Out-Null
$env:MINENANO_SAVE_DIR = $previewSave
$exe = Join-Path $testDir 'render_preview.exe'
$ppm = Join-Path $root "build\$OutputName.ppm"
$png = Join-Path $root "build\$OutputName.png"
# MINENANO_TESTING compiles in the diagnostic switches (frame-column cache,
# HUD, water passthrough) the A/B captures toggle; all default to the shipping
# behaviour, so a plain capture is unaffected.
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\render_preview.c') `
    (Join-Path $root 'tests\preview_scenes.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\mobs.c') `
    (Join-Path $root 'src\game\farming.c') `
    (Join-Path $root 'src\game\world_sim.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') `
    (Join-Path $root 'src\renderer\sky.c') `
    (Join-Path $root 'src\renderer\voxel_renderer.c') `
    (Join-Path $root 'src\renderer\mob_model.c') -lm -o $exe
if ($LASTEXITCODE -ne 0) { throw 'Renderer preview build failed.' }
$yawArg = $Yaw.ToString([System.Globalization.CultureInfo]::InvariantCulture)
$pitchArg = $Pitch.ToString([System.Globalization.CultureInfo]::InvariantCulture)
$phaseArg = $DayPhase.ToString([System.Globalization.CultureInfo]::InvariantCulture)
$fogArg = $Fog.ToString([System.Globalization.CultureInfo]::InvariantCulture)
$heightArg = $Height.ToString([System.Globalization.CultureInfo]::InvariantCulture)
$lodDistArg = $LodDist.ToString([System.Globalization.CultureInfo]::InvariantCulture)
$exeArgs = @($ppm, (Join-Path $root 'assets\minenano-atlas.ppm'), $yawArg,
             $pitchArg, $phaseArg, $Overlay, $RenderDist, $Lod, $fogArg,
             $Steps, $Skip, $heightArg, $Size, $lodDistArg)
if ($PostFogCap -ge 0) { $exeArgs += $PostFogCap.ToString() }
if ($FrameCache -ge 0) {
    # Keep the positional slots contiguous: frame_cache is argv[16], so
    # post_fog_cap (argv[15]) must be emitted even when left at its default.
    if ($PostFogCap -lt 0) { $exeArgs += '1' }
    $exeArgs += $FrameCache.ToString()
}
if ($WaterResume -ge 0) {
    # water_resume is argv[17]: fill the two earlier optional slots when they
    # were left at their defaults so the flag lands in its own position.
    if ($PostFogCap -lt 0) { $exeArgs += '1' }
    if ($FrameCache -lt 0) { $exeArgs += '1' }
    $exeArgs += $WaterResume.ToString()
}
if ($Hud -ge 0) {
    # hud is argv[19]: entry_vertical (argv[18]) has no "leave it alone" value
    # in this harness, so its preset default is spelled out to keep the slots
    # contiguous. Both optional slots ahead of it get filled too.
    if ($PostFogCap -lt 0) { $exeArgs += '1' }
    if ($FrameCache -lt 0) { $exeArgs += '1' }
    if ($WaterResume -lt 0) { $exeArgs += '1' }
    $exeArgs += '1'
    $exeArgs += $Hud.ToString()
}
if ($FaceShade -ge 0) {
    # face_shade is argv[20]: every optional slot ahead of it must be filled so
    # the flag lands in its own position.
    if ($PostFogCap -lt 0) { $exeArgs += '1' }
    if ($FrameCache -lt 0) { $exeArgs += '1' }
    if ($WaterResume -lt 0) { $exeArgs += '1' }
    $exeArgs += '1'
    if ($Hud -ge 0) { $exeArgs += $Hud.ToString() } else { $exeArgs += '1' }
    $exeArgs += $FaceShade.ToString()
}
& $exe @exeArgs
if ($LASTEXITCODE -ne 0) { throw 'Renderer preview failed.' }
python (Join-Path $root 'scripts\ppm_to_png.py') $ppm $png
if ($LASTEXITCODE -ne 0) { throw 'Renderer preview PNG conversion failed.' }
