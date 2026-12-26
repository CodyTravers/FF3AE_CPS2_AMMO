"""Proof: every Mesen-logged call of $C0:E81D (tools/mesen/explore.lua UNPACK_LOG=1) against ff3_unpack.unpack() on
the cart. usage: check_unpack.py <run dir>... ; prints one line per distinct (source, output) and a total."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hirom
import ff3_unpack

rom = hirom.load()
ok = bad = 0
seen = set()
for d in sys.argv[1:]:
    for f in sorted(os.listdir(os.path.join(d, "unpack"))):
        src = int(f.split("_")[0], 16)
        got = open(os.path.join(d, "unpack", f), "rb").read()
        key = (src, hash(got))
        if key in seen:
            continue
        seen.add(key)
        mine, used = ff3_unpack.unpack(rom, hirom.off(src))
        if mine == got:
            ok += 1
        else:
            bad += 1
            n = next((i for i in range(min(len(mine), len(got))) if mine[i] != got[i]), min(len(mine), len(got)))
            print(f"MISMATCH {src:06x}: ours {len(mine)} B, game {len(got)} B, first difference at {n}")
print(f"{ok}/{ok + bad} distinct unpack calls match byte for byte")
sys.exit(1 if bad else 0)
