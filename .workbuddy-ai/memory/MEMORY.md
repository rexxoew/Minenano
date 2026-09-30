# Minenano — project notes

## What this project is

Original voxel game for the Anbernic RG Nano (ARMv7 Cortex-A7, 64 MB RAM,
240×240, software rendering). C11, only libc/libm. Not Minecraft; assets and code
are original. Toolchain: Zig 0.13 (`zig cc`); host tests x86_64-windows-gnu,
release arm-linux-musleabihf.

## Conventions the user cares about

- **Commit only when the user asks; never `--no-verify`.** `git add` works. Repo
  identity is `Minenano <dev@minenano.local>`. **The tree is shared with other
  fronts mid-work — never `git add -A`** (it sweeps in-flight files).
- Never overwrite `docs/images/` screenshots; new captures go to `build/`.
- Never claim RG Nano performance without a physical test. Host numbers are
  regression signals only.
- Keep legacy `minenano-save.dat` (v5–v12) untouched.
- `docs/superpowers/{specs,plans}` hold the approved design and the three
  implementation plans.

## Architecture facts worth remembering

- World: finite 864×864×128; 54×54 columns of 16×16; 8 sections of 16³; 4×4
  region files. Cache = 5×5 columns (~1.6 MiB) in a fixed pool; 7×7 exists but
  is disabled until a device benchmark.
- `world_stream_step` = at most one 16³ section per call, no threads.
  `world_request_window` defers a shift while any column is `DIRTY`.
- `UNLOADED`/`OUTSIDE` are never air: reads → bedrock, writes rejected, renderer
  stops in haze.
- `worldgen_block_at` is a complete oracle (terrain + trees + structures) and
  must stay byte-identical to `worldgen_generate_section`
  (`tests/test_worldgen.c` border test).
- Saves: MNR2 `world.dat` + `r.<x>.<z>.mnr`, two-slot alternating index,
  per-section checksums.
- Renderer: `cast` resolves the chunk column once and indexes locally; AO reuses
  it; grass/leaves tint from a cached biome mask.
- **Two occupancy skips, same rule at two levels** (detailed 16³ all-air skip;
  LOD1 16³-cell skip). Both require *strict* progress in `t` (`exit_t >
  travelled`) or an origin on a section face cycles forever. Both byte-identity
  tested; do not remove without re-measuring.
- **The column-range skip is preset-gated to FAR, and must stay that way.** A
  skipped cell is not free — the stepwise simulation walks it, and keeps walking
  while the cell is outside the band, past the fog where the pixel is already
  fog colour. Measured interleaved (5 scenes × 3 presets × 15 reps, median):
  SHORT +58…+125%, NORMAL +16…+49%, FAR −0.1…−11%. The branch therefore requires
  `section_skip` (set from `render_dist_presets[].skip_empty`), which is also why
  the *section* skip is FAR-only. `column_range_gate.c` still reaches it because
  its `shipping_config` calls `set_section_skip(1)`.
- **`lod.c:generate_chunk` iterates `(x,z)` outside and `y` inside, on purpose.**
  The four `worldgen_surface_height` calls in `lod1_derive_cell` depend on
  `(x,z)` only; with `y` outside they were recomputed for all 64 stacked cells of
  every column (65,536 calls/chunk where 1,024 suffice). Fixing that cut a LOD1
  window fill from 754 to 447 ms (best, 49 chunks) and is byte-identical.
  **The remaining ~9 ms/chunk is `worldgen_block_at` itself** — the root cause is
  the nested anchor enumeration (~90 `feature_for_cell` per voxel) documented in
  `docs/LOD1_STREAM_AUDIT.md` §3.3; that is the next task and it needs
  `worldgen.c` instrumented.
- `lod1_probe` returns the cell value *and* the section flag from one chunk
  lookup — asking separately cost a second resolution per distant step.
