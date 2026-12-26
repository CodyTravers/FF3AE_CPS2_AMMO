#!/usr/bin/env bash
# build.sh: the FF3 Arcade Edition ROM sets from the user's own Final Fight 3 (USA) SNES ROM.
# Reads FF3AE_IN/ff3.sfc (default /in/ff3.sfc) and nothing else of the input folder; writes FF3AE_OUT (default /out),
# one folder per system, as the FF3AE release pack lays them out:
#   MAME/roms/ddsom.zip                              the MAME 0.264 set (the ddsom slot, our own key)
#   HBMAME/roms/ff3ae.zip, HBMAME/source/            the HBMAME set and the ff3ae driver entry with its build files
#   MiSTer/_Arcade/<title>.mra, MiSTer/games/mame/ff3ae.zip   for the jtcps2 core (core not included)
#   Darksoft/ff3ae/, Darksoft/README-Darksoft.txt    the Darksoft CPS-2 Multi game folder
#   Boards/Phoenix/, Boards/B-board/                 EPROM images for a Phoenix (decrypted) and a stock (keyed) B-board
#   SHA256SUMS.txt                                   every output file's SHA-256, compared with expected_hashes.txt
# The QSound DSP ROM (dl-1425.bin, in MAME's qsound.zip) is Capcom's: the build does not need it and no output holds
# it; MAME, HBMAME and MiSTer read it from the player's own qsound.zip at play time.
# FF3AE_SRC: the FF3AE game sources and tools (default /opt/ff3ae); FF3AE_WORK: a work folder kept after the run
# (default: a temporary one, removed).
# Exit: 0 built and every file matches the official build; 2 ROM refused; 3 built but some file differs; else a failure.
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd)
SRC=${FF3AE_SRC:-/opt/ff3ae}; IN=${FF3AE_IN:-/in}; OUT=${FF3AE_OUT:-/out}
W=${FF3AE_WORK:-}
if [ -z "$W" ]; then W=$(mktemp -d); trap 'rm -rf "$W"' EXIT; fi
W=$(cd "$W" && pwd)
step() { echo "== $* ($(date -u +%T))"; }
log_fail() { echo "FAILED: $1 (last lines of $2):" >&2; tail -20 "$2" >&2; exit 1; }

step "check the ROM"
T=$W/tree; rm -rf "$T"; mkdir -p "$T/rom"
python3 -I "$H/check_rom.py" "$IN/ff3.sfc" "$T/rom/ff3.sfc" || exit $?
[ -d "$OUT" ] || { echo "no output folder $OUT (mount one at /out)" >&2; exit 1; }
[ -e "$IN/qsound.zip" ] && echo "note: qsound.zip in the input folder is not used (the build needs no QSound DSP ROM)"

step "copy the sources"
cp -a "$SRC/game" "$SRC/tools" "$T/"
# the release build: no test flags, the default key, mix and sets (the scripts read these from the environment)
unset LTO CART_FULL M0_KEY QS_SETS QS_MIX QS_OUT

step "assets, game program and sound (about 10 min)"
(cd "$T" && EXTRA_CFLAGS="" bash tools/cps2/build_game.sh) > "$W/game.log" 2>&1 || log_fail game "$W/game.log"
grep -E '^code ends' "$W/game.log" || true

step "the six targets"
(cd "$T" && bash tools/cps2/build_targets.sh) > "$W/targets.log" 2>&1 || log_fail targets "$W/targets.log"
TG=$T/out/game/targets
SET=$(basename "$(ls "$TG"/mister/*.zip)" .zip)
MRA=$(basename "$(ls "$TG"/mister/*.mra)")
HBSET=$(basename "$(find "$TG/hbmame" -mindepth 1 -maxdepth 1 -type d | head -1)")
DSF=$(basename "$(find "$TG/darksoft" -mindepth 1 -maxdepth 1 -type d | head -1)")

