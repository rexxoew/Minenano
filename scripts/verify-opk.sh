#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
opk="$root/dist/minenano.opk"
test -f "$opk"
unsquashfs -s "$opk"
verify="$root/build/verify-opk"
rm -rf "$verify"
mkdir -p "$verify"
unsquashfs -f -d "$verify" "$opk" >/dev/null
test -x "$verify/minenano"
test -f "$verify/minenano.png"
test -f "$verify/minenano.funkey-s.desktop"
python3 - "$verify/minenano" <<'PY'
import pathlib, struct, sys
b = pathlib.Path(sys.argv[1]).read_bytes()
assert b[:4] == b'\x7fELF' and b[4] == 1, 'expected ELF32 executable'
assert struct.unpack_from('<H', b, 18)[0] == 40, 'expected ARM e_machine'
phoff = struct.unpack_from('<I', b, 28)[0]
phentsize, phnum = struct.unpack_from('<HH', b, 42)
for i in range(phnum):
    off = phoff + i * phentsize
    assert off + 4 <= len(b), 'truncated program headers'
    assert struct.unpack_from('<I', b, off)[0] != 3, 'unexpected PT_INTERP dynamic loader'
PY
tail -c 2 "$verify/minenano.funkey-s.desktop" | od -An -t x1 | grep -q '0a 0a'
echo "Verified ARM ELF and OPK contents: $opk"
