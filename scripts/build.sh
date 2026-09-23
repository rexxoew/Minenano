#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
command -v zig >/dev/null || { echo "zig is required" >&2; exit 1; }
mkdir -p "$root/build/armv7"
zig cc -target arm-linux-musleabihf -mcpu=cortex_a7 -O2 -DNDEBUG -Wall -Wextra -static \
  -Wl,--strip-all -I"$root/include" -I"$root/src/renderer" -I"$root/src/game" \
  "$root/src/main.c" "$root/src/game/game.c" "$root/src/game/save.c" \
  "$root/src/platform/rg_nano/fbdev.c" "$root/src/renderer/voxel_renderer.c" \
  -lm -o "$root/build/armv7/minenano"
echo "Built $root/build/armv7/minenano"
