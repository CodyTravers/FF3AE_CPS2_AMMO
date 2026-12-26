"""FF3 sprite frames from the cart (format read from $C0:7CA4/$C0:7E0F and $C0:A019; docs/rom_map.md).

A frame record (pointer = the object's graphics base + an offset from its animation) is:
  DMA chunk list: entries [count][offset24][slot], $FF ends: count tiles (32 B each) from base + offset go to the
    object's OBJ tile slot + slot (VRAM word $6000 + tile * 16, OBJ name base $6000, sizes 16x16 / 32x32);
  piece list (right after it): entries [tile][flags][y16][x16], $FF ends: tile (+ the object's tile base +$08),
    flags bits 7-6 = V/H flip (EOR the object's +$06), bit 1 = large (32x32, else 16x16); y offset subtracted from
    the object's y (then -1); x added when facing right, else x' = -x - size.
frame(rom, ptr, base) -> (pieces, tiles) and render(...) -> RGBA image, origin at (ox, oy).
Recorded numbers (Mesen, tools/mesen/frames_log.lua): Guy's graphics base $CE:7E00, palette $D1:2218, walk cycle
records WALK_GUY (8 frames, 6 game frames each).
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hirom  # noqa: E402

GUY_BASE = 0xCE7E00
GUY_PAL = 0xD12218
WALK_GUY = [0xCE8169, 0xCE8199, 0xCE81D5, 0xCE820B, 0xCE8247, 0xCE8277, 0xCE82B9, 0xCE82EF]


def s16(v):
    return v - 0x10000 if v & 0x8000 else v


def frame(rom, ptr):
    """(chunks, pieces) of the frame record at ptr: chunks [(count, offset, slot)], pieces [(tile, flags, y, x)]."""
    o = hirom.off(ptr)
    chunks = []
    while rom[o] != 0xFF:
        chunks.append((rom[o], rom[o + 1] | rom[o + 2] << 8 | rom[o + 3] << 16, rom[o + 4]))
        o += 5
    o += 1
    pieces = []
    while rom[o] != 0xFF:
        pieces.append((rom[o], rom[o + 1], s16(rom[o + 2] | rom[o + 3] << 8), s16(rom[o + 4] | rom[o + 5] << 8)))
        o += 6
    return chunks, pieces


def obj_vram(rom, chunks, base):
    """OBJ tile area (512 tiles x 32 B) after the frame's chunk DMAs."""
    v = bytearray(512 * 32)
    for count, off, slot in chunks:
        src = hirom.off(base + off)
        v[slot * 32:(slot + count) * 32] = rom[src:src + count * 32]
    return v


def tile8(v, t):
    o = (t & 511) * 32
    rows = []
    for y in range(8):
        b0, b1, b2, b3 = v[o + 2 * y], v[o + 2 * y + 1], v[o + 16 + 2 * y], v[o + 17 + 2 * y]
        rows.append([(b0 >> (7 - x) & 1) | (b1 >> (7 - x) & 1) << 1 | (b2 >> (7 - x) & 1) << 2 | (b3 >> (7 - x) & 1) << 3
                     for x in range(8)])
    return rows


def frame_pixels(rom, ptr, base, facing_left=False):
    """{(x, y): colour index} relative to the object's position (pieces drawn last-first: OAM order = first on top)."""
    chunks, pieces = frame(rom, ptr)
    v = obj_vram(rom, chunks, base)
    px = {}
    for tile, flags, yo, xo in reversed(pieces):
        size = 32 if flags & 2 else 16
        hf, vf = bool(flags & 0x40), bool(flags & 0x80)
        if facing_left:
            hf = not hf
            x0 = -xo - size
        else:
            x0 = xo
        y0 = -yo - 1
        n = size // 8
        for ty in range(n):
            for tx in range(n):
                t = tile + ty * 16 + tx
                rows = tile8(v, t)
                for y in range(8):
                    for x in range(8):
                        c = rows[y][x]
                        if not c:
                            continue
                        X = tx * 8 + x
                        Y = ty * 8 + y
                        if hf: X = size - 1 - X
                        if vf: Y = size - 1 - Y
                        px[(x0 + X, y0 + Y)] = c
    return px


def palette(rom, addr):
    o = hirom.off(addr)
    return [rom[o + 2 * i] | rom[o + 2 * i + 1] << 8 for i in range(16)]


if __name__ == "__main__":
    from PIL import Image
    rom = hirom.load()
    pal = palette(rom, GUY_PAL)
    rgb = [((w & 31) * 255 // 31, (w >> 5 & 31) * 255 // 31, (w >> 10 & 31) * 255 // 31, 255) for w in pal]
    S = Image.new("RGBA", (8 * 96, 128), (40, 40, 60, 255))
    for i, p in enumerate(WALK_GUY):
        for (x, y), c in frame_pixels(rom, p, GUY_BASE).items():
            X, Y = i * 96 + 32 + x, 120 + y
            if 0 <= X < S.width and 0 <= Y < S.height:
                S.putpixel((X, Y), rgb[c])
    S.resize((S.width * 2, S.height * 2), Image.NEAREST).save(sys.argv[1] if len(sys.argv) > 1 else "guy_walk.png")
