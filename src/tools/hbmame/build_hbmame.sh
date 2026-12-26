#!/usr/bin/env bash
# Runs inside FF2AE's HBMAME build image (localhost/hbmame-ff2ae-build:<snapshot>, Ubuntu 24.04, pinned packages;
# its Containerfile: FF2AE docs/hbmame_entry.md), /w mounted, network off:
#   podman run --rm --network=none -v <dir>:/w:Z <image> /w/build_hbmame.sh <jobs>
# /w holds hbmame-<commit>.tar.gz (git archive of Robbbert/hbmame 1b3a45e6, HBMAME 0.289.6x), ff3ae.lua, ff3ae.flt,
# sdl_ttf_stub.h (the declarations MAME's font_sdl.cpp uses) and ff3ae_entry.inc (tools/hbmame/make_entry.py). Applies them (the lua + filter as the small CPS-2 subtarget, the
# entry appended to cps2mis.cpp, the set name added after ddsom in hbmame.lst) and builds -> /w/out/hbmameff3ae
# (Linux, SDL, stripped).
set -euo pipefail
cd /w; J=${1:-4}; T=/w/tree
rm -rf "$T"; mkdir -p "$T" out
tar -xzf hbmame-1b3a45e6.tar.gz -C "$T"
cd "$T"
cp /w/ff3ae.lua scripts/target/hbmame/ff3ae.lua
cp /w/ff3ae.flt src/hbmame/ff3ae.flt
cat /w/ff3ae_entry.inc >> src/hbmame/drivers/cps2mis.cpp
awk 'BEGIN{s=0} /^@source:cps2.cpp/{s=1} {print} s==1 && $0=="ddsom"{print "ff3ae"; s=2}' src/hbmame/hbmame.lst > /tmp/lst
mv /tmp/lst src/hbmame/hbmame.lst
grep -q '^ff3ae$' src/hbmame/hbmame.lst
mkdir -p build-local/include/SDL2 && cp /w/sdl_ttf_stub.h build-local/include/SDL2/SDL_ttf.h   # the image has the runtime only
mkdir -p build-local/lib && ln -s /usr/lib/x86_64-linux-gnu/libSDL2_ttf-2.0.so.0 build-local/lib/libSDL2_ttf.so
s=$(date +%s)
make TARGET=hbmame SUBTARGET=ff3ae USE_QTDEBUG=0 IGNORE_GIT=1 NOWERROR=1 SYMBOLS=0 NO_SYMBOLS=1 TOOLS=0 TESTS=0 \
  DEPRECATED=0 REGENIE=1 -j"$J" ARCHOPTS=-I"$T"/build-local/include LDOPTS=-L"$T"/build-local/lib
strip -o /w/out/hbmameff3ae hbmameff3ae
echo "built in $(( $(date +%s) - s )) s"
