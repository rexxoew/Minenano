#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")" && pwd)"
"$root/scripts/setup.sh"
"$root/tests/run.sh"
"$root/scripts/build-opk.sh"
"$root/scripts/verify-opk.sh"
if command -v sha256sum >/dev/null 2>&1; then
  (cd "$root/dist" && sha256sum minenano.opk > SHA256SUMS.txt)
else
  python3 - "$root/dist/minenano.opk" "$root/dist/SHA256SUMS.txt" <<'PY'
import hashlib, pathlib, sys
src = pathlib.Path(sys.argv[1])
pathlib.Path(sys.argv[2]).write_text(hashlib.sha256(src.read_bytes()).hexdigest() + '  minenano.opk\n')
PY
fi
echo "Release ready: $root/dist/minenano.opk"
