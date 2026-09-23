#!/usr/bin/env bash
set -euo pipefail
missing=0
for tool in zig python3 mksquashfs unsquashfs; do
    if command -v "$tool" >/dev/null 2>&1; then
        printf '%-12s %s\n' "$tool" "$(command -v "$tool")"
    else
        printf '%-12s MISSING\n' "$tool"
        missing=1
    fi
done
if [ "$missing" -ne 0 ]; then
    echo "Install Zig, Python 3, and squashfs-tools on the build host, then retry." >&2
    exit 1
fi
