#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
command -v zig >/dev/null || { echo "zig is required" >&2; exit 1; }
mkdir -p "$root/build/armv7"
# -fno-math-errno keeps libm calls out of the raycaster hot path and lets the
# compiler contract multiplies/adds into VFPv4 instructions. Internal render
# resolution is a runtime setting, so no RENDER_WIDTH define is needed.
#
# src/game/calib.c is deliberately absent from the source list: it is the
# harness-only runtime self-calibration module, the game has no calibration
# feature and nothing in the game calls it. Excluding it changes nothing in the
# output — measured: this list with and without calib.c produces byte-identical
# binaries, because the linker already dead-strips it — so this is a clarity
# change, not a size one. The host suite still builds and runs
# tests/test_calib.c against it.
zig cc -target arm-linux-musleabihf -mcpu=cortex_a7 -O2 -DNDEBUG \
  -fno-math-errno -ffp-contract=fast -Wall -Wextra -static \
  -Wl,--strip-all -I"$root/include" -I"$root/src/renderer" -I"$root/src/game" \
  -I"$root/src/platform/rg_nano" \
  "$root/src/main.c" "$root/src/game/game.c" "$root/src/game/save.c" \
  "$root/src/game/world.c" "$root/src/game/region_store.c" \
  "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/game/shapes.c" \
  "$root/src/platform/rg_nano/input_map.c" \
  "$root/src/platform/rg_nano/input_events.c" \
  "$root/src/platform/rg_nano/fbdev.c" "$root/src/renderer/sky.c" \
  "$root/src/renderer/voxel_renderer.c" \
  -lm -o "$root/build/armv7/minenano"
echo "Built $root/build/armv7/minenano"
