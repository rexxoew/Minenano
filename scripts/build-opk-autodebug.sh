#!/usr/bin/env bash
# Packages the diagnostics build as its own OPK. It stages into
# build/opk-autodebug and writes dist/minenano-autodebug.opk; it never rewrites
# dist/minenano.opk or dist/SHA256SUMS.txt, and
# scripts/verify-opk-autodebug.sh re-checks that after the fact.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
python="${PYTHON:-python3}"
"$root/scripts/build-autodebug.sh"
"$python" "$root/scripts/generate_texture_atlas.py"
stage="$root/build/opk-autodebug"
mkdir -p "$stage" "$root/dist"
cp "$root/build/armv7/minenano-autodebug" "$stage/minenano-autodebug"
cp "$root/assets/minenano-autodebug.funkey-s.desktop" \
   "$stage/minenano-autodebug.funkey-s.desktop"
cp "$root/assets/minenano-atlas.ppm" "$stage/minenano-atlas.ppm"
cp -a "$root/assets/visual_catalog" "$stage/visual_catalog"
chmod +x "$stage/minenano-autodebug"
"$python" - "$stage/minenano-autodebug.funkey-s.desktop" <<'PY'
import pathlib, sys
p = pathlib.Path(sys.argv[1])
p.write_bytes(p.read_bytes().rstrip(b'\r\n') + b'\n\n')
PY
"$python" "$root/scripts/write_icon.py" "$stage/minenano-autodebug.png" --debug
mksquashfs "$stage" "$root/dist/minenano-autodebug.opk.tmp" -noappend \
  -no-exports -no-xattrs -all-root -comp gzip -b 131072 -no-progress -quiet \
  -p 'minenano-autodebug m 0755 0 0' -p 'minenano-autodebug.png m 0644 0 0'
superblock="$(unsquashfs -s "$root/dist/minenano-autodebug.opk.tmp")"
grep -q '^Compression gzip$' <<<"$superblock" || {
  echo "Temporary autodebug OPK is not gzip-compressed SquashFS" >&2
  exit 1
}
mv -f "$root/dist/minenano-autodebug.opk.tmp" \
      "$root/dist/minenano-autodebug.opk"
if command -v sha256sum >/dev/null 2>&1; then
  (cd "$root/dist" && sha256sum minenano-autodebug.opk > SHA256SUMS-autodebug.txt)
else
"$python" - "$root/dist/minenano-autodebug.opk" \
             "$root/dist/SHA256SUMS-autodebug.txt" <<'PY'
import hashlib, pathlib, sys
src = pathlib.Path(sys.argv[1])
pathlib.Path(sys.argv[2]).write_text(
    hashlib.sha256(src.read_bytes()).hexdigest() +
    '  minenano-autodebug.opk\n')
PY
fi
echo "Packed $root/dist/minenano-autodebug.opk"
