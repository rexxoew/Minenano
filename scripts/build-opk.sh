#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
"$root/scripts/build.sh"
python3 "$root/scripts/generate_texture_atlas.py"
stage="$root/build/opk"
mkdir -p "$stage" "$root/dist"
cp "$root/build/armv7/minenano" "$stage/minenano"
cp "$root/assets/minenano.funkey-s.desktop" "$stage/minenano.funkey-s.desktop"
cp "$root/assets/minenano-atlas.ppm" "$stage/minenano-atlas.ppm"
chmod +x "$stage/minenano"
python3 - "$stage/minenano.funkey-s.desktop" <<'PY'
import pathlib, sys
p = pathlib.Path(sys.argv[1])
p.write_bytes(p.read_bytes().rstrip(b'\r\n') + b'\n\n')
PY
python3 "$root/scripts/write_icon.py"
mksquashfs "$stage" "$root/dist/minenano.opk" -noappend -no-exports -no-xattrs \
  -all-root -comp gzip -b 131072 -no-progress -quiet -p 'minenano m 0755 0 0'
echo "Packed $root/dist/minenano.opk"
