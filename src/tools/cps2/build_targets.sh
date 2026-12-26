#!/usr/bin/env bash
# The game's six targets (M6; M0's pack_targets.py): from the build tools/cps2/build_game.sh left in out/game (its
# program, graphics and sound), the Phoenix set (plain program, pack_ddsom.py --phoenix) beside the encrypted one,
# then every target into out/game/targets: mame, hbmame, mister, darksoft, phoenix_board, bboard (docs/bench.md "The
# six targets"). The board targets are built and checked by layout only: no CPS-2 hardware here.
# usage: build_targets.sh [--only t,t]   (after build_game.sh; the same key, limit and watchdog as it packs). Each target
# is packed on its own; any that fails is named at the end and the script exits 1.
set -euo pipefail
P=$(cd "$(dirname "$0")/../.." && pwd); cd "$P"   # (the tree's root from the script's place: no git needed)
O=$P/out/game; B=$O/build; A=$O/assets
KEY=${M0_KEY:-46463341454d3001}
WATCHDOG=203c,4646,3341
for f in "$B/program.bin" "$A/gfx.bin" "$O/sound/z80.bin" "$O/sound/qsound.bin" "$O/roms/ddsom/dd2e.03e"; do
  [ -f "$f" ] || { echo "$f missing: run tools/cps2/build_game.sh first"; exit 1; }
done
# a release: no test build (the in-ROM bot, a profile, a debug start, the LOAD line on screen: main.c LOAD_METER)
X=$(cat "$B/extra_cflags.txt" 2>/dev/null || echo "?")
if [ "$X" = "?" ] || [[ " $X" =~ \ -D(BOT|PROF_|START_AREA|TEST_|SHOT|LOAD_METER=1) ]]; then
  echo "out/game is a test build (EXTRA_CFLAGS: $X): run tools/cps2/build_game.sh without them first"; exit 1
fi
rm -rf "$O/roms_phoenix" "$O/targets"; mkdir -p "$O/roms_phoenix/ddsom"
( ulimit -v 4194304; python3 -I tools/cps2/pack_ddsom.py "$B/program.bin" "$A/gfx.bin" "$O/roms_phoenix/ddsom" \
    --master "$KEY" --limit 100000 --watchdog "$WATCHDOG" --z80 "$O/sound/z80.bin" --qsound "$O/sound/qsound.bin" \
    --phoenix > /dev/null )
[ ! -f out/m0/roms/ddsom/dl-1425.bin ] || cp out/m0/roms/ddsom/dl-1425.bin "$O/roms_phoenix/ddsom/"   # (the user's QSound DSP ROM, local runs only: never committed, never zipped, no output needs it)
# each target on its own: one that fails does not stop the others, and the script ends non-zero naming it
only=mame,hbmame,mister,darksoft,phoenix_board,bboard
args=(--name "FF3 AE" --title "Final Fight 3 Arcade Edition (CPS-2)")   # later --name / --region / --title win
while [ $# -gt 0 ]; do
  case $1 in --only) only=$2; shift 2;; *) args+=("$1"); shift;; esac
done
failed=""
for t in ${only//,/ }; do
  ( ulimit -v 4194304; python3 -I tools/cps2/pack_targets.py "$O/roms/ddsom" "$O/roms_phoenix/ddsom" "$O/targets" \
      --only "$t" "${args[@]}" ) || failed="$failed $t"
done
ls "$O/targets" 2> /dev/null || true
[ -z "$failed" ] || { echo "targets FAILED:$failed"; exit 1; }
