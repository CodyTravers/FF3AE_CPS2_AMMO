#!/usr/bin/env bash
# The CPS-2 game (game/cps2/main.c + game/engine + game/hw) on the M0 scaffold (crt0, lib68k, link.ld), with the
# assets converted from the cart (tools/cps2/game_assets.py), packed as the ddsom set under our own key.
# usage: build_game.sh   -> out/game/roms/ddsom   (out/game/assets and sound rebuilt when missing or older than their
# converters; never committed; the cart data linked: tools/cps2/cart_parts.py)
set -euo pipefail
P=$(cd "$(dirname "$0")/../.." && pwd); cd "$P"   # (the tree's root from the script's place: no git needed)
O=$P/out/game; B=$O/build; A=$O/assets
KEY=${M0_KEY:-46463341454d3001}
WATCHDOG=203c,4646,3341
mkdir -p "$B" "$O/roms/ddsom"
# stale: a converter newer than its output (out/ is never committed, so a pull or another session's change to a
# converter would otherwise ship old assets)
stale() { local out=$1; shift; [ -f "$out" ] || return 0
  [ -n "$(find "$@" -newer "$out" -type f \( -name '*.py' -o -name '*.c' -o -name '*.s' -o -name '*.sfc' \) \
    -not -path '*/__pycache__/*' -not -name cart_parts.py 2>/dev/null | head -1)" ]; }   # (cart_parts.py: below)
if stale "$A/gfx.bin" tools/cps2 tools/rom rom/ff3.sfc; then
  rm -rf "$A"; ( ulimit -v 4194304; python3 -I tools/cps2/game_assets.py rom/ff3.sfc "$A" )
fi
# the cart data the program reads (tools/cps2/cart_parts.py: the banks whole and the parts' ranges): banks.bin, banks.c
# (bank_base), cart_ranges.txt (the harness's -ranges check: tools/harness/cart_reads.sh); every build (a second)
( ulimit -v 4194304; python3 -I tools/cps2/cart_parts.py rom/ff3.sfc "$A" )
(cd "$A" && m68k-linux-gnu-objcopy -I binary -O elf32-m68k -B m68k --rename-section .data=.rodata,alloc,load,readonly,data,contents banks.bin banks.o)
# -O3 with FF2AE's guards (its build_sandbox.sh flags): -fno-expensive-optimizations keeps the bswap pass from
# merging two byte reads of SNES data into a word read at an odd address, -fno-store-merging the same for stores,
# the vectorisers off (the speed pass, docs/m2.md: bench3p 717 -> 671 against -O2, the game and pictures equal)
# -fcall-used-d2 to d5, a2, a3 (the speed pass 5, docs/m2.md: the partner bench's mean 668.6 -> 634.5 per mille, frames
# at 1000 76 -> 42): a function may clobber those too, so the engine's many small calls save fewer registers (d6-d7 /
# a4-a6 stay the callee's). Assembly that calls C must treat them as clobbered: game.c's tasks_from lists them (its
# own registers d6-d7 / a4-a5, not a6); crt0.s's vblank handler saves every register, its raster handler only
# d0-d1 / a0-a1 (raster() checked below)
CFLAGS="-m68000 -fcall-used-d2 -fcall-used-d3 -fcall-used-d4 -fcall-used-d5 -fcall-used-a2 -fcall-used-a3 \
 -mstrict-align -fno-store-merging -fno-expensive-optimizations -O3 -fno-tree-slp-vectorize -fno-jump-tables \
 -fno-tree-loop-vectorize -ffreestanding -fno-builtin -nostdlib -fomit-frame-pointer -fno-pic -Wall -I$A -Igame/hw \
 -DRAM_SIZE=0x8000u -DFF3_SNES_VIDEO=0 ${EXTRA_CFLAGS:-}"