- **`lod1_cell`/`lod1_probe`/`lod1_chunk_view` take GLOBAL coordinates** and
  subtract the window origin themselves. Passing window-local `0..15/0..63/0..15`
  resolves every cell to `LOD1_UNKNOWN` and makes a hash of the cache a constant
  that cannot move — that bug silently voided the byte-identity proof in
  `docs/REVIEW_3_2026-09-29.md` §3.3 for a day. `tests/bench_lod.c` is fixed.
- **Stars are a cube-map grid, ~1 px each.** `sample_star` in `sky.c` picks the
  ray's dominant axis for the face and grids the other two L1-normalised
  components (`STAR_CELLS 200` ≈ 0.29° ≈ 1 px at 240 px / 68° FOV). Keying the
  hash on the raw direction components scaled independently made a cell 6-10 px
  at the view centre and unbounded toward the zenith — the "moon shards" the
  night sky was full of.
- `MAX_FOG` is 1.00 and texture distance equals fog distance, so the haze path
  (`BLOCK_UNLOADED`) is provably the same colour as fully fogged terrain and the
  distant cache edge is invisible by construction.
- `shade_hit` resolves the hit's own column once. Detailed hits resolve; LOD1
  hits never do — and then there is no contact shading and no biome lookup
  (counting `UNLOADED` neighbours as solid darkened every distant pixel by 28%).
- `L` is a tap/hold button: tap places, hold is the modifier
  (`input_events.c`, `L_IDLE/PENDING_TAP/HELD/CHORD`, 160 ms). Read the chord
  state *before* `rg_nano_map_input` runs (the mapper clears `select_chorded` on
  release).
- Host frame-time variance is ±20% run to run. **Never report a sequential A/B.**
  Use the interleaved A/B in `tests/lod_benchmark.c` (~9 alternating blocks,
  median of per-repetition deltas) and quote cell counts beside the times.
- **Prove visual equivalence with provenance, not by eye:**
  `voxel_renderer_set_source_map` reports per pixel MISS/LOD0/LOD1/HAZE/WATER.
  `tests/shade_gate.c` is the instrument: it compares the landing map (block,
  distance, cell, struck face) and the source map per pixel, hashes the sky-only
  and haze-only pixels, and asserts determinism. A shading change must keep
  `land`/`src`/`sky`/`haze` identical and may only move `frame`.
- `PERF OVERLAY` (pause menu) draws FPS, frame ms, RSS and a fixed-step stall
  count. Runtime-only, never written to `minenano.cfg`. Device procedure:
  `tests/benchmark-device.md` §6-7.

## Product decisions fixed by the user

- **`CALIBRATE` is not a game feature.** No screen, button, menu entry, enum,
  `Game` field or flow. `src/game/calib.c` and `voxel_renderer_calibrate_*` stay
  as harness code and `tests/test_calib.c` stays in the suite; `calib.c` is out
  of the ARM source lists (measured byte-identical either way). Do not re-add a
  CALIBRATE button; do not delete the dated profile docs.
- **Health is drawn, food is not.** Ten hearts above the hotbar from
  `game->health`. No hunger bar, stamina or thirst ever; `food` stays undrawn.
- **The substep streaming change is REFUSED, with evidence.** One streaming unit
  per frame removes no gameplay stall (0.0% blocked frames either way) and makes
  the window 2.0-4.0× slower to become resident
  (`docs/UX_GAMEPLAY_REVIEW_APPLIED.md` §8). Do not re-propose without new
  evidence.

## Shading and UI facts

- **The bitmap font is 3×5** (3 px glyph, 5 px tall, 4 px advance), not 5×7.
  At 240 px on a 1.54" panel that is 0.49 mm wide at `scale 1`. **A character
  with no glyph draws NOTHING but still advances 4 px** — a silent hole, not an
  error. `glyph_for` covers digits, A–Z, `[ ] > < - . / +`, and now folds
  lowercase to uppercase so a stray lowercase cannot vanish. `?` and `:` still
  have no glyph. Before adding a string, run the glyph scan
  (`docs/PORT_AUDIT_2026-09-29.md` §6).
