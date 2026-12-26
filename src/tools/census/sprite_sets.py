"""Exact sprite conversion for the player graphics sets (table $C1:0000, 11 sets with known bases), to check the
census's FF2-calibrated sprite factors on FF3's own frames.

Each set's region [base, next base) is scanned for frame records (ff3_sprites.py format): a chunk list (entries of
count 1-64, offset inside the cart's sprite banks, slot + count <= 128; $FF ends) directly followed by a piece list
(tile < 128, flags only bits 7, 6, 1, offsets within +-256; $FF ends, at least one piece). Every record found is
rendered (palette indices) and cut into CPS 16x16 tiles on the frame's own grid, at 1:1 and widened 3/2; tiles are
de-duplicated over all sets with flips. Also counted: the unique SNES 8x8 tiles the records' chunks load.
usage: sprite_sets.py
"""
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "rom"))
sys.path.insert(0, HERE)
import hirom, ff3_sprites as S  # noqa: E402
from bg_census import widen  # noqa: E402


def sets(rom):
    r = hirom.Rom()
    out = []
    for i in range(64):
        e = r.bytes(0xC10000 + 6 * i, 6)
        base = e[3] | e[4] << 8 | e[5] << 16
        if not 0xC0 <= base >> 16 <= 0xEF:
            break
        out.append(base)
    return out


def valid_record(rom, a, base):
    o = hirom.off(a)
    if o is None:
        return False
    n = 0
    while rom[o] != 0xFF:
        cnt, off, slot = rom[o], rom[o + 1] | rom[o + 2] << 8 | rom[o + 3] << 16, rom[o + 4]
        if not (1 <= cnt <= 64 and slot + cnt <= 128 and off < 0x200000):
            return False
        src = hirom.off(base + off)
        if src is None or not 0x0E0000 <= src < 0x2B0000:
            return False
        o += 5; n += 1
        if n > 8:
            return False
    if n == 0:
        return False
    o += 1
    k = 0
    while rom[o] != 0xFF:
        t, fl = rom[o], rom[o + 1]
        y = S.s16(rom[o + 2] | rom[o + 3] << 8); x = S.s16(rom[o + 4] | rom[o + 5] << 8)
        if t >= 128 or fl & ~0xC2 or abs(x) > 256 or abs(y) > 256:
            return False
        o += 6; k += 1
        if k > 64:
            return False
    return k > 0


def cut16(img):
    keys = set()
    H, W = img.shape
    for y in range(0, H, 16):
        for x in range(0, W, 16):
            t = np.zeros((16, 16), dtype=np.uint8)
            b = img[y:y + 16, x:x + 16]
            t[:b.shape[0], :b.shape[1]] = b
            if t.any():
                keys.add(min(t.tobytes(), t[:, ::-1].tobytes(), t[::-1].tobytes(), t[::-1, ::-1].tobytes()))
    return keys


def main():
    rom = hirom.load()
    bases = sets(rom)
    ends = bases[1:] + [bases[-1] + 0x80000]
    k1, kw, snes, frames = set(), set(), set(), 0
    for base, end in zip(bases, ends):
        a = base
        found = 0
        while a < end:
            if valid_record(rom, a, base):
                chunks, pieces = S.frame(rom, a)
                px = S.frame_pixels(rom, a, base)
                if px:
                    xs = [x for x, _ in px]; ys = [y for _, y in px]
                    img = np.zeros((max(ys) - min(ys) + 1, max(xs) - min(xs) + 1), dtype=np.uint8)
                    for (x, y), c in px.items():
                        img[y - min(ys), x - min(xs)] = c
                    k1 |= cut16(img); kw |= cut16(widen(img))
                    for cnt, off, slot in chunks:
                        s = hirom.off(base + off)
                        for t in range(cnt):
                            snes.add(bytes(rom[s + 32 * t:s + 32 * t + 32]))
                    frames += 1; found += 1
                a += 1
            else:
                a += 1
        print(f"set base {base:06x}: {found} frame records")
    snes.discard(bytes(32))
    print(f"{frames} frames; SNES 8x8 tiles loaded {len(snes)}; CPS 16x16 tiles 1:1 {len(k1)} "
          f"({len(k1) / len(snes):.2f} per SNES tile), widened {len(kw)} ({len(kw) / len(snes):.2f} per SNES tile)")


if __name__ == "__main__":
    main()
