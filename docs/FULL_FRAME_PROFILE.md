# The full frame, priced end to end

**Status:** measured on the host, observability only. Nothing in this
document changes a policy, a budget, or a line of shipping code. The
harness is `tests/frame_profile.c` (tracked helper, committed in
`fc29f7e` and unchanged through HEAD; see §11 for the pinned A/B); the
game, the renderer and the loop are untouched.

**Why this document exists.** The renderer has a benchmark
(`tests/automated_benchmark.c`) and a calibrated device model
(`docs/NANO_PERFORMANCE_PROFILE.md`), but both of them price
`voxel_renderer_draw` and nothing else. `docs/FPS_OPPORTUNITIES.md` S7
says outright that the simulation substeps and the two streaming steps
never appear in the 67.04 / 95.65 ms the device profile reports -- so
the "traversal is 69-89% of the frame" claim had never been tested
against the frame the player actually waits for. This document is step
2 of that section's recommended order: measure the non-render frame
first, decide about levers second. No lever is pulled here.

**Headline (host, 240x240, scene "flat", seed 0x51ed2701).**
In steady play the renderer is 99.2-100% of the busy frame; the
simulation is 0.01-0.04%; streaming while walking is 0.3-0.8%.
The only thing that ever takes the frame away from the renderer is a
window refill: 11.6-17.5% of the mean frame after a 160-block teleport,
17.4-28% during a world load, and every one of the 146 frames over
20 ms of streaming in the whole 9000-frame run. The worst frame in the
run is 123.3 ms, of which 109.3 ms is streaming.

## 1. Method

`tests/frame_profile.c` transcribes the shipping loop
(`src/main.c:280-345`), it does not redesign it: same `FIXED_STEP =
1/60`, same `MAX_SUBSTEPS = 5`, same accumulator policy (drop the
remainder once the cap is hit), same ordering of `game_update` and
`game_load_progress` inside the substep, same `game_perf_sample` call.
Each rendered frame is timed in five terms:

* `input` -- the scenario's own step (a teleport, a save+load) plus the
  empty event consume. `main.c`'s SAVE/LOAD handlers would land here.
* `sim` -- `game_update`, summed over the substeps the frame ran.
* `stream` -- `game_load_progress`, summed over the same substeps. It
  carries BOTH streams, because `game.c:1010-1013` runs `game_step_lod`
  (LOD1/LOD2) and `world_stream_step` inside the same progress call.
* `render` -- `voxel_renderer_draw`.
* `other` -- the residual: `game_perf_sample`, the loop bookkeeping,
  and the cost of the timing itself. If the four terms do not explain
  the frame, it shows up here.