step "pack the sets"
for d in MAME HBMAME MiSTer Darksoft Boards; do rm -rf "${OUT:?}/$d"; done
rm -f "$OUT/SHA256SUMS.txt"
mkdir -p "$OUT/MAME/roms" "$OUT/HBMAME/roms" "$OUT/HBMAME/source" "$OUT/MiSTer/_Arcade" "$OUT/MiSTer/games/mame" \
  "$OUT/Darksoft" "$OUT/Boards"
cp "$TG/mame/ddsom.zip" "$OUT/MAME/roms/"
# the HBMAME set zipped as the release pack zips it: names sorted, fixed time stamps; dl-1425.bin is never zipped
python3 -I - "$TG/hbmame/$HBSET" "$OUT/HBMAME/roms/$HBSET.zip" <<'EOF'
import os, sys, zipfile
src, dst = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as z:
    for n in sorted(os.listdir(src)):
        if n == "dl-1425.bin":
            sys.exit(f"{src}: dl-1425.bin is never zipped")
        i = zipfile.ZipInfo(n, (1980, 1, 1, 0, 0, 0)); i.compress_type = zipfile.ZIP_DEFLATED
        i.external_attr = 0o644 << 16
        z.writestr(i, open(os.path.join(src, n), "rb").read())
EOF
cp "$TG/hbmame/ff3ae_entry.inc" "$T/tools/hbmame/build_hbmame.sh" "$T/tools/hbmame/ff3ae.lua" "$T/tools/hbmame/ff3ae.flt" \
  "$T/tools/hbmame/sdl_ttf_stub.h" "$OUT/HBMAME/source/"
cp "$TG/mister/$MRA" "$OUT/MiSTer/_Arcade/"; cp "$TG/mister/$SET.zip" "$OUT/MiSTer/games/mame/"
cp -r "$TG/darksoft/$DSF" "$OUT/Darksoft/"
sed "s|@DSF@|$DSF|g" "$T/tools/release/templates/README-Darksoft.txt" > "$OUT/Darksoft/README-Darksoft.txt"
cp -r "$TG/phoenix_board" "$OUT/Boards/Phoenix"; cp -r "$TG/bboard" "$OUT/Boards/B-board"
# no output may hold the QSound DSP ROM (by name or CRC, zips opened) or a Super NES ROM
python3 -I - "$OUT" <<'EOF'
import io, os, sys, zipfile, zlib
bad = []
def look(name, data):
    base = name.split("/")[-1].lower()
    if base in ("dl-1425.bin", "qsound.zip") or base.endswith((".sfc", ".smc")) or zlib.crc32(data) & 0xFFFFFFFF == 0xD6CF5EF5:
        bad.append(name)
    if base.endswith(".zip"):
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            for i in z.infolist():
                if not i.is_dir():
                    look(f"{name}!{i.filename}", z.read(i))
for root, _, files in os.walk(sys.argv[1]):
    for f in files:
        p = os.path.join(root, f)
        look(os.path.relpath(p, sys.argv[1]), open(p, "rb").read())
if bad:
    sys.exit("FAILED: forbidden content in the outputs: " + ", ".join(bad))
EOF

step "hashes"
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt -print0 | LC_ALL=C sort -z | xargs -0 sha256sum | sed 's|  \./|  |') \
  > "$OUT/SHA256SUMS.txt"
python3 -I - "$H/expected_hashes.txt" "$OUT/SHA256SUMS.txt" <<'EOF'
import sys
def load(p):
    return {l[66:].rstrip("\n"): l[:64] for l in open(p) if l.strip() and not l.startswith("#")}
want, have = load(sys.argv[1]), load(sys.argv[2])
bad = 0
for n in sorted(set(want) | set(have)):
    if want.get(n) == have.get(n):
        continue
    bad += 1
    why = "missing" if n not in have else "not in the official list" if n not in want else "differs"
    print(f"  {why}: {n}")
print(f"{len(have)} files; {sum(want.get(n) == h for n, h in have.items())} of {len(want)} official files match")
if bad:
    print("RESULT: DOES NOT MATCH the official build in the files listed above")
    sys.exit(3)
print("RESULT: every file matches the official build")
EOF
