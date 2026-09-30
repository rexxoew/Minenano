#!/usr/bin/env bash
# Capture the LEAVES REVERT A/B: the atlas from BEFORE the palette pass against
# the shipping atlas.
#
# Art-direction decision (see docs/BETA173_PALETTE_PASS.md): the new leaves were
# REJECTED and the old ones restored. Everything else in the palette pass stays.
#
# Both arms come from ONE binary and differ only by the atlas file handed to it,
# so no staged scene can drift between two builds and be mistaken for the art
# change. The atlas is a runtime input (`voxel_renderer_load_atlas`), so this is
# the same "one binary, one flag" contract the scene gate uses.
#
#   arm A (before) = the atlas from BEFORE the palette pass: old leaves AND the
#                    old non-leaf colours. It is the only pre-revert atlas
#                    preserved on disk; the atlas carrying the REJECTED new
#                    leaves was overwritten when the revert was applied and was
#                    not kept, so this pair does NOT isolate the leaf art alone
#                    — it differs in the leaves AND the P0/P1 colour set.
#   arm B (after)  = the shipping atlas: restored old leaves, 1-in-11 cutout,
#                    new P0/P1 colours. Identified independently of any label:
#                    tile 6 has 16 alpha-0 texels, exactly what leaf_hole(span
#                    11) produces.
#
# The shipping leaf art is proved by REGENERATION, not by this pair: running
# scripts/generate_texture_atlas.py does not change a single byte of
# assets/minenano-atlas.ppm (hash 10276b1b1800418c... before and after), and the
# regenerated tile 6 carries the 16 alpha-0 texels of leaf_hole(span 11).
#
# Usage: bash scripts/beta173_leaves_revert.sh [size]
#
# The scene order puts the leaves' own subjects first: forest-day, forest-far,
# mountain, village, cave, grass-close, then the rest of the 21-scene gate.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SIZE="${1:-240}"
EXE="$ROOT/build/tests/render_preview.exe"
ATLAS_BEFORE="$ROOT/build/beta173/leaves-AB-palette.ppm"
ATLAS_AFTER="$ROOT/build/beta173/leaves-AB-restored.ppm"
FACE_SHADE=1
FOG_LEGACY=0
PY="${PYTHON:-python}"

for f in "$EXE" "$ATLAS_BEFORE" "$ATLAS_AFTER"; do
  if [ ! -f "$f" ]; then echo "MISSING $f" >&2; exit 2; fi
done

# name|selector|dist|size|hud|day_phase
# dist: 0 SHORT, 1 NORMAL (shipping default), 2 FAR
# hud:  -1 leaves it on as the device shows it, 0 takes it off
scenes=(
  "01-forest-day|forest|1|$SIZE|-1|0.50"
  "17-forest-far|forest|2|$SIZE|-1|0.50"
  "02-mountain|overlook|1|$SIZE|-1|0.50"
  "15-village|village|1|$SIZE|-1|0.50"
  "13-cave|cave|1|$SIZE|-1|0.50"
  "08-grass-close|grass|1|$SIZE|0|0.50"
  "03-beach-ocean|beach|1|$SIZE|-1|0.50"
  "04-river-water|water|1|$SIZE|-1|0.50"
  "05-sunset|overlook|1|$SIZE|-1|0.75"
  "06-night|overlook|1|$SIZE|-1|0.00"
  "07-water-land-border|border|1|$SIZE|-1|0.50"
  "09-hud-health|health|1|$SIZE|-1|0.50"
  "10-inventory|inventory|1|$SIZE|-1|0.50"
  "11-crafting|crafting|1|$SIZE|-1|0.50"
  "12-sky-noon|sky|1|$SIZE|-1|0.50"
  "14-cave-torch|cave-torch|1|$SIZE|-1|0.50"
  "16-mining-cracks|mining|1|$SIZE|-1|0.50"
  "18-mountain-far|overlook|2|$SIZE|-1|0.50"
  "19-village-far|village|2|$SIZE|-1|0.50"
  "20-beach-far|beach|2|$SIZE|-1|0.50"
  "21-beach-176|beach|1|176|-1|0.50"
)

# The output directories reuse the before/after/diff names that
# scripts/beta173_sheet.py already assembles, with the leaves-revert set passed
# under a separate ROOT so the earlier palette gate is not overwritten.
capture() {
  local tag="$1" atlas="$2"
  local out="$ROOT/build/beta173/leaves-revert/$tag"
  mkdir -p "$out"
  local fail=0
  for entry in "${scenes[@]}"; do
    IFS='|' read -r name sel dist size hud phase <<<"$entry"
    ppm="$out/$name.ppm"
    png="$out/$name.png"
    # Nothing but the atlas path differs between the two arms; every other
    # argument is a constant of this script.
    "$EXE" "$ppm" "$atlas" 0 -0.18 "$phase" "$sel" "$dist" -1 \
        -1 -1 -1 0 "$size" -1 1 1 1 1 "$hud" "$FACE_SHADE" "$FOG_LEGACY" >/dev/null
    rc=$?
    if [ $rc -ne 0 ]; then echo "FAIL($rc) $tag $name"; fail=1; continue; fi
    "$PY" "$ROOT/scripts/ppm_to_png.py" "$ppm" "$png" >/dev/null 2>&1
    rc=$?
    if [ $rc -ne 0 ]; then echo "PNGFAIL($rc) $tag $name"; fail=1; continue; fi
    echo "ok $tag $name"
  done
  return $fail
}

echo "== arm A / before (atlas from before the palette pass) =="
capture before "$ATLAS_BEFORE"
p=$?
echo "== arm B / after (shipping atlas) =="
capture after "$ATLAS_AFTER"
r=$?
if [ $p -ne 0 ] || [ $r -ne 0 ]; then exit 1; fi

# Per-scene difference, so the sheet carries numbers and not only pictures.
mkdir -p "$ROOT/build/beta173/leaves-revert/diff"
for entry in "${scenes[@]}"; do
  IFS='|' read -r name _ _ _ _ _ <<<"$entry"
  a="$ROOT/build/beta173/leaves-revert/before/$name.ppm"
  b="$ROOT/build/beta173/leaves-revert/after/$name.ppm"
  [ -f "$a" ] && [ -f "$b" ] || continue
  "$PY" "$ROOT/scripts/ppm_diff.py" "$a" "$b" \
    --diff "$ROOT/build/beta173/leaves-revert/diff/$name-diff.ppm" \
    --json "$ROOT/build/beta173/leaves-revert/diff/$name.json" >/dev/null 2>&1 \
    || echo "DIFFFAIL $name"
done
echo "done"
