#!/usr/bin/env bash
# BETA173 lighting pass 1 — the cost proof.
#
# The timing A/B in tests/lod_benchmark.c (arm 3) can only resolve a cost above
# the host's own noise, and the change is a value swap inside a table the
# shading already reads. So the strong claim is made structurally instead:
# build the shipping renderer twice, once with the pass-1 factors and once with
# the pre-pass ones, and require the compiled `.text` to be byte-identical. The
# `.rodata` is allowed to differ — that is where the table lives.
#
# Shipping flags: no MINENANO_TESTING, the real ARM target.
#
# Usage: bash scripts/beta173_cost_proof.sh
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/build/beta173/cost"
PY="${PYTHON:-python}"
cd "$ROOT" || exit 1
mkdir -p "$OUT"

# Patch the shipping table in a copy of the source. The patterns are the three
# initialiser rows of `face_shade` exactly as the file writes them.
"$PY" - "$OUT" <<'PYEOF'
import re
import sys
from pathlib import Path

out = Path(sys.argv[1])
src = Path("src/renderer/voxel_renderer.c").read_text(encoding="utf-8")

new_rows = """        {0.58f, 0.58f, 0.58f},   /* axis 0 (X): both faces are sides */
        {1.00f, 0.74f, 0.42f},   /* axis 1 (Y): -1 top, 0 neutral, +1 bottom */
        {0.74f, 0.74f, 0.74f}    /* axis 2 (Z): both faces are sides */"""

legacy_rows = """        {0.68f, 0.68f, 0.68f},   /* axis 0 (X): both faces are sides */
        {1.00f, 0.84f, 0.52f},   /* axis 1 (Y): -1 top, 0 neutral, +1 bottom */
        {0.84f, 0.84f, 0.84f}    /* axis 2 (Z): both faces are sides */"""

if new_rows not in src:
    raise SystemExit("pass-1 table not found in voxel_renderer.c")

(out / "renderer_new.c").write_text(src, encoding="utf-8")
(out / "renderer_legacy.c").write_text(
    src.replace(new_rows, legacy_rows, 1), encoding="utf-8")

# The legacy copy must differ in exactly those three lines and nothing else.
a = src.splitlines()
b = (out / "renderer_legacy.c").read_text(encoding="utf-8").splitlines()
assert len(a) == len(b), "line count changed"
diffs = [i for i, (x, y) in enumerate(zip(a, b)) if x != y]
print("legacy variant differs on %d line(s): %s"
      % (len(diffs), [i + 1 for i in diffs]))
PYEOF

build_one() {
    local src="$1" obj="$2"
    zig cc -c -target arm-linux-musleabihf -O2 -std=c11 \
        -I include -I src/game -I src/renderer \
        "$src" -o "$obj" || return 1
}

build_one "$OUT/renderer_new.c" "$OUT/renderer_new.o" || exit 1
build_one "$OUT/renderer_legacy.c" "$OUT/renderer_legacy.o" || exit 1

echo
echo "--- shipping object, pass-1 factors ---"
"$PY" scripts/elf_section_hash.py "$OUT/renderer_new.o" .text .rodata
echo "--- shipping object, pre-pass factors ---"
"$PY" scripts/elf_section_hash.py "$OUT/renderer_legacy.o" .text .rodata
echo
text_hash() { "$PY" scripts/elf_section_hash.py "$1" .text | awk '$1==".text"{print $4}'; }
new_text="$(text_hash "$OUT/renderer_new.o")"
old_text="$(text_hash "$OUT/renderer_legacy.o")"
echo "pass-1 .text sha256:   $new_text"
echo "pre-pass .text sha256: $old_text"
if [ -n "$new_text" ] && [ "$new_text" = "$old_text" ]; then
    echo "PASS: .text is byte-identical — the change adds no instruction."
else
    echo "FAIL: .text differs — the change is not free."
    exit 1
fi
