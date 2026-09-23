#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "$root/build/tests"
zig cc -target x86_64-linux-gnu -O2 -Wall -Wextra \
  -I"$root/src/game" "$root/tests/test_game.c" "$root/src/game/game.c" \
  "$root/src/game/save.c" \
  -lm -o "$root/build/tests/test_game"
HOME="$root/build/tests" \
"$root/build/tests/test_game"
