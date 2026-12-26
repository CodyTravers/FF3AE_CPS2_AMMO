"""Milestone 0 sprite measure (an estimate until the animation tables are decoded in M1): FF3 streams sprite tiles
uncompressed from ROM (banks $CE-$EB; queue $0FC6 filled at $C0:7E0F from frame chunk lists + a graphics-set
base, table $C1:0000). Counts the unique non-blank 8x8 4bpp tiles (with flips) in a ROM region.
usage: sprite_pool.py <rom> <first offset hex> <end offset hex>"""
import sys
import numpy as np

def unique_tiles(data):
    n = len(data) // 32
    a = np.frombuffer(data[:n * 32], dtype=np.uint8).reshape(n, 32)
    px = np.zeros((n, 8, 8), dtype=np.uint8)
    for y in range(8):
        for p, cols in enumerate(((0, 1), (16, 17))):
            for k, c in enumerate(cols):
                px[:, y, :] |= (np.unpackbits(a[:, c + 2 * y][:, None], axis=1) << (2 * p + k)).astype(np.uint8)
    keys = set()
    for t in px:
        if t.any():
            keys.add(min(t.tobytes(), t[:, ::-1].tobytes(), t[::-1].tobytes(), t[::-1, ::-1].tobytes()))
    return n, len(keys)

if __name__ == "__main__":
    rom = open(sys.argv[1], "rb").read()
    lo, hi = int(sys.argv[2], 16), int(sys.argv[3], 16)
    n, u = unique_tiles(rom[lo:hi])
    print(f"{lo:06x}-{hi:06x}: {n} tile slots, {u} unique non-blank 8x8 tiles ({u * 32 / 1e6:.2f} MB as SNES 4bpp)")
