"""The intro's crawl for CPS-2 (build time, from the cart; M4): the shell's step $0C / $0D (game/shell/shell_intro.c)
shows a mode-7 plane, the map $EF:BDBB of the tiles $EB:DB30 (8 bpp from 4 bpp by $EC:5968: CGRAM 0-15), in
perspective: each pair of lines its own scale, A = D = $FF x s >> 8 with s from $053C down by the table $EC:5723
($EC:554A; B = C = 0 at angle 0), centre ($80, $54), scrolls (0, -16), outside the 1024 x 1024 map transparent
($211A = $80). $053C goes from $0A00 to $0180 by 2 a frame, then stays: the plane is drawn from frames rendered here at
scales spaced by a constant ratio (KEY_RATIO), each the box of its 16x16 cells that are not empty.
usage: python3 -I crawl_assets.py <cart> <out dir> [capture dir]   (PNG renders; with a capture: the map and tiles
against its VRAM dumps, renders against its shots)"""
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
for d in ("../rom", "."):
    sys.path.insert(0, os.path.join(HERE, d))
import hirom  # noqa: E402
import ff3_unpack  # noqa: E402

S_FIRST, S_LAST = 0x0A00, 0x0180                     # $053C over step $0D
KEY_RATIO = 1.008                                    # the frames' scales: each 0.8 % nearer than the last


def c16(rom, a):
    o = hirom.off(a)
    return rom[o] | rom[o + 1] << 8


def plane(rom):
    """the plane as one 256 x 256 image of CGRAM indices (the map's top left 32 x 32 tiles; the rest of the
    1024 x 1024 map is tile 0, cleared VRAM: 0), and the 8 bpp tiles / map bytes for the VRAM check"""
    t4, _ = ff3_unpack.unpack(rom, hirom.off(0xEBDB30))
    mp, _ = ff3_unpack.unpack(rom, hirom.off(0xEFBDBB))
    tiles = np.zeros((256, 8, 8), dtype=np.uint8)
    for t in range(256):
        b = t4[t * 32:t * 32 + 32] if len(t4) >= t * 32 + 32 else bytes(32)
        for y in range(8):
            for x in range(8):
                m = 0x80 >> x
                tiles[t, y, x] = ((b[2 * y] & m) != 0) | ((b[2 * y + 1] & m) != 0) << 1 | \
                    ((b[16 + 2 * y] & m) != 0) << 2 | ((b[17 + 2 * y] & m) != 0) << 3
    cells = np.array([mp[0x10 + 2 * i] for i in range(1024)], dtype=np.uint8).reshape(32, 32)
    img = tiles[cells].transpose(0, 2, 1, 3).reshape(256, 256)
    return img, tiles, cells