- **The aiming reticle has a 1-px dark border** (`draw_reticle`), drawn in two
  passes so the borders do not eat the bright pixels. It is the only HUD element
  over the world with no backing bar; without the border it vanished on snow,
  sand and bright sky.
- **`biome_tint` + `face_ao` now reuse the hit's resolved column** (FASE
  tint/AO, Iteration 52). `shade_hit` resolves the hit column once into
  `hit_view`; both callers read it under `(x >> 4) == view.chunk_x` instead of
  resolving again — the same guard `face_light_level` and `ao_probe` already
  used. Byte-identical (0 px / 0 land / 0 src over 13 scenes), −1.58% median
  draw across scenes, −6.43% on the grass pose. Switch
  `column_reuse_enabled` + `voxel_renderer_set_column_reuse` (test-only).
  `world_get_biome` and `world_resolve_column` run the same checks and
  `world_get_biome` reads the same `biome` array the view points at, which is
  *why* the direct read is exact — keep that argument if this is ever
  refactored.
- **`biome_tint` + `face_ao` are ~12% of the draw** in grass-heavy scenes
  (measured: AO 2.18 ms + tint 1.42 ms of a 5.69 ms shade, host FAR 240;
  `sh_tint_eval` 37,576, `sh_ao` 37,480, `sh_probes` 149,920). The duplicated
  *resolve* is now gone; what remains is the four AO probes and the tint maths.
  Do not re-propose "reuse the column" — it is done.
- **The resolution ladder is nearly linear in pixel count**: host FAR 240→24.2,
  200→17.4, 176→13.3, 160→11.2, 144→9.5 ms. Lowering the render size is the
  strongest and most predictable lever in this renderer — stronger than any
  skip. Projected (not measured) from the device's 95.65 ms at 240, FAR does not
  reach 30 FPS even at 144.
- **LOD1 costs ~0 at SHORT and NORMAL** (interleaved A/B: −0.2% to +0.1%): the
  18/30-step budget never reaches the detailed window edge, so no ray hands off.
  It costs +12…+42% at FAR only. Do not propose disabling it at the short
  presets — there is nothing to save.
- **`fbdev_present` is outside what the AUTO ladder measures.** `main.c` times
  `voxel_renderer_draw` only; the 240×240 RGB565 conversion (57,600 px, ~1.05 ms
  on the device at its 18.29 ns/px PIXEL FILL) does not shrink with the ladder.
- **There is no audio at all** — no ALSA/PCM/`/dev/snd` anywhere in `src/`.
  Mining, placing, damage and menus are silent.
- `face_shade` in `shade_hit` (`voxel_renderer.c`) is the fixed
  per-orientation contrast on top of the per-frame `face_light`: top 1.00,
  north/south 0.84, east/west 0.68, bottom 0.52. Applied in the renderer, not in
  `sky.c`, so sky sampling is untouched.
- The pause menu's row pitch is derived from screen height (fourteen rows at a
  fixed 15 px made the panel 250 px tall on a 240 px display).
- A refusal toast takes the open panel's own hint line — the only band already
  reserved and clear of content.

## Build / test commands

Prepend `C:\tmp\minenano-ziglang\ziglang` to `$env:PATH` first.

- Host suite, fast gate (the default, ~76 s):
  `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`
- Host suite, everything including the audits/benchmarks/playtest (~25 min):
  `... -File .\tests\run.ps1 -Deep`
- ARM binary: `... -File .\build.ps1`
- OPK + checksum: `... -File .\build-opk.ps1` (verify `dist/SHA256SUMS.txt`)
- Benchmark: `... -File .\tests\benchmark-renderer.ps1`
- Preview: `... -File .\tests\render-preview.ps1 -OutputName <name> -Overlay
  <none|mining|crafting|furnace|inventory|worldgen|mainmenu|settings|status|modifier>`
