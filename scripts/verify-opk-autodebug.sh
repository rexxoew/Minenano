#!/usr/bin/env bash
# Verifies dist/minenano-autodebug.opk the way scripts/verify-opk.sh verifies
# the game's, plus three checks only this artifact needs:
#   1. the packaged executable really is the diagnostics build (the battery's
#      own markers are inside it),
#   2. the launcher entry is the Auto Debug one, not the game's,
#   3. dist/minenano.opk still hashes what dist/SHA256SUMS.txt records, i.e.
#      building the diagnostic OPK did not touch the shipping artifact.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
opk="$root/dist/minenano-autodebug.opk"
test -f "$opk"
superblock="$(unsquashfs -s "$opk")"
grep -q '^Compression gzip$' <<<"$superblock" || {
  echo "Autodebug OPK must use gzip-compressed SquashFS" >&2
  exit 1
}
# Executable inside the image (the extraction cannot carry the bit onto NTFS).
if ! unsquashfs -lls "$opk" | grep -Eq '^-rwx.*[ /]minenano-autodebug$'; then
  echo 'OPK launcher is not executable inside the image' >&2
  exit 1
fi
verify="$root/build/verify-opk-autodebug"
rm -rf "$verify"
mkdir -p "$verify"
unsquashfs -f -d "$verify" "$opk" >/dev/null
for name in minenano-autodebug minenano-autodebug.png \
            minenano-autodebug.funkey-s.desktop minenano-atlas.ppm; do
  test -f "$verify/$name" || { echo "OPK is missing $name" >&2; exit 1; }
done
# The two OPKs must not share an entry point.
test ! -f "$verify/minenano" || {
  echo 'The diagnostic OPK must not carry the game entry point "minenano"' >&2
  exit 1
}
python="${PYTHON:-python3}"
"$python" - "$verify/minenano-autodebug" \
             "$verify/minenano-atlas.ppm" \
             "$verify/minenano-autodebug.funkey-s.desktop" <<'PY'
import pathlib, struct, sys
binary = pathlib.Path(sys.argv[1]).read_bytes()
assert binary[:4] == b'\x7fELF' and binary[4] == 1, 'expected ELF32'
assert struct.unpack_from('<H', binary, 18)[0] == 40, 'expected ARM e_machine'
flags = struct.unpack_from('<I', binary, 36)[0]
assert flags & 0x05000000 == 0x05000000, 'expected ARM EABI5'
assert flags & 0x400, 'expected hard-float ABI'
phoff = struct.unpack_from('<I', binary, 28)[0]
phentsize, phnum = struct.unpack_from('<HH', binary, 42)
for i in range(phnum):
    off = phoff + i * phentsize
    assert off + 4 <= len(binary), 'truncated program headers'
    assert struct.unpack_from('<I', binary, off)[0] != 3, 'unexpected PT_INTERP'
for marker in (b'MINENANO_AUTO_DEBUG', b'MineNano Auto Debug Version',
               b'REPORT.txt'):
    assert marker in binary, 'diagnostic marker %r missing' % marker
atlas = pathlib.Path(sys.argv[2]).read_bytes()
assert atlas.startswith(
    b'P7\nWIDTH 128\nHEIGHT 256\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n'
), 'invalid PAM P7 atlas header'
assert len(atlas) == 69 + 128 * 256 * 4, 'invalid RGBA atlas size'
desktop = pathlib.Path(sys.argv[3]).read_text()
for line in ('Name=MineNano Auto Debug Version', 'Exec=minenano-autodebug',
             'Icon=minenano-autodebug'):
    assert line + '\n' in desktop, 'desktop metadata is missing %r' % line
assert 'Exec=minenano\n' not in desktop, 'the diagnostic entry must not launch the game'
assert pathlib.Path(sys.argv[3]).read_bytes().endswith(b'\n\n'), \
    'desktop metadata must end with an empty line'
PY
# The shipping artifact is untouched.
if test -f "$root/dist/minenano.opk"; then
  test -f "$root/dist/SHA256SUMS.txt" || {
    echo 'dist/SHA256SUMS.txt is missing' >&2
    exit 1
  }
  recorded="$(cut -d' ' -f1 "$root/dist/SHA256SUMS.txt")"
  if command -v sha256sum >/dev/null 2>&1; then
    actual="$(sha256sum "$root/dist/minenano.opk" | cut -d' ' -f1)"
  else
    actual="$("$python" - "$root/dist/minenano.opk" <<'PY'
import hashlib, pathlib, sys
print(hashlib.sha256(pathlib.Path(sys.argv[1]).read_bytes()).hexdigest())
PY
)"
  fi
  test "$recorded" = "$actual" || {
    echo "The shipping OPK changed: recorded $recorded, found $actual" >&2
    exit 1
  }
  echo "Shipping OPK preserved: dist/minenano.opk ($actual)"
else
  echo 'No shipping OPK in dist/ to compare against.'
fi
echo "Valid diagnostic OPK: $opk"
