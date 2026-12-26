"""Milestone 0 test ROM assets, from the cart only: stage 1's first area on three CPS layers at 384 wide, and Guy's
walk cycle as CPS sprites.

  scroll2 (16x16): the area's BG1 screens 0-1 (512 px) widened 3/2 -> 768 x 256
  scroll3 (32x32): the area's BG2 screen 4 (256 px) widened -> 384 x 256, repeated
  scroll1 (8x8):   our own 8x8 digit / letter font for the frame meter (no Capcom art)
  sprites (16x16): Guy's 8 walk frames (ff3_sprites.py), widened 3/2, cut into 16x16 tiles on each frame's own grid

Output (out dir): gfx.bin (the logical graphics region, MAME's view after loading: cps_gfx.py layouts), and
assets.h (C tables: palettes as CPS words, tilemaps, sprite frames), sizes in assets.txt.
Layer placement (docs/cps2_hw.md): sprites from code 0; scroll2, scroll3 and scroll1 in the scroll window at
$800000 (their codes count from there). Font: glyph i is unit S1_BASE + i, the same 8x8 in both halves.
usage: m0_assets.py <out dir>
"""
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "rom"))
sys.path.insert(0, os.path.join(HERE, "..", "census"))
sys.path.insert(0, HERE)
import hirom, ff3_scripts, ff3_sprites  # noqa: E402
import bg_census as B  # noqa: E402
from render_area import area_state  # noqa: E402
import cps_gfx as G  # noqa: E402

AREA = 0xC3522C          # stage 1, first area (tileset $C4:3000, map $CA:2CE0)
T = G.TRANSPARENT