def line_scales(rom, s):
    """$EC:554A's matrix values for the 224 lines (A = D, signed 8.8) at $053C = s"""
    vals = []
    x = c16(rom, 0xEC5803)                           # ($0544 = 0)
    for k in range(0x71):                            # two lines an entry: 64 for the first 127 lines (the 64th's
                                                     # second line is the next block's header), 49 for the 97 after
        a = (0xFF * (s & 0xFFFF)) >> 8 & 0xFFFF
        vals.append(a - 0x10000 if a & 0x8000 else a)
        s = (s - c16(rom, 0xEC5723 + x)) & 0xFFFF
        x += 2
    return [vals[r // 2] if r < 127 else vals[64 + (r - 127) // 2] for r in range(224)]


def clip13(n):
    return (n | ~1023) if n & 0x2000 else (n & 1023)


def render(img, scales):
    """the plane at the screen (224 x 256, 0 transparent) as the PPU draws mode 7 (bsnes' rounding: each product
    to 1/4 px, & ~63): screen row r is the PPU's line r + 1 with HDMA line r's scale for A and D, HOFS 0, VOFS -16,
    the centre ($80, $54); the map's 1024 x 1024 outside its first 256 x 256 is tile 0 (0)"""
    out = np.zeros((224, 256), dtype=np.uint8)
    xs = np.arange(256)
    hofs, vofs, cx, cy = 0, -16, 0x80, 0x54
    for r in range(224):
        a = d = scales[r]
        y = r + 1
        psx = ((a * clip13(hofs - cx)) & ~63) + (cx << 8)
        psy = ((d * clip13(vofs - cy)) & ~63) + ((d * y) & ~63) + (cy << 8)
        my = psy >> 8
        if not 0 <= my < 256:
            continue
        mx = (psx + a * xs) >> 8
        ok = (mx >= 0) & (mx < 256)
        out[r, ok] = img[my, mx[ok]]
    return out


def key_scales():
    """the scales drawn: S_LAST, then each KEY_RATIO farther, up to S_FIRST (even values, as $053C's)"""
    ks, s = [], float(S_LAST)
    while s < S_FIRST:
        v = int(round(s / 2)) * 2
        if not ks or v != ks[-1]:
            ks.append(v)
        s *= KEY_RATIO
    if ks[-1] != S_FIRST:
        ks.append(S_FIRST)
    return ks


def cps_crawl(rom):
    """per key frame (scale ascending), widened 3/2 (384 x 224): (scale, cell x0, y0, w, h, its 16x16 tiles in rows:
    CPS pens, 15 none)"""
    img, _, _ = plane(rom)
    out = []
    for s in key_scales():
        fr = render(img, line_scales(rom, s))
        fr = fr[:, np.arange(384) * 2 // 3]          # widened 3/2 as the playfield (bg_census.widen; the
        cells = fr.reshape(14, 16, 24, 16).transpose(0, 2, 1, 3)   # ruling: the shell's pictures widened)
        used = cells.reshape(14, 24, 256).any(axis=2)
        ys, xs = np.nonzero(used)
        if not len(ys):
            out.append((s, 0, 0, 0, 0, []))
            continue
        y0, y1, x0, x1 = ys.min(), ys.max() + 1, xs.min(), xs.max() + 1
        tiles = []
        for cy in range(y0, y1):
            for cx in range(x0, x1):
                t = cells[cy, cx].astype(np.int16) - 1
                t[t < 0] = 15
                tiles.append(t.astype(np.uint8))
        out.append((s, int(x0), int(y0), int(x1 - x0), int(y1 - y0), tiles))
    return out


def main(cart, outd, cap=None):
    from PIL import Image
    rom = hirom.load(cart)
    os.makedirs(outd, exist_ok=True)
    img, tiles, cells = plane(rom)
    if cap:                                          # the map and tiles against the console's VRAM
        v = open(os.path.join(cap, "vram_001200.bin"), "rb").read()
        lo, hi = v[0::2], v[1::2]
        bad = sum(lo[128 * r + c] != cells[r, c] for r in range(32) for c in range(32))
        t8 = np.frombuffer(bytes(hi[:0x4000]), dtype=np.uint8).reshape(256, 8, 8)
        print(f"map: {bad} of 1024 differ; tiles: {int((t8 != tiles).sum())} of 16384 pixels differ")
        for f in (1200, 1800, 2400):
            cg = open(os.path.join(cap, f"cgram_{f:06d}.bin"), "rb").read()
            pal = np.array([[(w & 31) * 8, (w >> 5 & 31) * 8, (w >> 10 & 31) * 8]
                            for w in (cg[2 * i] | cg[2 * i + 1] << 8 for i in range(16))], dtype=np.uint8)
            w = open(os.path.join(cap, f"wram_{f:06d}.bin"), "rb").read() if os.path.exists(
                os.path.join(cap, f"wram_{f:06d}.bin")) else None
            if not w:
                continue
            s0 = w[0x53C] | w[0x53D] << 8
            shot = np.array(Image.open(os.path.join(cap, "shots", f"f{f:06d}.png")).convert("RGB"))
            inpal = np.zeros(shot.shape[:2], dtype=bool)
            for c in pal[1:]:
                inpal |= np.abs(shot.astype(int) - c.astype(int)).sum(axis=2) <= 24
            best = None
            for ds in range(-8, 10, 2):
                fr = render(img, line_scales(rom, s0 + ds))
                rgb = pal[fr]
                # (the text's sprites lie over it: compare where the shot shows one of the plane's colours)
                m = (fr > 0) & inpal
                diff = int((np.abs(rgb.astype(int) - shot.astype(int)).sum(axis=2) > 24)[m].sum())
                if best is None or diff < best[0]:
                    best = (diff, ds, int(m.sum()))
            print(f"frame {f}: $053C {s0:04x}, best at {best[1]:+d}: {best[0]} of {best[2]} plane pixels differ")
            fr = render(img, line_scales(rom, s0 + best[1]))
            Image.fromarray(np.hstack([pal[fr], shot])).save(os.path.join(outd, f"crawl_{f}.png"))
    ks = cps_crawl(rom)
    print(f"{len(ks)} key frames, {sum(len(k[5]) for k in ks)} tiles")


if __name__ == "__main__":
    main(*sys.argv[1:])
