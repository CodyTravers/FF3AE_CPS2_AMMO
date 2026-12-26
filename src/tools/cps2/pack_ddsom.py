"""Pack a CPS-2 program + graphics region into MAME's ddsom ROM files (docs/cps2_hw.md section 3), encrypting the
program under our own key.

  maincpu  8 x 512 KB, ROM_LOAD16_WORD_SWAP (files hold each 68000 word low byte first), encrypted below the limit
  gfx      0x1800000: 4 x 4 MB at 0 (dd2.13m/15m/17m/19m = words +0/+2/+4/+6 of each 8-byte group) and 4 x 2 MB at
           0x1000000 (dd2.14m/16m/18m/20m); before the split each 2 MB bank is shuffled (the inverse of MAME's
           cps2 unshuffle: loaded 64-bit word s holds logical word (s >> 1) | ((s & 1) << 17))
  audiocpu dd2.01 (0x20000: region 0-0x7FFF then 0x10000-0x27FFF) and dd2.02 (0x20000); a stub Z80 program
  qsound   dd2.11m / dd2.12m, 2 MB each (silence unless --qsound gives a 4 MB sample image)
  key      ddsom.key: our 64-bit master key, the limit, the watchdog instruction
usage: pack_ddsom.py <program.bin> <gfx.bin> <out dir> --master <hex> --limit <hex> --watchdog w1,w2,w3
                     [--z80 <bin>] [--qsound <bin>]
"""
import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cps2crypt  # noqa: E402

GFX_SIZE = 0x1800000
Z80_STUB = bytes([0xF3, 0x31, 0x00, 0xF0, 0x18, 0xFE])   # di; ld sp,$F000; jr $


def shuffle(gfx):
    out = bytearray(len(gfx))
    for b in range(0, len(gfx), 0x200000):
        w = np.frombuffer(bytes(gfx[b:b + 0x200000]), dtype=np.uint64)
        s = np.arange(len(w))
        out[b:b + 0x200000] = w[(s >> 1) | ((s & 1) << 17)].tobytes()
    return bytes(out)


def split64(region):
    a = np.frombuffer(region, dtype=np.uint16).reshape(-1, 4)
    return [a[:, k].tobytes() for k in range(4)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("program"); ap.add_argument("gfx"); ap.add_argument("out")
    ap.add_argument("--master", required=True); ap.add_argument("--limit", required=True)
    ap.add_argument("--watchdog", required=True)
    ap.add_argument("--z80"); ap.add_argument("--qsound")
    ap.add_argument("--phoenix", action="store_true",
                    help="no encryption: a plain program and a dead key (address field $FFFF), as on a Phoenix board")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    prog = open(a.program, "rb").read()
    if len(prog) > 0x400000:
        sys.exit("program over 4 MB")
    prog = prog + b"\xff" * (0x400000 - len(prog))
    wd = tuple(int(x, 16) for x in a.watchdog.split(","))
    if a.phoenix:
        m = int(a.master, 16)
        key = cps2crypt.pack_key_words([m >> 16 & 0xFFFF, m & 0xFFFF, m >> 48, m >> 32 & 0xFFFF,
                                        wd[2], wd[1], wd[0], 0x4000, 0x0900, 0xFFFF])
        enc = prog
    else:
        key = cps2crypt.make_key_file(int(a.master, 16), int(a.limit, 16), watchdog=wd)
        # the limit is inclusive (MAME and jtcps2 decrypt the word AT the limit): that word is never run but the
        # linker puts data there (.rodata starts at $100000), so it stays plain like the vectors
        lim = int(a.limit, 16)
        enc = cps2crypt.encrypt_program(prog, key, cps2crypt.DEFAULT_PLAIN_RANGES + ((lim, lim + 2),))
        assert cps2crypt.decrypt_program(enc, key)[:0x8] == prog[:0x8]
    files = cps2crypt.swap16(enc)
    names = ["dd2e.03e", "dd2e.04e", "dd2e.05e", "dd2e.06e", "dd2e.07", "dd2e.08", "dd2e.09", "dd2e.10"]
    for i, n in enumerate(names):
        open(os.path.join(a.out, n), "wb").write(files[i * 0x80000:(i + 1) * 0x80000])
    open(os.path.join(a.out, "ddsom.key"), "wb").write(key)
    g = open(a.gfx, "rb").read()
    if len(g) > GFX_SIZE:
        sys.exit("gfx over 24 MB")
    g = shuffle(g + b"\xff" * (GFX_SIZE - len(g)))
    lo, hi = split64(g[:0x1000000]), split64(g[0x1000000:])
    for n, d in zip(["dd2.13m", "dd2.15m", "dd2.17m", "dd2.19m"], lo):
        open(os.path.join(a.out, n), "wb").write(d)
    for n, d in zip(["dd2.14m", "dd2.16m", "dd2.18m", "dd2.20m"], hi):
        open(os.path.join(a.out, n), "wb").write(d)
    z = open(a.z80, "rb").read() if a.z80 else Z80_STUB
    region = bytearray(0x50000)
    region[:len(z)] = z
    open(os.path.join(a.out, "dd2.01"), "wb").write(bytes(region[0:0x8000]) + bytes(region[0x10000:0x28000]))
    open(os.path.join(a.out, "dd2.02"), "wb").write(bytes(region[0x28000:0x48000]))
    q = open(a.qsound, "rb").read() if a.qsound else b""
    q = q + bytes(0x400000 - len(q))
    qf = cps2crypt.swap16(q)
    open(os.path.join(a.out, "dd2.11m"), "wb").write(qf[:0x200000])
    open(os.path.join(a.out, "dd2.12m"), "wb").write(qf[0x200000:])
    print(f"packed {a.out}: program {a.program}, gfx {a.gfx}, limit {a.limit}")


if __name__ == "__main__":
    main()