The frame's wall time is MODELLED, never slept for: `dt_N =
max(work_{N-1}, frame_budget)`. That is what `main.c`'s `dt = now -
previous` observes when the poll either sleeps out the 33.3 ms budget
or is woken by the work itself; sleeping here would burn the same wall
time through a 15.6 ms Windows timer and buy a different substep count
for the same reason. The mean modelled frame is 33.3 ms with exactly
2.0 substeps everywhere except inside streaming events, which is the
sanity check that the transcription behaves like the ship loop.

Five scenarios x two configs x three presets, 300 frames per row,
30 rows, 9000 frames. Machine quiet during the run (no parallel
builds); elapsed 2.48 min.

* `nostream` -- standing still, both windows drained. The control: the
  frame with nothing left to stream.
* `recenter` -- one 160-block teleport, then standing still. A full
  window refill while gameplay keeps running (`world_ready` stays 1).
* `postload` -- save + load, then the frames of the reload. 112 of the
  300 frames are loading frames (`world_ready` 0, renderer draws only
  the progress bar at `voxel_renderer.c:4657`).
* `walk` -- walking at 3.2 blocks/s, window follows. 32 blocks in
  10 s: leaves the inner 3x3 near the end, so at most one shift.
* `sprint` -- sprinting at 5.2 blocks/s, window follows. 52 blocks in
  10 s: crosses the inner window and forces shifts mid-row.

Configs `lod_off` / `lod_on` and presets `short` / `normal` / `far`
are set exactly as `apply_config()` in `tests/automated_benchmark.c`
sets them. Every row starts from the same scene, the same seed and a
drained stream state, so a row reproduces by re-running the command.

What the run is NOT: there are no block edits, so `game_save` never
runs inside a timed frame and the autosave path (which only fires on a
revision change, `game.c:1914-1919`) costs nothing here. There are no
menus, no item entities, no furnaces burning, no particles beyond the
ambient. The camera looks at the "flat" ground scene, not at the
benchmark's ten scenes. All numbers below are host numbers (S8).

## 2. Reconciliation: the four terms explain the frame

`other` is 0.0003-0.0005 ms mean everywhere, 0.0088 ms worst frame in
9000. `input` is 0.0001-0.0002 ms mean in every row except `postload`,
where the single `game_load` frame (manifest parse, up to 6.74 ms in
`postload/lod_off/normal`) dilutes to 0.0008-0.0226 ms mean and at most
0.19% of share. Nothing is missing: `work = input + sim + stream +
render + other` holds to within a microsecond-scale residual, so every
share below is a share of a fully accounted frame.

## 3. Steady play: the renderer owns the frame

`nostream` / `walk` / `sprint`, all presets, both configs (means;
full rows in S5):

* render: 99.21-99.98% of work (10.95-21.40 ms depending on preset).
* sim (`game_update` over the substeps): 0.002-0.006 ms mean,
  0.01-0.04% of share. Worst `sim` frame in the run is 0.78 ms, a
  single-frame outlier that shares its frame with a 52.55 ms render
  (frame 172, `nostream/lod_off/normal`) -- system jitter, not game
  logic; there is no edit, no save and no autosave inside it.
* stream while walking/sprinting: 0.065-0.098 ms mean, 0.33-0.75%.
  Incremental window shifts are exercised (105 `walk` and 147 `sprint`
  frames do more than 0.5 ms of streaming) and the most expensive
  shift frame in play is 1.33 ms. The drain control (`nostream`) sits
  at 0.001 ms: the "both windows drained" setup holds.
* `other`: under 0.01% everywhere.

Play-only distribution over 5400 frames: work p50 15.27 ms, p95
21.62 ms, p99 24.93 ms, max 52.56 ms. 99% of play frames finish under
25 ms of busy work on the host.

## 4. Streaming events: the only thing that moves the needle

A full window refill -- teleport or load -- is the only event in the
run that takes a double-digit share away from the renderer, and it
owns the entire tail:

* `recenter` (gameplay running, window refilling underneath it):
  stream mean 1.86-2.57 ms, 11.6-17.5% of the frame; stream p99
  43.7-64.7 ms; stream max 77.8-82.5 ms. Render share falls to
  82.5-88.4%.
* `postload` (112 loading frames of 300, then play): stream mean
  2.66-2.94 ms, 17.4-28.0% of the frame; stream p99 66.9-85.3 ms;
  stream max 83.6-109.3 ms. Render share falls to 72.0-82.5% --
  diluted, because a loading frame renders only the progress bar
  (~0.01 ms) while the stream term does the refill.
* 146 of 9000 frames (1.6%) spend more than 20 ms in streaming: 73 in
  `recenter`, 73 in `postload`, zero in play. 141 frames (1.57%) exceed
  the 33.3 ms budget: 63 + 73 in the two refill scenarios, 3 in
  `walk`, 2 in `nostream`.
* The worst frame in the run is `postload/lod_off/normal` frame 123:
  work 123.3 ms = stream 109.3 + render 14.0, 5 substeps. Per
  `docs/STREAMING_COST_REPORT.md:33` a LOD1 chunk costs ~38.2 ms on
  the host, so a 5-substep frame can stack several of them; that is
  exactly what the max column shows.
* 58 frames hit the `MAX_SUBSTEPS = 5` cap (19 `recenter`, 39
  `postload`): on those frames `main.c` drops the accumulator
  remainder, i.e. simulation time is lost while streaming catches up.

Ordering of streaming cost, cheapest first: drained ~0 ms; walking
shifts 0.07 ms mean / 1.33 ms max; teleport refill 1.9-2.6 ms mean /
82.5 ms max; load refill 2.7-2.9 ms mean / 109.3 ms max.

## 5. Tables per preset (means)

> **Caveat (2026-10-04):** the short/normal rows below are not reproducible
> from the committed tree they were measured on; §11 has the pinned A/B
> that shows today's tree is *faster* there and explains the old numbers.

`work` is the busy frame in ms; shares are of `work`.

### preset=short

| scenario | config | work | render ms (%) | sim ms (%) | stream ms (%) | other ms |
|---|---|---|---|---|---|---|
| nostream | lod_off | 11.21 | 11.20 (99.96) | 0.003 (0.02) | 0.00 (0.01) | 0.0003 |
| recenter | lod_off | 14.69 | 12.11 (82.48) | 0.003 (0.02) | 2.57 (17.50) | 0.0004 |
| postload | lod_off | 9.68 | 6.97 (71.98) | 0.002 (0.02) | 2.71 (27.98) | 0.0004 |
| walk | lod_off | 12.16 | 12.09 (99.41) | 0.004 (0.03) | 0.07 (0.55) | 0.0003 |
| sprint | lod_off | 12.22 | 12.13 (99.21) | 0.004 (0.03) | 0.09 (0.75) | 0.0004 |
| nostream | lod_on | 10.95 | 10.95 (99.97) | 0.002 (0.02) | 0.00 (0.01) | 0.0003 |
| recenter | lod_on | 14.00 | 12.13 (86.69) | 0.003 (0.02) | 1.86 (13.29) | 0.0004 |
| postload | lod_on | 9.55 | 6.89 (72.14) | 0.002 (0.02) | 2.66 (27.83) | 0.0003 |
| walk | lod_on | 12.53 | 12.46 (99.44) | 0.004 (0.03) | 0.07 (0.52) | 0.0003 |
| sprint | lod_on | 13.28 | 13.18 (99.23) | 0.005 (0.04) | 0.10 (0.73) | 0.0004 |

### preset=normal

| scenario | config | work | render ms (%) | sim ms (%) | stream ms (%) | other ms |
|---|---|---|---|---|---|---|
| nostream | lod_off | 16.01 | 16.00 (99.95) | 0.006 (0.04) | 0.00 (0.01) | 0.0005 |
| recenter | lod_off | 16.16 | 14.23 (88.08) | 0.003 (0.02) | 1.92 (11.90) | 0.0004 |
| postload | lod_off | 12.07 | 9.10 (75.44) | 0.002 (0.02) | 2.94 (24.35) | 0.0004 |
| walk | lod_off | 15.52 | 15.44 (99.53) | 0.005 (0.03) | 0.07 (0.43) | 0.0004 |
| sprint | lod_off | 15.49 | 15.39 (99.37) | 0.005 (0.03) | 0.09 (0.60) | 0.0003 |
| nostream | lod_on | 13.86 | 13.86 (99.97) | 0.003 (0.02) | 0.00 (0.01) | 0.0004 |
| recenter | lod_on | 15.33 | 13.40 (87.40) | 0.003 (0.02) | 1.93 (12.57) | 0.0004 |
| postload | lod_on | 11.52 | 8.81 (76.52) | 0.002 (0.02) | 2.70 (23.42) | 0.0004 |
| walk | lod_on | 16.59 | 16.51 (99.57) | 0.005 (0.03) | 0.07 (0.40) | 0.0003 |
| sprint | lod_on | 16.55 | 16.45 (99.41) | 0.005 (0.03) | 0.09 (0.56) | 0.0003 |

### preset=far

| scenario | config | work | render ms (%) | sim ms (%) | stream ms (%) | other ms |
|---|---|---|---|---|---|---|
| nostream | lod_off | 16.79 | 16.79 (99.98) | 0.003 (0.02) | 0.00 (0.01) | 0.0004 |
| recenter | lod_off | 16.28 | 14.39 (88.36) | 0.003 (0.02) | 1.89 (11.62) | 0.0004 |
| postload | lod_off | 13.34 | 10.63 (79.69) | 0.002 (0.02) | 2.71 (20.28) | 0.0004 |
| walk | lod_off | 15.96 | 15.87 (99.47) | 0.005 (0.03) | 0.08 (0.49) | 0.0004 |
| sprint | lod_off | 17.09 | 16.99 (99.39) | 0.006 (0.03) | 0.10 (0.57) | 0.0004 |
| nostream | lod_on | 20.98 | 20.97 (99.98) | 0.003 (0.01) | 0.00 (0.01) | 0.0004 |
| recenter | lod_on | 17.08 | 15.07 (88.26) | 0.003 (0.02) | 2.00 (11.72) | 0.0004 |
| postload | lod_on | 15.90 | 13.12 (82.51) | 0.002 (0.02) | 2.77 (17.44) | 0.0004 |
| walk | lod_on | 21.48 | 21.40 (99.64) | 0.005 (0.02) | 0.07 (0.33) | 0.0004 |
| sprint | lod_on | 20.51 | 20.41 (99.52) | 0.005 (0.02) | 0.09 (0.45) | 0.0003 |

## 6. Distribution p95/p99 (preset=far; all presets in the aggregate CSV)

| scenario | config | work p50 | work p95 | work p99 | work max | render p95 | stream p95 | stream p99 | stream max |
|---|---|---|---|---|---|---|---|---|---|
| nostream | lod_off | 16.64 | 17.72 | 18.31 | 19.03 | 17.72 | 0.00 | 0.00 | 0.00 |
| recenter | lod_off | 14.66 | 17.28 | 58.09 | 92.44 | 15.43 | 0.88 | 44.68 | 79.98 |
| postload | lod_off | 16.43 | 19.48 | 95.73 | 107.80 | 17.67 | 0.55 | 79.21 | 91.28 |
| walk | lod_off | 15.74 | 18.67 | 24.73 | 25.36 | 18.27 | 0.54 | 0.69 | 1.33 |
| sprint | lod_off | 17.33 | 20.74 | 22.41 | 25.32 | 20.34 | 0.53 | 0.73 | 0.81 |
| nostream | lod_on | 20.60 | 22.92 | 28.55 | 32.72 | 22.91 | 0.00 | 0.00 | 0.00 |
| recenter | lod_on | 15.14 | 18.06 | 78.37 | 96.25 | 16.49 | 0.90 | 64.69 | 82.52 |
| postload | lod_on | 20.24 | 23.77 | 106.74 | 110.56 | 22.39 | 0.59 | 85.28 | 90.07 |
| walk | lod_on | 21.18 | 26.70 | 32.52 | 37.34 | 26.69 | 0.52 | 0.66 | 0.97 |
| sprint | lod_on | 20.39 | 22.78 | 24.19 | 26.80 | 22.77 | 0.52 | 0.56 | 0.64 |

Whole run (9000 frames): work p50 14.29 ms, p95 21.67 ms, p99
56.80 ms, max 123.32 ms. The p99 is a streaming number wearing a
work label: every frame above ~40 ms is a refill frame.

## 7. The seven questions, answered

1. **How much of the frame is renderer?** 99.2-100% of the busy frame
   in steady play (all presets, both LOD configs); 82.5-88.4% across a
   teleport refill, 72.0-82.5% across a load (diluted by progress-bar
   frames). Host.
2. **How much is streaming?** ~0.001 ms drained; 0.07-0.10 ms mean
   (0.3-0.8%) walking/sprinting with 1.33 ms worst shift frame;
   1.9-2.6 ms mean (11.6-17.5%) after a teleport; 2.7-2.9 ms mean
   (17.4-28.0%) during a load; p99 44-85 ms, max 109.3 ms, all of it
   in refill frames.
3. **How much is game_update / substeps?** 0.002-0.006 ms mean,
   0.01-0.04% of share, 0.78 ms worst single frame. Not a target: even
   its worst frame is two orders of magnitude below the streaming
   tail. Substeps sit at exactly 2.0 except inside refills, where 58
   frames hit the cap of 5 and drop simulation time.
4. **How much is other?** Under 0.01% everywhere (0.0088 ms worst).
   The frame is fully accounted for; there is no unexplained fifth
   term hiding a cost.
5. **Does "69-89% DDA" still describe the full frame?** In steady
   play, yes -- by composition, not by re-measurement: the renderer is
   >=99% of the frame here, and traversal is 69-89% of the renderer
   per `docs/FPS_OPPORTUNITIES.md` S1, so traversal is ~68-88% of the
   full play frame. During refills, no: the render share itself drops
   to 72-88%, and the streaming term is the frame.
6. **Biggest component outside the renderer?** `game_load_progress`
   streaming, and specifically the full-window refill path (a LOD1
   chunk at ~38.2 ms a unit, per the streaming cost report, times up
   to 5 substeps a frame). Incremental shifts while walking are two
   orders of magnitude cheaper and never threaten the budget.
7. **Next lever worth an experiment?** Two different answers for two
   different problems, and the split is the point of this document.
   For sustained FPS in play, nothing outside the renderer competes,
   so the renderer lever list stands as written. For frame smoothness
   (the p99/tail the player feels as hitches), the lever is the refill
   policy -- bounded LOD1 work per frame -- which is a policy change
   and therefore needs its own measurement plus a gate first. Neither
   is implemented here.

## 8. HOST vs NANO: what transfers and what does not

The device profile (`docs/nano_profile-rg_nano-2026-09-25-v2.txt`)
prices whole `voxel_renderer_draw` calls at 67.04 ms (LOD OFF) and
95.65 ms (LOD ON) and has stages for pixels, shading, texels,
world lookups, DDA and section skips. It has NO stage for a simulation
substep and NO stage for a streaming unit -- int_math, float_math,
memcpy, mem_scan price fragments of them at best, and none prices
worldgen, region I/O or the LOD1 build. So:

* What transfers: the STRUCTURE. Which term dominates when (renderer
  in play, streaming in refills, sim never) is a property of the code
  path, not of the clock speed.
* What does not transfer: the MAGNITUDES of sim and stream. Applying
  the calibrated model to those two terms would be an invention, and
  this document does not do it. The device's worst frames during a
  refill -- the ones that matter most on 64 MB with a microSD -- are
  unmeasured and unknown.
* The recommendation that follows is a measurement task, not an
  optimisation: the device profile needs sim/stream calibration
  stages (or a device-side run of this same decomposition) before any
  host streaming number can be quoted as a Nano number. Not done here.

## 9. What this does not say (limits)

* No edits: the edit-then-save frame (dirty column commit, sync cost)
  is not exercised. The pre-A1 "94-125 ms" figure in
  `docs/LIMITATIONS.md` is retired by the accompanying doc fix; no
  replacement number is offered here -- the Hitch task's step 2 owns
  that measurement.
* No autosave: `game_save` never runs inside a timed frame (it only
  fires on a revision change and there are none).
* One scene: "flat" ground, level camera. The benchmark's ten scenes
  would move the render term; they would not move the conclusion,
  because the conclusion is about shares, and the non-render terms
  are scene-independent to first order.
* Host timers only (QueryPerformanceCounter). The dt is modelled per
  S1; a slept dt would change substep counts through the 15.6 ms
  Windows timer granularity.
* `walk` barely reaches the window edge (one shift at most);
  `sprint` exercises shifts mid-row. A long-march scenario that
  crosses several windows was not run; the teleport covers the refill
  shape at higher amplitude.

## 10. Reproduce

Build (no warnings; the binary is `build/tests/frame_profile.exe`):

```text
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING -I include -I src/game -I src/renderer -I src/platform/rg_nano -I tests tests/frame_profile.c tests/preview_scenes.c src/game/shapes.c src/game/game.c src/game/save.c src/game/world.c src/game/region_store.c src/game/worldgen.c src/game/lod.c src/game/lod2.c src/renderer/sky.c src/renderer/voxel_renderer.c -lm -o build/tests/frame_profile.exe
```

Run (machine quiet; the save dir must be a fresh temp dir so every
row starts from the same world):

```text
$d = 'build/frame-profile'
Remove-Item -Recurse -Force $d -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path ($d + '/save') | Out-Null
$env:MINENANO_SAVE_DIR = $d + '/save'
./build/tests/frame_profile.exe assets/minenano-atlas.ppm 300 --raw=$d/raw.csv 1> $d/aggregate.csv 2> $d/run.log
```

Artifacts (regenerable in ~2.5 min; `build/` is gitignored, so these
paths are the artifacts, not commits):

* `build/frame-profile/raw.csv` -- 9000 per-frame rows
  (scenario,config,preset,frame,work,input,sim,stream,render,other,
  frame,substeps,stream_calls,ready).
* `build/frame-profile/aggregate.csv` -- 30 rows, one per
  scenario x config x preset, with mean/median/p95/p99/max per term
  plus shares, loading/ready counts and the counting-pass counters
  (rays, lod cells, lookups, skips).
* `build/frame-profile/run.log` -- the stderr summary table plus the
  run parameters (seed, frames, budget, fps mode).
* This document -- the interpretation. The CSVs are the evidence;
  every table above is a transcription of them, checkable with:
  `Import-Csv build/frame-profile/aggregate.csv`.

---

## 11. Update 2026-10-04 — re-profile after Iteration 54

Same harness, same command as §10, two consecutive runs on the current tree
(`build/frame-profile/{run,run2}.log`, `aggregate{,2}.csv`; 9000 frames
each). The clouds pass of the same date is included in both runs; it is
cost-neutral by construction — the `sample_cloud` call count and the
per-pixel path did not change, only an `lerp` weight and a static table.

**Run-to-run spread today: ≤3,7% no pior caso** (uma linha de `sprint`),
**<1% na maioria das linhas** — o mesmo binário reproduz a si mesmo.

**A forma do frame não mudou** (§3–§4 continuam verdadeiras):

* jogo estável (`nostream`/`walk`/`sprint`, todos os presets, ambas as
  configs): render **99,4–100%** do `work`; sim 0,001–0,003 ms; stream
  0,001–0,09 ms.
* só os eventos de refill tiram fatia: `recenter` stream 4,99–5,04 ms
  (22,9–26,2%), `postload` stream 6,45–6,50 ms (33,4–37,7%); a fatia do
  render cai para 73,8–77,1% / 66,3–66,6%.

**Correção (mesma data, mais tarde): o gap foi atribuído com A/B
intercalado.** O harness é **versionado** — `tests/frame_profile.c` foi
commitado em `fc29f7e` (2026-09-29 17:13) e seu blob é idêntico ao do HEAD
(`85ea6fa7…`) —, então a árvore baseline foi reconstruída pinada e rodada
intercalada com a de hoje. Método, evidência e cadeia de bisect em
`docs/FRAME_PROFILE_AB_INVESTIGATION.md`. Duas duplas intercaladas de full
runs (médias `lod_on`, ms):

| linha | pinado fc29f7e | HEAD hoje | razão HEAD/pinado |
|---|---:|---:|---:|
| nostream short | 25,56 / 26,35 | 16,97 / 16,95 | 0,64–0,66 |
| walk short | 25,91 / 25,75 | 22,08 / 21,68 | 0,84–0,85 |
| nostream normal | 25,87 / 26,27 | 23,53 / 22,50 | 0,86–0,91 |
| walk normal | 35,09 / 25,02 | 26,25 / 30,11 | 0,75–1,20 |
| nostream far | 22,14 / 23,19 | 36,74 / 26,01 | 1,12–1,66 |
| walk far | 21,98 / 23,92 | 33,28 / 31,57 | 1,32–1,51 |
| recenter normal (termo stream) | 2,34 / 2,56 | 5,64 / 5,44 | ×2,13–2,41 |
| postload normal (termo stream) | 5,11 / 5,17 | 8,02 / 7,90 | ×1,53–1,57 |

* **short/normal: os "+40/+48%" eram artefato de baseline, não
  regressão.** O próprio commit que contém a §5 mede `nostream lod_on
  short` **25,6 ms**, não os 10,95 ms de §5 (o `lod_off short` do pinado dá
  24,3 vs 11,21 de §5; o far do pinado, 22,1, bate com os 20,98). §5 não é
  reproduzível como configuração — o candidato natural é um estado não
  commitado da sessão de 29/09. Intercalado, o HEAD é **mais rápido**
  nessas linhas (até 0,64×).
* **far: regressão real, +10–16%**, em dois passos: worldgen v6
  (`1204943`: +5,6%, mais células LOD1 amostradas: 655 670 → 761 597) e
  `bc5ea30` ("world-first LOD, 16 LOD slices": +8,7% com os mesmos
  contadores) — `nostream far` 24,5 → 28,1 ms na cadeia pinada.
* **stream (recenter): regressão real, ×2,1–2,5.** Origem: o custo de
  derivação LOD1 do worldgen v6 (`1204943`: recenter stream 28–33 ms),
  contido para ~16–20 ms por `bc5ea30..604d7a3` e para ~5,7 ms pelo memo
  de superfície de `b6db6f1`, sem voltar aos 2,3–3,3 ms de `fc29f7e`.

A máquina de hoje deriva muito (o mesmo binário mediu far 24,28 ms às 16h
e 26–37 ms à noite, com processos de fundo residentes), então só as razões
intercaladas decidem; os absolutos desta §11.0 e de §5 valem como forma,
não como régua.

O que este update **assenta**: nenhum termo mudou de lugar — sim e stream
continuam ~0 em jogo estável e o renderer continua dono do frame. As
respostas de §7 e a lista de alavancas de `FPS_OPPORTUNITIES.md` continuam
de pé (atualizadas na mesma data).
