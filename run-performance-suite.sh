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
#                              [--profile PATH] [--baseline PATH]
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
baseline=""

while [ $# -gt 0 ]; do
  case "$1" in
    --frames)   frames="$2"; shift 2 ;;
    --blocks)   blocks="$2"; shift 2 ;;
    --width)    width="$2"; shift 2 ;;
    --scenario) scenario="$2"; shift 2 ;;
    --model)    want_model=1; shift ;;
    --device)   want_device=1; shift ;;
    --profile)  profile="$2"; shift 2 ;;
    --baseline) baseline="$2"; shift 2 ;;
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

# Traversal bench sources (tests/traverse_bench.c): deterministic
# walk/stream/load corpus; defined once, used by the host run below and the
# ARMv7 build in the --device path.
traverse_sources=(
  "$root/tests/traverse_bench.c"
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
  "$root/src/game/world_sim.c"
  "$root/src/renderer/sky.c"
  "$root/src/renderer/mob_model.c" \
  "$root/src/renderer/voxel_renderer.c"
)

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
  # Traversal bench for ARM: same corpus, compatibility envelope only
  # (exercises the new telemetry/overlay code paths on ARM; its timings
  # are not Nano predictions).
  echo "==> building the ARMv7 traversal bench (cortex-a7, static)"
  zig cc -target arm-linux-musleabihf -mcpu=cortex_a7 -O2 -DNDEBUG \
    -fno-math-errno -ffp-contract=fast -static -Wl,--strip-all \
    "${includes[@]}" "${traverse_sources[@]}" -lm -o "$out/armv7/traverse-bench"
  if command -v qemu-arm >/dev/null 2>&1; then
    echo "==> qemu-arm traversal run (compatibility only)"
    mkdir -p "$out/traverse-save/qemu-arm"
    MINENANO_SAVE_DIR="$out/traverse-save/qemu-arm" \
      qemu-arm -cpu cortex-a7 "$out/armv7/traverse-bench" "$atlas" \
      --scenario=all --frames=1000 --laps=1 --no-render \
      >"$out/traverse-qemu-arm.csv" 2>"$out/traverse-qemu-arm.log"
    echo "    qemu-arm is not the RG Nano: no FPS claim may be read off it."
  else
    echo "==> qemu-arm not installed; ARMv7 traversal bench left at $out/armv7/traverse-bench"
  fi
fi

echo
echo "DESKTOP BENCHMARK. The RG Nano has not been measured by this script."
echo "See docs/LOD1_PERFORMANCE.md, docs/NANO_PERFORMANCE_PROFILE.md."

# Traversal capacity (tests/traverse_bench.c): deterministic walk/stream/load
# scenarios over the real game loop with per-frame distributions, scheduler
# telemetry and safety invariants. Same evidence levels as above.
echo "==> building the traversal bench (host)"
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  "${includes[@]}" "${traverse_sources[@]}" -lm -o "$out/traverse-bench"
rev="$(git rev-parse --short HEAD 2>/dev/null || echo unknown)"
for mode in no-render render; do
  if [ "$mode" = render ]; then mode_args=(--render); else mode_args=(--no-render); fi
  echo "==> traversal run: $mode (deterministic walk/stream/load corpus)"
  mkdir -p "$out/traverse-save/$mode"
  MINENANO_SAVE_DIR="$out/traverse-save/$mode" \
    "$out/traverse-bench" "$atlas" --scenario=all --frames=1000 --laps=3 \
    "${mode_args[@]}" --json="$out/traverse-$mode.json" --rev="$rev" \
    >"$out/traverse-$mode.csv" 2>"$out/traverse-$mode.log"
  echo "    CSV  $out/traverse-$mode.csv"
  if [ -n "$baseline" ] && [ -f "$baseline" ]; then
    if python3 "$root/scripts/compare_bench.py" "$baseline" \
        "$out/traverse-$mode.csv" --out="$out/traverse-$mode-compare.txt"; then
      echo "    compare $out/traverse-$mode-compare.txt"
    else
      echo "traversal REGRESSION vs $baseline ($mode)" >&2
      exit 3
    fi
  fi
done
