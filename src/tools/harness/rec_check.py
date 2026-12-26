"""Checks a session.lua recording (rec.txt + wram_<frame>.bin): rebuilds work RAM from the first dump and every
recorded write, and compares it with each later dump. A clean result means the write log is complete (no write
the recorder missed, e.g. by DMA), so every task slice's state before and after can be rebuilt exactly.

usage: python3 -I rec_check.py <capture dir>
"""
import glob
import os
import re
import sys


def main(d):
    dumps = sorted(glob.glob(os.path.join(d, "wram_*.bin")))
    frames = [int(re.search(r"wram_(\d+)", p).group(1)) for p in dumps]
    ram = bytearray(open(dumps[0], "rb").read())
    want = dict(zip(frames, dumps))
    cur = frames[0]
    bad = 0
    checked = 0
    with open(os.path.join(d, "rec.txt")) as f:
        for line in f:
            k = line[0]
            if k in "woi":
                a, v = line[2:].split()
                a = int(a, 16)
                ram[a - 0x7E0000 if a >= 0x7E0000 else a] = int(v, 16)
            elif k == "F":
                # the dump of frame cur was taken just before this marker
                if cur in want and cur != frames[0]:
                    ref = open(want[cur], "rb").read()
                    diff = [i for i in range(len(ref)) if ref[i] != ram[i]]
                    checked += 1
                    if diff:
                        bad += 1
                        print(f"frame {cur}: {len(diff)} bytes differ, first {', '.join('%05x' % i for i in diff[:12])}")
                        ram = bytearray(ref)
                cur = int(line[2:])
    last = frames[-1]
    if last in want and last != frames[0]:
        ref = open(want[last], "rb").read()
        diff = [i for i in range(len(ref)) if ref[i] != ram[i]]
        checked += 1
        if diff:
            bad += 1
            print(f"frame {last} (end): {len(diff)} bytes differ, first {', '.join('%05x' % i for i in diff[:12])}")
    print(f"{checked} dumps checked, {bad} differ")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
