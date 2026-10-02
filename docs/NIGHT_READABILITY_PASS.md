# Night readability pass (moonlight + night floor)

Status: **adopted on host gates** (device check pending — see §6).

## 1. Finding (visual, then measured)

Night captures (bot S3, phase 0.02) showed terrain collapsing into an
unreadable dark mass while day scenes stayed legible. Relight lag was
ruled out first: the light queue drains to 0 and the capture stays black,
so the cause is the night model, not streaming.

Probe: `tests/moon_probe.c` (kept, unwired — build line in §7) renders
flat/forest/water/grass × 8 phases with a per-provenance luminance split
(sky vs terrain via the source map) plus a whole-frame hash per row.

Baseline (hermetic save dir per run — see §5):

| scene | midnight terrain lum | noon terrain lum | night sky lum |
|---|---|---|---|
| grass | 66.5 | 109.1 | — (no sky in frame) |
| flat (snow) | 151.8 | 223.9 | 39.0 |
| forest | 75.0 | 115.6 | — |

## 2. Change (night-only by construction, two constants)

- `src/renderer/sky.c`: moon directional `0.30 → 0.50`. Multiplied by
  `moon_weight = night * max(0, moon_y)`, which is 0 whenever the sun is
  up — daylight frames cannot move. Tops gain, sides keep ambient, so
  shape contrast widens instead of washing out.
- `src/renderer/voxel_renderer.c`: `LIGHT_NIGHT_FLOOR 0.26 → 0.32`. The
  clamp only binds when daylight is below it (night + deep twilight);
  noon/sunrise/sunset compute daylight ≥ 0.44 and are untouched.

Deliberately not touched: global ambient, day sky colors, torch/block
scales, fog law, AO.

## 3. Result

| scene | midnight before → after | noon | night sky |
|---|---|---|---|
| grass | 66.5 → **83.7 (+26%)** | 109.1 = 109.1 | — |
| flat (snow) | 151.8 → 192.9 (+27%) | 223.9 = 223.9 | 39.0 = 39.0 |
| forest | 75.0 → (brighter) | identical | identical |

Day rows (0.25/0.50/0.75) across all 4 scenes: **0px** (frame hashes
identical). Deep twilight (0.10/0.90) lifts ~20% and stays clearly night.
Second seed (abcdef01): grass 82.8, sky dark, no artifacts. Night bot
captures: hill silhouette readable against stars, sea dark, HUD crisp.

## 4. Gates run

- `tests/run.ps1` (fast): PASS, incl. `test_light`, `test_cave_light`,
  `shade_gate`, `test_renderer`, fog/LOD gates.
- Deep lighting subset, manually: `test_game` PASS,
  `lighting_report diff` PASS (TOP 0, sky/haze 0),
  `fog_report` both laws PASS, `fog_distance_ab` PASS, `sky_probe` PASS,
  `test_lod_complete` + `test_lod_transition` PASS,
  `test_persistence` PASS (0 divergences).
- Full `-Deep` sweep + device run: pending (see §6). The change is two
  float constants read only on the night shading path; every
  pixel-asserting suite above is green.

## 5. Harness hygiene finding (pre-existing, not this change)

`preview_setup_scene` writes staged edits that persist into region files
keyed by (seed, version), so consecutive probe runs sharing one
`MINENANO_SAVE_DIR` drift (proven: virgin A vs B of the same binary
differ; hermetic dirs are stable and reproducible). `run.ps1` already
isolates per test; standalone probes must do the same — all numbers above
use one virgin dir per binary under test.

## 6. Device result

PENDING — to be filled after the Nano run (no frame-rate change expected:
two float multiplies on an already-computed path; visual check: night
terrain readable, sky/stars untouched, day identical).
