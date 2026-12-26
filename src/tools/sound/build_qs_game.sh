#!/usr/bin/env bash
# The CPS-2 game's sound: the game's QSound player (tools/sound/z80/qsgame.c, SDCC) and every item of the sound sets
# the game uses, from the cart (qs_game.py). Output: out/game/sound (z80.bin, qsound.bin, map.txt), packed by
# tools/cps2/build_game.sh. QS_SETS picks the sets (default all: every set of the cart; e.g. 4,5,47 for stage 1's); QS_MIX the mix scale.
set -euo pipefail
P=$(cd "$(dirname "$0")/../.." && pwd); cd "$P"   # (the tree's root from the script's place: no git needed)
O=${QS_OUT:-$P/out/game/sound}; Z=$P/tools/sound/z80; B=$O/z80build
mkdir -p "$B"
sdasz80 -g -o "$B/crt0.rel" "$Z/crt0.s"
sdcc -mz80 --opt-code-speed -c -o "$B/qsgame.rel" "$Z/qsgame.c"
sdcc -mz80 --no-std-crt0 --code-loc 0x0100 --data-loc 0xF000 -o "$B/qsgame.ihx" "$B/crt0.rel" "$B/qsgame.rel"
( ulimit -v 4194304; python3 -I tools/sound/qs_game.py "$B/qsgame.ihx" "$O" --sets "${QS_SETS:-all}" \
    --mix "${QS_MIX:-1.4}" )
