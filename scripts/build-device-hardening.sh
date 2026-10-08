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
mkdir -p "$root/build/tests"
# Post-audit hardening device harness: static ARM build with the real
# framebuffer present (-DMINENANO_DEVICE_FBDEV), same ABI as the shipping
# binary. It builds and measures; it never touches the device. Copy it over
# with the atlas and follow the runbook in docs/POST_AUDIT_HARDENING.md.
"$zig_cmd" cc -target arm-linux-musleabihf -mcpu=cortex_a7 -O2 -DNDEBUG \
  -DMINENANO_DEVICE_FBDEV -fno-math-errno -ffp-contract=fast -Wall -Wextra \
  -static -Wl,--strip-all -I"$root/include" -I"$root/src/renderer" \
  -I"$root/src/game" -I"$root/src/platform/rg_nano" \
  "$root/tests/device_hardening.c" \
  "$root/src/game/shapes.c" "$root/src/game/game.c" \
  "$root/src/game/mobs.c" "$root/src/game/farming.c" "$root/src/game/world_sim.c" \
  "$root/src/game/save.c" "$root/src/game/world.c" \
  "$root/src/game/region_store.c" "$root/src/game/worldgen.c" \
  "$root/src/game/lod.c" "$root/src/game/lod2.c" \
  "$root/src/platform/rg_nano/audio.c" "$root/src/platform/rg_nano/fbdev.c" \
  "$root/src/renderer/sky.c" "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c" \
  -lm -o "$root/build/tests/device_hardening_arm"
echo "Built $root/build/tests/device_hardening_arm"
