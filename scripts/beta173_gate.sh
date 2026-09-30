#!/usr/bin/env bash
# Capture the Beta 1.7.3 visual gate scene set.
#
# argv[6] is a single selector: either a camera scene name or a HUD overlay
# name (see tests/render_preview.c), never both.
#
# Usage: bash scripts/beta173_gate.sh <before|after> [size] [face_shade 0|1] [fog_legacy 0|1]
#
# The third argument is the per-orientation factor set: 0 is the pre-pass-1
# set, 1 is the shipping set. The fourth is the fog curve: 1 is the pre-pass
# linear law, 0 is the shipping one. Both directories of a BETA173 A/B come
# from the SAME binary with only these flags differing, so no staged scene can
# drift between two builds and be mistaken for the change under test.
#
# Every scene is captured at NORMAL render distance, which is the shipping
# default (game_load_settings), plus a FAR variant of the four scenes whose
# subject is the horizon. A gate that photographed a preset nobody runs would
# measure the wrong picture.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TAG="${1:-before}"
SIZE="${2:-240}"
FACE_SHADE="${3:-1}"
FOG_LEGACY="${4:-0}"
OUT="$ROOT/build/beta173/$TAG"
EXE="$ROOT/build/tests/render_preview.exe"
ATLAS="$ROOT/assets/minenano-atlas.ppm"
PY="${PYTHON:-python}"

mkdir -p "$OUT"
cd "$ROOT" || exit 1

# name|selector|dist|size|hud|day_phase
#   dist: 0 SHORT, 1 NORMAL (shipping default), 2 FAR
#   hud:  -1 leaves it on as the device shows it, 0 takes it off
scenes=(
  "01-forest-day|forest|1|$SIZE|-1|0.50"
  "02-mountain|overlook|1|$SIZE|-1|0.50"
  "03-beach-ocean|beach|1|$SIZE|-1|0.50"
  "04-river-water|water|1|$SIZE|-1|0.50"
  "05-sunset|overlook|1|$SIZE|-1|0.75"
  "06-night|overlook|1|$SIZE|-1|0.00"
  "07-water-land-border|border|1|$SIZE|-1|0.50"
  "08-grass-close|grass|1|$SIZE|0|0.50"
  "09-hud-health|health|1|$SIZE|-1|0.50"
  "10-inventory|inventory|1|$SIZE|-1|0.50"
  "11-crafting|crafting|1|$SIZE|-1|0.50"
  "12-sky-noon|sky|1|$SIZE|-1|0.50"
  "13-cave|cave|1|$SIZE|-1|0.50"
  "14-cave-torch|cave-torch|1|$SIZE|-1|0.50"
  "15-village|village|1|$SIZE|-1|0.50"
  "16-mining-cracks|mining|1|$SIZE|-1|0.50"
  "17-forest-far|forest|2|$SIZE|-1|0.50"
  "18-mountain-far|overlook|2|$SIZE|-1|0.50"
  "19-village-far|village|2|$SIZE|-1|0.50"
  "20-beach-far|beach|2|$SIZE|-1|0.50"
  "21-beach-176|beach|1|176|-1|0.50"
)

fail=0
for entry in "${scenes[@]}"; do
  IFS='|' read -r name sel dist size hud phase <<<"$entry"
  ppm="$OUT/$name.ppm"
  png="$OUT/$name.png"
  # yaw/pitch are ignored by a named scene (it places its own camera), so they
  # are passed as 0/-0.18 and only matter for the HUD-overlay selectors.
  "$EXE" "$ppm" "$ATLAS" 0 -0.18 "$phase" "$sel" "$dist" -1 \
      -1 -1 -1 0 "$size" -1 1 1 1 1 "$hud" "$FACE_SHADE" "$FOG_LEGACY" >/dev/null
  rc=$?
  if [ $rc -ne 0 ]; then echo "FAIL($rc) $name"; fail=1; continue; fi
  "$PY" "$ROOT/scripts/ppm_to_png.py" "$ppm" "$png" >/dev/null 2>&1
  rc=$?
  if [ $rc -ne 0 ]; then echo "PNGFAIL($rc) $name"; fail=1; continue; fi
  echo "ok $name"
done
exit $fail
