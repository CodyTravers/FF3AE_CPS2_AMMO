"""Render an area's BG map block as 32x32-tile SNES screens (2 KB each), from the cart only.
usage: render_area.py <script addr> <out.png> [cgram dump for palettes 0-1]
The script (ff3_scripts.py) gives: the tileset 'M' to $7F:0000 + 'D' to VRAM $0000, the map 'M' to $7E:8000, the
palette 'C'. Tiles 4bpp, map entries vhopppcc cccccccc."""
import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "rom"))
import hirom, ff3_unpack, ff3_scripts  # noqa: E402
from PIL import Image  # noqa: E402

def snes_rgb(w):
    return ((w & 31) * 255 // 31, (w >> 5 & 31) * 255 // 31, (w >> 10 & 31) * 255 // 31)

def area_state(rom, script):
    """Replays a load script into a VRAM / WRAM / CGRAM image (only what the census needs)."""
    vram = bytearray(0x10000); wram = bytearray(0x20000); cg = [0] * 256
    for op in ff3_scripts.parse(rom, script):
        if op[0] == "M":
            d, _ = ff3_unpack.unpack(rom, hirom.off(op[2]))
            a = ((op[3] >> 16) - 0x7E) * 0x10000 + (op[3] & 0xFFFF)
            wram[a:a + len(d)] = d
        elif op[0] == "D":
            src, v, n = op[2], op[3], op[4]
            if src >> 16 in (0x7E, 0x7F):
                a = ((src >> 16) - 0x7E) * 0x10000 + (src & 0xFFFF); data = wram[a:a + n]
            else:
                data = rom[hirom.off(src):hirom.off(src) + n]
            vram[v * 2:v * 2 + n] = data
        elif op[0] == "C":
            o = hirom.off(op[2])
            for i in range(op[3] // 2):
                cg[op[4] + i] = rom[o + 2 * i] | rom[o + 2 * i + 1] << 8
    return vram, wram, cg

def tile_pixels(vram, chr_base, t):
    o = chr_base + t * 32; px = []
    for y in range(8):
        b0, b1, b2, b3 = vram[o + 2*y], vram[o + 2*y + 1], vram[o + 16 + 2*y], vram[o + 17 + 2*y]
        px.append([((b0 >> (7-x)) & 1) | ((b1 >> (7-x)) & 1) << 1 | ((b2 >> (7-x)) & 1) << 2 | ((b3 >> (7-x)) & 1) << 3
                   for x in range(8)])
    return px

def render_screen(vram, cg, entries, chr_base=0):
    im = Image.new("RGB", (256, 256))
    pix = im.load()
    for i, e in enumerate(entries):
        t, pal, hf, vf = e & 0x3FF, e >> 10 & 7, e >> 14 & 1, e >> 15 & 1
        px = tile_pixels(vram, chr_base, t)
        bx, by = i % 32 * 8, i // 32 * 8
        for y in range(8):
            for x in range(8):
                c = px[7 - y if vf else y][7 - x if hf else x]
                pix[bx + x, by + y] = snes_rgb(cg[pal * 16 + c]) if c else (255, 0, 255)
    return im

if __name__ == "__main__":
    rom = hirom.load()
    script = int(sys.argv[1], 16)
    vram, wram, cg = area_state(rom, script)
    if len(sys.argv) > 3:
        d = open(sys.argv[3], "rb").read()
        for i in range(32): cg[i] = d[2*i] | d[2*i+1] << 8
    mp = [op for op in ff3_scripts.parse(rom, script) if op[0] == "M" and op[3] == 0x7E8000][0]
    blk, _ = ff3_unpack.unpack(rom, hirom.off(mp[2]))
    n = len(blk) // 2048
    S = Image.new("RGB", (256 * n, 256))
    for k in range(n):
        ent = [blk[k*2048 + 2*i] | blk[k*2048 + 2*i + 1] << 8 for i in range(1024)]
        S.paste(render_screen(vram, cg, ent), (256 * k, 0))
    S.save(sys.argv[2]); print(n, "screens")
