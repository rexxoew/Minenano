#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
python="${PYTHON:-python3}"
"$root/scripts/build.sh"
"$python" "$root/scripts/generate_texture_atlas.py"
"$python" "$root/scripts/generate_visual_catalog.py"
"$python" "$root/tests/test_visual_catalog.py"
stage="$root/build/opk"
mkdir -p "$stage" "$root/dist"
cp "$root/build/armv7/minenano" "$stage/minenano"
cp "$root/assets/minenano.funkey-s.desktop" "$stage/minenano.funkey-s.desktop"
cp "$root/assets/minenano-atlas.ppm" "$stage/minenano-atlas.ppm"
cp -a "$root/assets/visual_catalog" "$stage/visual_catalog"
chmod +x "$stage/minenano"
"$python" - "$stage/minenano.funkey-s.desktop" <<'PY'
import pathlib, sys
p = pathlib.Path(sys.argv[1])
p.write_bytes(p.read_bytes().rstrip(b'\r\n') + b'\n\n')
PY
python3 "$root/scripts/write_icon.py"
mksquashfs "$stage" "$root/dist/minenano.opk.tmp" -noappend -no-exports -no-xattrs \
  -all-root -comp gzip -b 131072 -no-progress -quiet -p 'minenano m 0755 0 0'
superblock="$(unsquashfs -s "$root/dist/minenano.opk.tmp")"
grep -q '^Compression gzip$' <<<"$superblock" || {
  echo "Temporary OPK is not gzip-compressed SquashFS" >&2
  exit 1
}
mv -f "$root/dist/minenano.opk.tmp" "$root/dist/minenano.opk"
if command -v sha256sum >/dev/null 2>&1; then
  (cd "$root/dist" && sha256sum minenano.opk > SHA256SUMS.txt)
else
"$python" - "$root/dist/minenano.opk" "$root/dist/SHA256SUMS.txt" <<'PY'
import hashlib, pathlib, sys
src = pathlib.Path(sys.argv[1])
pathlib.Path(sys.argv[2]).write_text(hashlib.sha256(src.read_bytes()).hexdigest() + '  minenano.opk\n')
PY
fi
echo "Packed $root/dist/minenano.opk"