- LOD A/B + occupancy-skip proof: `... -File .\tests\lod-benchmark.ps1 -Frames 40`
- Preview also takes `-Lod 0/1`, `-Fog`, `-Steps`, `-Skip`, `-LodDist`, `-Height`,
  `-Size` (see `docs/LOD1_DEBUG.md`).

## How the suite is fast, and what to do before adding to it

`tests/run.ps1` compiles the eleven shared sources ONCE into
`build/tests/libminenano.a` and `libminenano_testing.a` (only `sky.c` and
`voxel_renderer.c` read `MINENANO_TESTING`), reusing objects whose mtime beats
their source. A new test must link `-L $testDir -lminenano` (or
`-lminenano_testing`) and must NOT list the `src/` sources again — doing that 31
times is what made the suite take 25 minutes. Put report-generating instruments
behind `-Deep`.

`zig cc` does **not** reuse a cache between invocations, and each invocation has
a ~0.65 s floor, so the number of compiler invocations is the thing to keep
down. Measured: the archives cost 8.7 s cold and 0.2 s warm.

`test_game` and `test_craft_recipe` sit in the deep tier only because each
`new_game()` streams a whole generated 5x5 window and they call it 30 and 14
times (1.7-6.3 s each). `tests/test_world.c` builds a world in 0.8 s with a
cheap generator installed through `WorldConfig.generate_section`; that is the
recipe for moving them back into the fast gate.

## Environment quirks

- **`zig` is not on the `PATH`** — it is at
  `C:\tmp\minenano-ziglang\ziglang\zig.exe` (0.13.0).
- **`toolchain/` does not exist in this tree**, so `build-opk.ps1`'s vendored
  `toolchain\squashfs-package\...` lookup fails and there is no `mksquashfs` on
  the `PATH`. The packer is at
  `C:\tmp\minenano-squashfs\package\tools\squashfs-tools\` (`mksquashfs.exe`,
  `unsquashfs.exe` plus the cygwin DLLs, unpacked from `squashfs.nupkg`).
  Prepend **that** directory to `$env:PATH` and the script's `Get-Command`
  fallback finds both tools. `build-opk.ps1` does **not** run the test suite —
  it is `build.ps1` + atlas + icon + mksquashfs + checksum.
- The **PowerShell tool does not return stdout**: redirect to a file and read it.
- The **execution policy blocks `.ps1`**: add
  `Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass -Force`.
- The **suite must run outside the sandbox**: `tests/run.ps1` deletes its own
  scratch directory under `build/tests/` and the delete guard refuses otherwise.
- **Never edit `src/` while the suite is running** — each test compiles the
  sources at that moment, so the run mixes old and new code.
- `tests/test_world.c:18` has a pre-existing `-Wunused-parameter` warning that
  aborts the suite when stderr is merged into PowerShell's error stream.
  Harmless under the project's own entry point; left alone.
- The sandbox can block process execution (bash needs `netapi32.dll`, PowerShell
  needs `...\Sorting\sortdefault.nls`); ask the user to relax the rules then.
- `zig cc` occasionally returns a bare `error: Unexpected` under memory pressure;
  retrying works. It rejects `-Wl,-Map` — to measure a static ELF's BSS, sum
  `p_memsz - p_filesz` over the `PT_LOAD` program headers.

## Doc index worth keeping

- `docs/LOD1_PERFORMANCE.md` — the LOD1 regression: measurements, cause, fix,
  rejected experiments.
- `docs/LOD1_DEBUG.md` — instrumentation and why the "rectangular horizon
  barrier" is worldgen terrain plus shading defects, not a cache/LOD/fog edge.
- `scripts/height_profile.c` — prints the generator's surface height along a
  line; run it before blaming the renderer for a silhouette.
