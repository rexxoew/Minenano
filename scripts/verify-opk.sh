#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
opk="$root/dist/minenano.opk"
test -f "$opk"
superblock="$(unsquashfs -s "$opk")"
grep -q '^Compression gzip$' <<<"$superblock" || {
  echo "OPK must use gzip-compressed SquashFS" >&2
  exit 1
}
verify="$root/build/verify-opk"
rm -rf "$verify"
mkdir -p "$verify"
unsquashfs -f -d "$verify" "$opk" >/dev/null
# The launcher must be executable **inside the image**. On hosts whose
# filesystem has no unix mode (NTFS under MSYS2/Git Bash) the extraction
# cannot carry the exec bit onto the extracted copy, so when that copy is not
# executable read the mode out of the image listing instead: the property
# under test belongs to the image, and the listing is what the device sees.
if ! test -x "$verify/minenano"; then
  unsquashfs -lls "$opk" | grep -Eq '^-rwx.*[ /]minenano$' || {
    echo 'OPK launcher is not executable inside the image' >&2
    exit 1
  }
fi
test -f "$verify/minenano.png"
test -f "$verify/minenano.funkey-s.desktop"
test -f "$verify/minenano-atlas.ppm"
python3 - "$verify/minenano" "$verify/minenano-atlas.ppm" "$verify/minenano.funkey-s.desktop" <<'PY'
import pathlib, struct, sys
b = pathlib.Path(sys.argv[1]).read_bytes()
assert b[:4] == b'\x7fELF' and b[4] == 1, 'expected ELF32 executable'
assert struct.unpack_from('<H', b, 18)[0] == 40, 'expected ARM e_machine'
flags = struct.unpack_from('<I', b, 36)[0]
assert flags & 0x05000000 == 0x05000000, 'expected ARM EABI5'
assert flags & 0x400, 'expected hard-float ABI'
phoff = struct.unpack_from('<I', b, 28)[0]
phentsize, phnum = struct.unpack_from('<HH', b, 42)
for i in range(phnum):
    off = phoff + i * phentsize
    assert off + 4 <= len(b), 'truncated program headers'
    assert struct.unpack_from('<I', b, off)[0] != 3, 'unexpected PT_INTERP dynamic loader'
atlas = pathlib.Path(sys.argv[2]).read_bytes()
assert atlas.startswith(
    b'P7\nWIDTH 128\nHEIGHT 256\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n'
), 'invalid PAM P7 atlas header'
assert len(atlas) == 69 + 128 * 256 * 4, 'invalid 16-row RGBA atlas size'
desktop = pathlib.Path(sys.argv[3]).read_text()
assert 'Exec=minenano\n' in desktop and 'Icon=minenano\n' in desktop
PY
tail -c 2 "$verify/minenano.funkey-s.desktop" | od -An -t x1 | grep -q '0a 0a'
echo "Verified ARM ELF and OPK contents: $opk"