objs=""
# game/cps2/bot.c: the in-ROM bot (its hunt plays the attract's demo in every build; the rest -DBOT builds only)
for s in tools/cps2/m0/crt0.s game/cps2/main.c game/cps2/arcade.c game/cps2/bot.c tools/cps2/m0/lib68k.c game/hw/cps2_video.c game/hw/eeprom.c \
         game/arcade/*.c game/engine/*.c game/shell/*.c game/cps2/scene.c \
         "$A/assets.c" "$A/banks.c" "$A/sp/sprites.c"; do
  o=$B/$(basename "${s%.*}").o
  F=$CFLAGS; [ "${LTO:-1}" = 1 ] && [[ "$s" == game/* ]] && F="$CFLAGS -flto"
  m68k-linux-gnu-gcc $F -c -o "$o" "$s"
  objs="$objs $o"
done
if [ "${LTO:-1}" = 1 ]; then   # link-time inlining across the engine's files (LTO=0: the plain link)
  m68k-linux-gnu-gcc $CFLAGS -flto -nostdlib -T tools/cps2/m0/link.ld -o "$B/game.elf" $objs "$A/banks.o" -lgcc 2>&1 \
    | grep -v "GNU-stack\|deprecated" || true
else
  m68k-linux-gnu-ld -T tools/cps2/m0/link.ld -o "$B/game.elf" $objs "$A/banks.o" 2>&1 | grep -v "GNU-stack\|deprecated" || true
fi
m68k-linux-gnu-objcopy -O binary --gap-fill 0xff "$B/game.elf" "$B/program.bin"
m68k-linux-gnu-nm "$B/game.elf" > "$B/game.syms"
X=${EXTRA_CFLAGS:-}; [ "${CART_FULL:-}" = 1 ] && X="$X -DTEST_CART_FULL"
echo "$X" > "$B/extra_cflags.txt"   # (build_targets.sh packs no test build: the bot, the LOAD line, CART_FULL)
rm -f "$B/cart_tap.txt"
if [ "${CART_FULL:-}" = 1 ]; then   # a debug build: the cart linked as before the trim; the bytes the trimmed build
  bb=$((16#$(awk '$3=="_binary_banks_bin_start"{print $1}' "$B/game.syms")))   # leaves out, as 68000 addresses
  while read -r a e; do printf '%x %x\n' $((bb + 16#$a)) $((bb + 16#$e)); done < "$A/cart_tap.txt" > "$B/cart_tap.txt"
fi
end=$(awk '$3=="__text_end"{print $1}' "$B/game.syms")
[ $((16#$end)) -lt $((16#0FC000)) ] || { echo "code reaches the key limit"; exit 1; }
m68k-linux-gnu-objdump -d "$B/game.elf" | grep -E '%pc\)' | grep -vE 'jmp|jsr|bra|bsr|lea' > "$B/pcrel.txt" || true
# a word / long access at an odd displacement from the stack pointer (always even) is an address error on the 68000
# (GCC merging byte stores of a stack array: seen at -O3; FF2AE's build_sandbox.sh check, its pattern widened to
# objdump's movew / movel). Other base registers are often odd here on purpose (the XOR-1 byte layout: a field's
# word at &ram[a ^ 1]), so only %sp is checked; a build with one fails.
odd=$(m68k-linux-gnu-objdump -d "$B/game.elf" | grep -E '\s(clr|movea?|mov|tst|add|sub|or|and|cmp|neg|not)[lw]\s' \
  | grep -E '%sp@\(-?[0-9]*[13579]\)' || true)
[ -z "$odd" ] || { echo "word / long accesses at odd stack displacements:"; echo "$odd"; exit 1; }
# crt0.s's raster handler saves d0-d1 / a0-a1 only (the interrupt comes up to ~60 times a frame): raster() must use no
# other register and call nothing (with -fcall-used-* above the C may clobber more than those without saving them)
m68k-linux-gnu-objdump -d "$B/game.elf" | awk '/<raster>:/{f=1} f&&/^$/{f=0} f' > "$B/raster.txt"
[ -s "$B/raster.txt" ] || { echo "raster() not found in the program"; exit 1; }
ras=$(grep -E '%d[2-7]|%a[2-6]|%fp|jsr|bsr|jbsr' "$B/raster.txt" || true)
[ -z "$ras" ] || { echo "raster() uses a register its interrupt handler does not save, or calls:"; echo "$ras"; exit 1; }
echo "code ends at \$$end; program $(stat -c %s "$B/program.bin") bytes; PC-relative reads: $(wc -l < "$B/pcrel.txt")"
# the sound: the QSound player and the stage's sound sets (tools/sound/build_qs_game.sh; rebuilt when missing)
if stale "$O/sound/z80.bin" tools/sound; then rm -rf "$O/sound"; tools/sound/build_qs_game.sh > /dev/null; fi
( ulimit -v 4194304; python3 -I tools/cps2/pack_ddsom.py "$B/program.bin" "$A/gfx.bin" "$O/roms/ddsom" \
    --master "$KEY" --limit 100000 --watchdog "$WATCHDOG" --z80 "$O/sound/z80.bin" --qsound "$O/sound/qsound.bin" )
[ ! -f out/m0/roms/ddsom/dl-1425.bin ] || cp out/m0/roms/ddsom/dl-1425.bin "$O/roms/ddsom/"   # (the QSound DSP ROM for local runs, when this tree has it: no output needs it)