def rgb15(w):
    return ((w & 31) * 255 // 31, (w >> 5 & 31) * 255 // 31, (w >> 10 & 31) * 255 // 31)


def to_cps_tiles(img_rgb, n, mask):
    """Cut an RGB image (H, W, 3) with a transparency mask into n x n tiles; fit palettes (<= 32 of 15 colours);
    return (tiles: list of pen arrays, tilemap: rows of (tile index or -1, palette, flip x, flip y), palettes)."""
    h, w = mask.shape
    blocks = []
    for y in range(0, h, n):
        row = []
        for x in range(0, w, n):
            m = mask[y:y + n, x:x + n]
            if not m.any():
                row.append(None); continue
            px = img_rgb[y:y + n, x:x + n]
            cols = {tuple(int(v) for v in px[j, i]) for j in range(n) for i in range(n) if m[j, i]}
            row.append((px, m, cols))
        blocks.append(row)
    weights = {}
    for row in blocks:
        for b in row:
            if b:
                for j in range(n):
                    for i in range(n):
                        if b[1][j, i]:
                            c = tuple(int(v) for v in b[0][j, i]); weights[c] = weights.get(c, 0) + 1
    # a tile mixing SNES palettes can hold more than 15 colours: reduce it first (weighted by pixel counts)
    for row in blocks:
        for k, b in enumerate(row):
            if b and len(b[2]) > 15:
                r = G.reduce_colours(b[2], 15, weights)
                px = b[0].copy()
                for j in range(n):
                    for i in range(n):
                        if b[1][j, i]:
                            px[j, i] = r[tuple(int(v) for v in px[j, i])]
                row[k] = (px, b[1], set(r.values()))
    pals = G.optimize_palettes([b[2] for row in blocks for b in row if b], limit=32, size=15, weights=weights)
    tiles, index, tmap = [], {}, []
    for row in blocks:
        out = []
        for b in row:
            if not b:
                out.append((-1, 0, 0, 0)); continue
            pi, cmap, _ = G.best_palette(b[2], pals, weights)
            pen = {c: pals[pi].index(cmap[c]) for c in b[2]}
            t = np.full((n, n), T, dtype=np.uint8)
            for j in range(n):
                for i in range(n):
                    if b[1][j, i]:
                        t[j, i] = pen[tuple(int(v) for v in b[0][j, i])]
            found = None
            for fx, fy in ((0, 0), (1, 0), (0, 1), (1, 1)):
                v = t[:, ::-1] if fx else t
                v = v[::-1, :] if fy else v
                k = (pi, v.tobytes())
                if k in index:
                    found = (index[k], fx, fy); break
            if not found:
                index[(pi, t.tobytes())] = len(tiles); tiles.append(t); found = (len(tiles) - 1, 0, 0)
            out.append((found[0], pi, found[1], found[2]))
        tmap.append(out)
    return tiles, tmap, pals


def layer_image(vram, cg, wram, screens):
    t8 = B.tiles_8x8(vram)
    imgs = [B.screen_image(t8, np.frombuffer(bytes(wram[0x8000 + k * 2048:0x8000 + (k + 1) * 2048]), dtype="<u2"))
            for k in screens]
    idx = B.widen(np.concatenate(imgs, axis=1))
    rgb = np.zeros(idx.shape + (3,), dtype=np.uint8)
    for v in np.unique(idx):
        if v:
            rgb[idx == v] = rgb15(cg[(v >> 4) * 16 + (v & 15)])
    return rgb, idx > 0


def sprite_frames(rom):
    """Guy's walk frames widened, each cut into 16x16 tiles on its own grid. Returns (rgb tiles, masks,
    per-frame [(dx, dy, k)])."""
    pal = [rgb15(w) for w in ff3_sprites.palette(rom, ff3_sprites.GUY_PAL)]
    frames = []
    for p in ff3_sprites.WALK_GUY:
        px = ff3_sprites.frame_pixels(rom, p, ff3_sprites.GUY_BASE)
        xs = [x for x, _ in px]; ys = [y for _, y in px]
        x0, y0 = min(xs), min(ys)
        W, H = max(xs) - x0 + 1, max(ys) - y0 + 1
        img = np.zeros((H, W), dtype=np.uint8)
        for (x, y), c in px.items():
            img[y - y0, x - x0] = c
        img = B.widen(img)                           # widened 3/2 around the frame's own left edge
        frames.append((img, x0 * 3 // 2, y0))
    return pal, frames


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    rom = hirom.load()
    vram, wram, cg = area_state(rom, AREA)
    s2_rgb, s2_m = layer_image(vram, cg, wram, [0, 1])
    s3_rgb, s3_m = layer_image(vram, cg, wram, [4])
    s2 = to_cps_tiles(s2_rgb, 16, s2_m)
    s3 = to_cps_tiles(s3_rgb, 32, s3_m)
    pal, frames = sprite_frames(rom)
    # sprite tiles: each frame on its own 16x16 grid, de-duplicated
    sp_tiles, sp_index, sp_frames = [], {}, []
    for img, ox, oy in frames:
        H, W = img.shape
        pieces = []
        for y in range(0, H, 16):
            for x in range(0, W, 16):
                t = np.full((16, 16), T, dtype=np.uint8)
                blk = img[y:y + 16, x:x + 16]
                t[:blk.shape[0], :blk.shape[1]] = np.where(blk > 0, blk - 1, T)   # pens 1-15 -> 0-14, 0 -> 15
                if (t == T).all():
                    continue
                k = t.tobytes()
                if k not in sp_index:
                    sp_index[k] = len(sp_tiles); sp_tiles.append(t)
                pieces.append((ox + x, oy + y, sp_index[k]))
        sp_frames.append(pieces)
    # the region (docs/cps2_hw.md): sprites from code 0 (128 B units, no mapper); the scroll layers' codes map into
    # the fixed window at $800000 (mapper_cps2): scroll2 code c at $800000 + c * 128, scroll3 at + c * 512, scroll1
    # at + c * 64. Code 0 of each scroll layer is left blank (all pens transparent).
    gfx = bytearray()
    for t in sp_tiles: gfx += G.encode_16(t.tolist())
    WIN = 0x800000
    gfx += b"\xff" * (WIN - len(gfx))
    gfx += b"\xff" * 512                          # blank code 0 for every scroll layer
    s2_base = (len(gfx) - WIN) // 128
    for t in s2[0]: gfx += G.encode_16(t.tolist())
    while len(gfx) % 512: gfx += b"\xff"
    s3_base = (len(gfx) - WIN) // 512
    for t in s3[0]: gfx += G.encode_32(t.tolist())
    s1_base = (len(gfx) - WIN) // 64
    from font8 import FONT                       # our own 8x8 font (tools/cps2/font8.py)
    glyphs = sorted(FONT)
    for g in glyphs:                             # each glyph in both halves: usable in any column
        gfx += G.encode_8_pair(FONT[g], FONT[g])
    open(os.path.join(out, "gfx.bin"), "wb").write(bytes(gfx))
    # C tables
    L = ["/* generated by tools/cps2/m0_assets.py from the cart: do not commit */", "#include <stdint.h>"]

    def pals_c(name, pals, extra=None):
        words = []
        for p in pals:
            ws = [G.cps_colour_dark(c) for c in p] + [0] * (15 - len(p)) + [0]
            words += ws
        L.append(f"const uint16_t {name}[{max(1, len(words))}] = {{" + ",".join(f"0x{w:04x}" for w in words) + "};")
        L.append(f"#define {name.upper()}_N {len(pals)}")

    pals_c("pal_s2", s2[2]); pals_c("pal_s3", s3[2])
    spal = [G.cps_colour_dark(c) for c in pal[1:]] + [0]
    L.append("const uint16_t pal_guy[16] = {" + ",".join(f"0x{w:04x}" for w in spal) + "};")
    for name, (tiles, tmap, _), base in (("s2", s2, s2_base), ("s3", s3, s3_base)):
        rows, cols = len(tmap), len(tmap[0])
        L.append(f"#define {name.upper()}_ROWS {rows}\n#define {name.upper()}_COLS {cols}")
        vals = []
        for row in tmap:
            for t, pi, fx, fy in row:
                code = 0xFFFF if t < 0 else base + t
                attr = pi | (fx << 5) | (fy << 6)
                vals += [code, attr]
        L.append(f"const uint16_t map_{name}[{len(vals)}] = {{" + ",".join(f"0x{v:04x}" for v in vals) + "};")
    L.append(f"#define S1_BASE {s1_base}")
    L.append("const char font_chars[] = \"" + "".join(glyphs) + "\";")
    flat, starts = [], []
    for pieces in sp_frames:
        starts.append(len(flat) // 3)
        for x, y, k in pieces: flat += [x & 0xFFFF, y & 0xFFFF, k]
    starts.append(len(flat) // 3)
    L.append(f"const int16_t guy_pieces[{len(flat)}] = {{" + ",".join(str(v if v < 0x8000 else v - 0x10000) for v in flat) + "};")
    L.append(f"const uint16_t guy_frame_start[{len(starts)}] = {{" + ",".join(map(str, starts)) + "};")
    open(os.path.join(out, "assets.h"), "w").write("\n".join(L) + "\n")
    info = (f"sprites {len(sp_tiles)} tiles ({len(sp_frames)} frames), scroll2 {len(s2[0])} tiles {len(s2[2])} palettes, "
            f"scroll3 {len(s3[0])} tiles {len(s3[2])} palettes, scroll1 {len(glyphs)} glyphs; gfx {len(gfx)} bytes; "
            f"bases s2 {s2_base} s3 {s3_base} s1 {s1_base}")
    open(os.path.join(out, "assets.txt"), "w").write(info + "\n")
    print(info)


if __name__ == "__main__":
    main()
