#!/usr/bin/env bash
# BETA173 fog-distance gate: the nine scenes the fog distance decides, captured
# at every candidate configuration from ONE binary.
#
# The preset is NOT modified by this script: the ray budget, the fog end and the
# texture cutoff are pinned on the command line (argv[9]/[10]/[14]), which is the
# same diagnostic override `fog_report` and the earlier distance experiment used.
# Every arm therefore differs from every other arm in exactly those three
# numbers, and in nothing else: same binary, same seed, same scene, same camera,
# same day phase, same lighting, same LOD, same occupancy and column-range
# settings (all three presets are NORMAL-like, skip off).
#
# Usage: bash scripts/beta173_fogdist.sh [size]
#
# Arms (steps, fog, texture cutoff):
#   n15     {30, 15, 15}  the shipping preset, for reference
#   n24s30  {30, 24, 24}  fog 24 with the shipping budget kept
#   n24     {48, 24, 24}  fog 24 with the preset's 2x budget convention
#   n30s40  {40, 30, 30}  fog 30 with a 10-block margin
#   n30     {60, 30, 30}  fog 30 with the 2x convention
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SIZE="${1:-240}"
OUT="$ROOT/build/beta173/fogdist"
EXE="$ROOT/build/tests/render_preview.exe"
ATLAS="$ROOT/assets/minenano-atlas.ppm"
PY="${PYTHON:-python}"

mkdir -p "$OUT"
cd "$ROOT" || exit 1

# name|selector|day_phase
scenes=(
  "village|village|0.50"
  "water-land|border|0.50"
  "mountain|overlook|0.50"
  "forest|forest|0.50"
  "beach|beach|0.50"
  "cave|cave|0.50"
  "cave-torch|cave-torch|0.50"
  "sunset|overlook|0.75"
  "night|overlook|0.00"
)

# arm|steps|fog|cutoff
arms=(
  "n15|30|15|15"
  "n24s30|30|24|24"
  "n24|48|24|24"
  "n30s40|40|30|30"
  "n30|60|30|30"
)

fail=0
for arm in "${arms[@]}"; do
  IFS='|' read -r tag steps fog cutoff <<<"$arm"
  dir="$OUT/$tag"
  mkdir -p "$dir"
  for entry in "${scenes[@]}"; do
    IFS='|' read -r name sel phase <<<"$entry"
    ppm="$dir/$name.ppm"
    png="$dir/$name.png"
    "$EXE" "$ppm" "$ATLAS" 0 -0.18 "$phase" "$sel" 1 -1 \
        "$fog" "$steps" 0 0 "$SIZE" "$cutoff" 1 1 1 0 -1 1 0 >/dev/null
    rc=$?
    if [ $rc -ne 0 ]; then echo "FAIL($rc) $tag/$name"; fail=1; continue; fi
    "$PY" "$ROOT/scripts/ppm_to_png.py" "$ppm" "$png" >/dev/null 2>&1
    rc=$?
    if [ $rc -ne 0 ]; then echo "PNGFAIL($rc) $tag/$name"; fail=1; continue; fi
  done
  echo "ok $tag"
done
exit $fail
