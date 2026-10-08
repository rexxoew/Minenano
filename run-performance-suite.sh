#!/usr/bin/env bash
#
# Minenano performance suite.
#
# Runs `tests/automated_benchmark.c` — ten deterministic scenarios, each in
# every configuration of interest, with no player input — and writes the CSV
# plus a log into `build/`.
#
# Three levels of evidence, kept separate on purpose:
#
#   host    the machine running this script. DESKTOP BENCHMARK. Real numbers
#           about this host, and nothing at all about the RG Nano.
#   model   `--target=nano`, which multiplies the *device* per-unit costs
#           measured by the in-game PERFORMANCE CALIBRATION screen by the work
#           counters of the host run. A CALIBRATED MODEL, not a measurement.
#   device  an ARMv7 build of the same suite, run under qemu-arm when one is
#           installed (compatibility and relative comparison only), or on real
#           hardware when the OPK path in tests/benchmark-device.md is used.
#
# Usage:
#   ./run-performance-suite.sh [--frames N] [--blocks N] [--width N]
#                              [--scenario NAME] [--model] [--device]
#                              [--profile PATH]
set -euo pipefail
root="$(cd "$(dirname "$0")" && pwd)"
out="$root/build"
mkdir -p "$out"

frames=300
blocks=4
width=240
scenario=all
want_model=0
want_device=0
profile="$root/nano_profile.txt"

while [ $# -gt 0 ]; do
  case "$1" in
    --frames)   frames="$2"; shift 2 ;;
    --blocks)   blocks="$2"; shift 2 ;;
    --width)    width="$2"; shift 2 ;;
    --scenario) scenario="$2"; shift 2 ;;
    --model)    want_model=1; shift ;;
    --device)   want_device=1; shift ;;
    --profile)  profile="$2"; shift 2 ;;
    -h|--help)
      sed -n '2,25p' "$0"; exit 0 ;;
    *)
      echo "unknown argument: $1" >&2; exit 2 ;;
  esac
done

# The device's frame stages rendered one specific world, and the profile records
# which one. Whenever a profile is applied, both runs are pinned to that seed so
# the model columns and the device frames printed beside them describe the same
# picture — a model scored against another world's cell counts is not being
# tested at all.
seed_args=()
if [ "$want_model" -eq 1 ] && [ -f "$profile" ]; then
  profile_seed="$(awk '$1 == "seed" { print $2; exit }' "$profile" 2>/dev/null)"
  if [ -n "$profile_seed" ]; then
    seed_args=("--seed=$profile_seed")
    echo "==> scoring on the device's own world (seed $profile_seed): the model"
    echo "    and the device frames in the log then describe the same picture"
  else
    echo "==> no seed in $profile; the model cannot be compared to the device"
    echo "    frames the profile carries"
  fi
fi

command -v zig >/dev/null || { echo "zig is required to build the suite" >&2; exit 1; }

sources=(
  "$root/tests/automated_benchmark.c"
  "$root/src/game/shapes.c" \
  "$root/src/game/game.c"
  "$root/src/game/save.c"
  "$root/src/game/world.c"
  "$root/src/game/region_store.c"
  "$root/src/game/worldgen.c"
  "$root/src/game/lod.c" \
  "$root/src/game/lod2.c"
  "$root/src/game/mobs.c"
  "$root/src/game/farming.c"
  "$root/src/game/calib.c"
  "$root/src/renderer/sky.c"
  "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c"
)
includes=(-I"$root/include" -I"$root/src/game" -I"$root/src/renderer")
atlas="$root/assets/minenano-atlas.ppm"

echo "==> building the host suite"
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  "${includes[@]}" "${sources[@]}" -lm -o "$out/perf-suite"

echo "==> host run: $scenario, $frames frames x $blocks blocks at ${width}x${width}"
"$out/perf-suite" "$atlas" "$frames" "$width" "$blocks" "$scenario" \
  ${seed_args[@]+"${seed_args[@]}"} \
  >"$out/perf-host.csv" 2>"$out/perf-host.log"
echo "    CSV  $out/perf-host.csv"
echo "    log  $out/perf-host.log"

if [ "$want_model" -eq 1 ]; then
  if [ -f "$profile" ]; then
    echo "==> calibrated model from $profile"
    "$out/perf-suite" "$atlas" "$frames" "$width" "$blocks" "$scenario" \
      --target=nano --profile="$profile" \
      ${seed_args[@]+"${seed_args[@]}"} \
      >"$out/perf-nano-model.csv" 2>"$out/perf-nano-model.log"
    echo "    CSV  $out/perf-nano-model.csv"
  else
    echo "==> no calibration profile at $profile"
    echo "    run PERFORMANCE CALIBRATION on the device first (see"
    echo "    docs/NANO_PERFORMANCE_PROFILE.md), then re-run with --model"
  fi
fi

if [ "$want_device" -eq 1 ]; then
  echo "==> building the ARMv7 suite (cortex-a7, static)"
  zig cc -target arm-linux-musleabihf -mcpu=cortex_a7 -O2 -DNDEBUG \
    -fno-math-errno -ffp-contract=fast -static -Wl,--strip-all \
    "${includes[@]}" "${sources[@]}" -lm -o "$out/armv7/perf-suite"
  if command -v qemu-arm >/dev/null 2>&1; then
    echo "==> qemu-arm run (compatibility and relative comparison only)"
    qemu-arm -cpu cortex-a7 "$out/armv7/perf-suite" "$atlas" "$frames" "$width" \
      "$blocks" "$scenario" \
      >"$out/perf-qemu-arm.csv" 2>"$out/perf-qemu-arm.log"
    echo "    CSV  $out/perf-qemu-arm.csv"
    echo "    qemu-arm is not the RG Nano: no FPS claim may be read off it."
  else
    echo "==> qemu-arm not installed; ARMv7 suite left at $out/armv7/perf-suite"
    echo "    Run it in a Linux environment with qemu-user installed:"
    echo "      qemu-arm -cpu cortex-a7 $out/armv7/perf-suite $atlas \\"
    echo "          $frames $width $blocks $scenario"
  fi
fi

echo
echo "DESKTOP BENCHMARK. The RG Nano has not been measured by this script."
echo "See docs/LOD1_PERFORMANCE.md, docs/NANO_PERFORMANCE_PROFILE.md."
