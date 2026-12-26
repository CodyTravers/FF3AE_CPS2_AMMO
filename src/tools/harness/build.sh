#!/usr/bin/env bash
# Builds the host harness (out/harness/ff3_check, and ff3_check_cps for the CPS-2 configuration) from game/engine
# and tools/harness. --wrap=unpack: the shell's calls of the engine's unpack go through ff3_check.c's (-reads /
# -ranges leave out the cart reads of the shell's unpacks: CPS-2 has those blocks pre-unpacked).
set -eu
P=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
mkdir -p "$P/out/harness"
gcc -std=c11 -O2 -g -Wall -Wextra -Wno-unused-parameter -Wl,--wrap=unpack -o "$P/out/harness/ff3_check" \
  "$P/tools/harness/ff3_check.c" "$P"/game/engine/*.c "$P"/game/shell/*.c
# the CPS-2 configuration (no SNES presentation): the same check with that state masked (ff3_check.c's ignored)
gcc -std=c11 -O2 -g -Wall -Wextra -Wno-unused-parameter -Wl,--wrap=unpack -DFF3_SNES_VIDEO=0 -o "$P/out/harness/ff3_check_cps" \
  "$P/tools/harness/ff3_check.c" "$P"/game/engine/*.c "$P"/game/shell/*.c "$P/tools/harness/cps_stub.c"
