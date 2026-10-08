#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
zig_cmd="${ZIG:-$(command -v zig || true)}"
if [ -z "$zig_cmd" ]; then
  for candidate in \
    "$root/toolchain/zig-windows-x86_64-0.13.0/zig.exe" \
    "$root/tools/zig-windows-x86_64-0.13.0/zig.exe"; do
    if [ -f "$candidate" ]; then
      zig_cmd="$candidate"
      break
    fi
  done
fi
if [ -z "$zig_cmd" ]; then
  echo "Zig 0.13.0 is required; run tools/setup.ps1 or set ZIG." >&2
  exit 1
fi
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
"$zig_cmd" cc -target arm-linux-musleabihf -mcpu=cortex_a7 -O2 -DNDEBUG \
  -fno-math-errno -ffp-contract=fast -Wall -Wextra -static \
  -Wl,--strip-all -I"$root/include" -I"$root/src/renderer" -I"$root/src/game" \
  -I"$root/src/platform/rg_nano" \
  "$root/src/main.c" "$root/src/game/game.c" "$root/src/game/save.c" \
  "$root/src/game/world.c" "$root/src/game/region_store.c" \
  "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c" \
  "$root/src/game/shapes.c" \
  "$root/src/game/mobs.c" \
  "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/platform/rg_nano/input_map.c" \
  "$root/src/platform/rg_nano/input_events.c" \
  "$root/src/platform/rg_nano/audio.c" \
  "$root/src/platform/rg_nano/fbdev.c" "$root/src/renderer/sky.c" \
  "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" \
  -lm -o "$root/build/armv7/minenano"
echo "Built $root/build/armv7/minenano"
