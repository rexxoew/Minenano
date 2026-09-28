# Minenano — project notes

## What this project is

Original voxel game for the Anbernic RG Nano (ARMv7 Cortex-A7, 64 MB RAM,
240×240, software rendering). C11, no third-party runtime deps beyond libc/libm.
Not Minecraft; assets and code are original. Target toolchain: Zig 0.13
(`zig cc`), host tests on x86_64-windows-gnu, release on arm-linux-musleabihf.

## Conventions the user cares about

- **Committing: only when the user asks, and never `--no-verify`.** The old note
  here said the Git index had no write permission and to never `git add`/`git
  commit` — **that was wrong**: `git add` works (verified 2026-09-27). The user
  asked for a checkpoint commit that day, so the standing rule is now "commit
  when asked". The repo-local identity is **`Minenano <dev@minenano.local>`**
  (the last commits before this used it; it was unset and had to be configured).
  **Check first whether another front is mid-work** — this tree is shared, so a
  blanket `git add -A` sweeps up in-flight files that are not yours.
- **Do not overwrite `docs/images/` screenshots.** New captures go to `build/`.
- **Do not claim RG Nano performance without a physical test.** Host numbers
  are regression signals only.
- Keep legacy `minenano-save.dat` (v5–v12) intact — never read, write or delete.
- `docs/superpowers/specs` and `docs/superpowers/plans` hold the approved design
  and the three implementation plans (spawn/mining, MNR2 streaming, worldgen).

## Architecture facts worth remembering

- World: finite 864×864×128; 54×54 chunk columns (16×16), 8 sections of 16³,
  4×4 region files. Cache = 5×5 columns (~1.6 MiB) in a fixed pool. 7×7 exists
  but is disabled until a device benchmark.
- `world_stream_step` = at most one 16³ section of work per call, no threads.
- `UNLOADED`/`OUTSIDE` are never air: reads → bedrock, writes rejected,
  renderer stops in haze.
- `world_request_window` defers a shift while any column is `DIRTY`.
- `worldgen_block_at` is a complete oracle (terrain + trees + structures) and
  must stay byte-identical to `worldgen_generate_section`; the border test in
  `tests/test_worldgen.c` enforces this.
- Saves: MNR2 `world.dat` + `r.<x>.<z>.mnr`, two-slot alternating index,
  per-section checksums.
- Renderer: `cast` resolves the chunk column once and indexes locally; AO reuses
  that column; grass/leaves tint from the cached biome mask (no per-pixel noise).
- **Two occupancy skips, same rule at two levels.** The detailed walk skips a
  16³ block section flagged all-air; the distant (LOD1) walk skips a 16³-cell
  LOD1 section the same way. Both jump to the section exit and both require
  *strict* progress in `t` (`exit_t > travelled`) — the exit is measured from
  the camera origin, so an origin sitting exactly on a section face otherwise
  computes `t = 0` and cycles between two cells forever. Both have byte-identity
  tests; neither may be removed without re-measuring.
- `lod1_probe` returns the cell value *and* the section flag from one chunk
  lookup. Asking separately cost a second chunk resolution per distant step.
- `MAX_FOG` is 1.00 and the texture distance equals the fog distance. Together
  these make the haze path (`BLOCK_UNLOADED`) *provably* the same colour as
  fully fogged terrain, so the distant cache edge is invisible by construction.
  Anything less leaves a flat slab of terrain colour at the horizon.
- `shade_hit` resolves the hit's own column once. A hit the detailed walk
  produced always resolves; a hit the LOD1 level produced never does. When it
  does not resolve there is no contact shading and no biome lookup — counting
  `UNLOADED` neighbours as solid is right at a streaming border and wrong for a
  whole horizon (it darkened every distant pixel by 28%).
- `L` is a tap/hold button: tap places, hold is the modifier
  (`input_events.c`, `L_IDLE/PENDING_TAP/HELD/CHORD`, 160 ms default,
  configurable). One press → at most one interpretation. The chord state must be
  read *before* `rg_nano_map_input` runs, because the mapper clears
  `select_chorded` on release.
- Host frame-time variance on this machine is ±20% run to run. **Do not report a
  sequential A/B.** Use the interleaved A/B in `tests/lod_benchmark.c`:
  alternate the two states block by block ~9 times and take the median of the
  per-repetition deltas. Quote cell counts next to the times.
- **Prove visual equivalence with provenance, not by eye.** The renderer can
  report per pixel which path produced it (`voxel_renderer_set_source_map`,
  codes MISS/LOD0/LOD1/HAZE/WATER). "The near field is unchanged" then becomes:
  the two frames agree on which pixels are detailed, and every detailed pixel
  is byte-identical. The only exception is translucent water, bounded by
  `WATER_BLEND`/256 and checked by the harness.
- `PERF OVERLAY` (pause menu) draws FPS, frame ms, RSS and a fixed-step stall
  count on the panel — the on-device measurement instrument. It is runtime-only
  and must never be written to `minenano.cfg`. Device procedure:
  `tests/benchmark-device.md` §6-7.

## Docs added in iteration 18

- `docs/LOD1_PERFORMANCE.md` — the LOD1 regression: measurements, cause, fix,
  before/after, rejected experiments.
- `docs/LOD1_DEBUG.md` — instrumentation, diagnostic captures, and why the
  "rectangular horizon barrier" is worldgen terrain plus three shading defects,
  not a cache/LOD/fog edge.
- `scripts/height_profile.c` — prints the generator's surface height along a
  line; use it before blaming the renderer for a silhouette.

## Build / test commands

- Host suite: `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1`
- ARM binary: `... -File .\build.ps1`
- OPK + checksum: `... -File .\build-opk.ps1` (verify `dist/SHA256SUMS.txt`)
- Benchmark: `... -File .\tests\benchmark-renderer.ps1`
- Preview: `... -File .\tests\render-preview.ps1 -OutputName <name> -Overlay <none|mining|crafting|furnace|inventory|worldgen|mainmenu|settings|status|modifier>`
- LOD A/B + occupancy-skip proof: `... -File .\tests\lod-benchmark.ps1 -Frames 40`
- Renderer preview also takes `-Lod 0/1`, `-Fog`, `-Steps`, `-Skip`, `-LodDist`,
  `-Height`, `-Size` for the horizon diagnostics (see `docs/LOD1_DEBUG.md`).

## Environment quirks

- The sandbox can block process execution (bash needs `netapi32.dll`, PowerShell
  needs `C:\WINDOWS\Globalization\Sorting\sortdefault.nls`). If builds fail with
  those errors, ask the user to relax the sandbox rules.
- `zig cc` occasionally returns a bare `error: Unexpected` under memory
  pressure; retrying works. Host has hit fork/cygheap failures before.
