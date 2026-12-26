#!/usr/bin/env bash
# The check that every cart byte the ports read is linked into the CPS-2 program, over recordings, and (with a map)
# what they read. usage: cart_reads.sh <read map | -> <recording dir>...
# (after tools/harness/build.sh and tools/cps2/build_game.sh). Runs ff3_check_cps on each with -ranges (the ranges
# tools/cps2/cart_parts.py linked: out/game/assets/cart_ranges.txt, or $CART_RANGES) and, unless the map is -,
# -reads (the map OR'd over the runs: a bit a cart byte; every read traced, about 2x slower) and the summary
# (tools/harness/cart_reads.py). A run with a read outside the ranges, a differ or a fault fails the script.
set -u
P=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
map=$1; shift
R=${CART_RANGES:-$P/out/game/assets/cart_ranges.txt}
[ -f "$R" ] || { echo "no $R: build the game first"; exit 2; }
rd=(); [ "$map" = - ] || rd=(-reads "$map")
bad=0
for d in "$@"; do
  out=$(ulimit -v 4194304; "$P/out/harness/ff3_check_cps" "$P/rom/ff3.sfc" "$d" "${rd[@]}" -ranges "$R" 2>&1); rc=$?
  echo "$d: $(grep -E '^cart reads outside' <<< "$out")$( [ $rc = 0 ] || echo " (exit $rc)")"
  [ $rc = 0 ] || { bad=1; grep -E 'differ +[1-9]|not ported [0-9a-f]+:|cart8:' <<< "$out" | head -5; }
done
[ "$map" = - ] || ( ulimit -v 4194304; python3 -I "$P/tools/harness/cart_reads.py" "$map" "$R" )
exit $bad
