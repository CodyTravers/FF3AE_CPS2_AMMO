"""The game's sprite frames for CPS-2, from the cart (build time; output in out/, never committed).

Every graphics set of the table $C1:0000 (6 bytes: data pointer, graphics base) has, at its base, the palette offset
(3 bytes) and a frame table (6 bytes a frame from +3: the frame record's offset, its box list's offset; as the
engine reads it, game/engine/script.c frame_ptrs). Each frame record is rendered from the cart
(tools/rom/ff3_sprites.py: palette indices, the object's point at (0, 0)), widened 3/2 across (the aspect
ruling, as M0), and cut into 16x16 CPS tiles on its own grid (SNES pens 1-15 -> CPS pens 0-14, 15 transparent: the
CPS palette k is the SNES colour k + 1); tiles are de-duplicated with flips.

Output (out dir):
  sprites.bin   CPS 16x16 sprite tiles (cps_gfx.encode_16), tile k at k * 128
  sprites.h/.c  spr_first[set][frame] (index into the piece list, $FFFFFFFF none) and the piece lists: per frame a count
                then (dx, dy, tile code, attribute bits: flip << 5, (w - 1) << 8) with dx / dy the piece's top-left from
                the object's point (CPS px); spr_pieces_m the same with dx for a mirrored object (dx + 16 (w - 1));
                spr_clip_of[set][frame] (an index into spr_clip, $FFFF none) and spr_clip: the SNES pieces' offsets'
                least and most (dy, dy - size, dx, dx + size: 8 words), for the blink's clip test (main.c snes_shows),
                and spr_clipu: per record where the frame, upright, is wholly inside the clip (clip_union);
                SPR_X_LO / SPR_X_HI: every piece's left and right edges from the object's point, upright or mirrored
                (main.c draw_objects' cull of an object wholly off the screen: no piece wraps into it)
After the cart's sets, one more (SPR_SHADOW): the four shadows the SNES draws under an object in the air
(shadow_pixels), frame kind - 1.
A row's run of non-empty tiles is one piece, and equal runs in consecutive rows one taller piece (FF2AE's speed
lesson, the CPS sprite's own block size: place_blocks): a CPS-2 sprite w x h tiles draws codes c + x + 16 y, so a
block's tiles sit at those codes (a run inside one 16-code row, no wrap: MAME and the jtcps2 core read it alike);
equal blocks share them. Single tiles keep the de-duplication with flips and fill the rows' gaps.
usage: python3 -I game_sprites.py <cart> <out dir> [first set] [last set]
"""
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "rom"))
sys.path.insert(0, os.path.join(HERE, "..", "census"))
sys.path.insert(0, HERE)
import hirom  # noqa: E402
import ff3_sprites as S  # noqa: E402
import cps_gfx  # noqa: E402
from bg_census import widen  # noqa: E402


def set_bases(rom, count=64):
    """The graphics bases of sets 1..count (None where an entry has none)."""
    out = []
    for i in range(count):
        o = hirom.off(0xC10000 + 6 * i)
        base = rom[o + 3] | rom[o + 4] << 8 | rom[o + 5] << 16
        out.append(base if 0xCE <= base >> 16 <= 0xEF else None)
    return out


def frame_table(rom, base):
    """[(record pointer, boxes pointer or None)] of a set's frames."""
    o = hirom.off(base)
    end = None
    frames = []
    n = 0
    while True:
        a = 3 + n * 6
        if end is not None and a >= end:
            break
        e = hirom.off(base + a)
        rec = rom[e] | rom[e + 1] << 8 | rom[e + 2] << 16
        box = rom[e + 3] | rom[e + 4] << 8 | rom[e + 5] << 16
        if rec == 0 or rec >= 0x200000:
            break
        end = rec if end is None else min(end, rec)
        if box:
            end = min(end, box)
        frames.append((base + rec, base + box if box else None))
        n += 1
        if n > 512:
            break
    return frames


def shadow_pixels(rom, kind):
    """The SNES's shadow kind 1-4 under an object in the air ($C0:2DBA): its pieces from the list at $C0:2EFB (by
    the word at $2EFB + 2 (kind - 1); 6 bytes a piece: x, y (its low byte added to the ground's y), tile - $C0,
    attributes (bit 6 the x flip, bits 1-3 the palette: 5); $FFFF ends), 16x16 sprites of the OBJ tiles the common
    load script $C3:4000 sends from $C3:8F42 to VRAM tile $C0 (tiles $CD / $CE, the row below $DD / $DE): {(x, y):
    colour} from the ground point, as the OAM entries place them."""
    def c8(a): return rom[hirom.off(a)]
    def c16(a): return c8(a) | c8(a + 1) << 8
    src = hirom.off(0xC38F42)
    px = {}
    p = 0xC02EFB + c16(0xC02EFB + 2 * (kind - 1))
    while c16(p) != 0xFFFF:
        dx, dy, tile, at = c16(p), c8(p + 2), c8(p + 4), c8(p + 5)
        dx = dx - 0x10000 if dx & 0x8000 else dx
        dy = dy - 0x100 if dy & 0x80 else dy
        for ty in range(2):
            for tx in range(2):
                o = src + (tile + ty * 16 + tx) * 32
                for y in range(8):
                    for x in range(8):
                        c = (rom[o + 2 * y] >> (7 - x) & 1) | (rom[o + 2 * y + 1] >> (7 - x) & 1) << 1 | \
                            (rom[o + 16 + 2 * y] >> (7 - x) & 1) << 2 | (rom[o + 17 + 2 * y] >> (7 - x) & 1) << 3
                        X = tx * 8 + x
                        if at & 0x40:
                            X = 15 - X
                        if c:
                            px[(dx + X, dy + ty * 8 + y)] = c
        p += 6
    return px


def pixels_image(px):
    xs = [x for x, _ in px]
    ys = [y for _, y in px]
    x0, y0 = min(xs), min(ys)
    img = np.zeros((max(ys) - y0 + 1, max(xs) - x0 + 1), dtype=np.uint8)
    for (x, y), c in px.items():
        img[y - y0, x - x0] = c
    return img, x0, y0


def snes_clip(rom, ptr):
    """The extents of a frame record's SNES pieces, as main.c snes_shows walks them (the chunk list, 5 bytes an
    entry, then the pieces, 6 bytes: byte 1 bit 1 the 32 px size, dy, dx): (dy0, dy1, dy0 - size, dy1 - size, dx0,
    dx1, dx0 + size, dx1 + size) as least / most, or None (no pieces, or an offset past +-$2000)."""
    o = hirom.off(ptr)
    while rom[o] != 0xFF:
        o += 5
    o += 1
    v = []
    while rom[o] != 0xFF:
        size = 0x20 if rom[o + 1] & 2 else 0x10
        dy = rom[o + 2] | rom[o + 3] << 8
        dx = rom[o + 4] | rom[o + 5] << 8
        dy -= 0x10000 if dy & 0x8000 else 0
        dx -= 0x10000 if dx & 0x8000 else 0
        if not (-0x2000 <= dy <= 0x2000 and -0x2000 <= dx <= 0x2000):
            return None
        v.append((dy, dy - size, dx, dx + size))
        o += 6
    if not v:
        return None
    return tuple(f(t[i] for t in v) for i in range(4) for f in (min, max))


def clip_union(clip):
    """Per clip record the places where the frame, upright, is wholly inside the SNES's clip mirrored or not (main.c
    snes_shows' first test, the speed pass 4): x in [xa, xa + xw), y in [ya, ya + yw) with the y < $E0 test too, as
    (xa, xw, ya, yw); a width 0 when there is none. From the record (dy, dy - size, dx, dx + size least and most):
    upright y - dy; x + dx, mirrored x - dx - size."""
    out = []
    for k in range(0, len(clip), 8):
        b = clip[k:k + 8]
        xa, xb = -32 - min(b[4], -b[7]), 0x100 - max(b[5], -b[6])
        ya, yb = b[1] - 16, 0xE0 + b[0]
        out += [xa, max(0, xb - xa), ya, max(0, yb - ya)]
    return out


def frame_image(rom, ptr, base):
    px = S.frame_pixels(rom, ptr, base)
    if not px:
        return None, 0, 0
    return pixels_image(px)


class Codes:
    """Sprite tile codes: runs of w tiles inside one 16-code row (first fit), single tiles anywhere."""
    def __init__(self):
        self.tiles = []                # code -> 16x16 array (None: unused, written blank)
        self.free = {}                 # 16-code row -> free codes left at its end (rows filled left to right)
        self.bands = {}                # block height -> [(first row, free codes left at the band's end)]

    def take(self, w):
        for row, left in self.free.items():
            if left >= w:
                c = row * 16 + 16 - left
                self.free[row] = left - w
                return c
        row = len(self.tiles) // 16
        self.tiles.extend([None] * 16)
        self.free[row] = 16 - w
        return row * 16

    def put(self, c, t):
        self.tiles[c] = t

    def take_rect(self, w, h):
        """w x h codes for a block sprite h tiles tall (rows +16 apart): blocks of one height share a band of h
        16-code rows, left to right (first fit)"""
        if h == 1:
            return self.take(w)
        bands = self.bands.setdefault(h, [])
        for i, (row, left) in enumerate(bands):
            if left >= w:
                bands[i] = (row, left - w)
                return row * 16 + 16 - left
        row = len(self.tiles) // 16
        self.tiles.extend([None] * (16 * h))
        bands.append((row, 16 - w))
        return row * 16


def place_blocks(grid, codes, index, runs):
    """A frame's 16 x 16 cells (grid[r][c]: None or (tile, palette)) as CPS-2 block sprites (FF2AE's lesson: the
    sprite's own size): a row's run of cells with one palette, then equal runs (column, width, palette) in
    consecutive rows stacked, up to 16 x 16 tiles. A block's tiles take codes c + x + 16 y (codes.take_rect);
    equal blocks share them (runs); a lone cell keeps the de-duplication with flips (index).
    Returns [(column, row, code, attribute: flips << 5, (w - 1) << 8, (h - 1) << 12, w, palette)]."""
    out, open_ = [], {}

    def close(key, st):
        c, w, pal = key
        r0, rows = st
        h = len(rows)
        if w == 1 and h == 1:
            t = rows[0][0]
            found = None
            for flip, v in ((0, t), (1, t[:, ::-1]), (2, t[::-1]), (3, t[::-1, ::-1])):
                k = index.get(v.tobytes())
                if k is not None:
                    found = (k, flip)
                    break
            if found is None:
                k = codes.take(1)
                codes.put(k, t)
                index[t.tobytes()] = k
                found = (k, 0)
            out.append((c, r0, found[0], found[1] << 5, 1, pal))
            return
        key2 = bytes([w, h]) + b"".join(t.tobytes() for row in rows for t in row)
        k = runs.get(key2)
        if k is None:
            k = codes.take_rect(w, h)
            for y, row in enumerate(rows):
                for x, t in enumerate(row):
                    codes.put(k + x + 16 * y, t)
            runs[key2] = k
        out.append((c, r0, k, (w - 1) << 8 | (h - 1) << 12, w, pal))

    for r, row in enumerate(grid + [[]]):
        here = []
        i = 0
        while i < len(row):
            if row[i] is None:
                i += 1
                continue
            pal = row[i][1]
            j = i
            while j < len(row) and row[j] is not None and row[j][1] == pal and j - i < 16:
                j += 1
            here.append(((i, j - i, pal), [row[x][0] for x in range(i, j)]))
            i = j
        nxt = {}
        for key, tiles in here:
            st = open_.pop(key, None)
            if st is not None and len(st[1]) < 16:
                st[1].append(tiles)
                nxt[key] = st
            else:
                if st is not None:
                    close(key, st)
                nxt[key] = (r, [tiles])
        for key, st in open_.items():
            close(key, st)
        open_ = nxt
    return out


def main(cart, out, first=1, last=None):
    rom = hirom.load(cart)
    bases = set_bases(rom)
    last = last or max(i + 1 for i, b in enumerate(bases) if b)
    codes, index, runs = Codes(), {}, {}
    pieces, pieces_m, first_of = [], [], {}
    clip, clip_of = [], {}
    xlo = xhi = 0                                       # the pieces' x extent from the object's point, both lists
    nframes = singles = blocks = 0
    def add(s, n, img, x0, y0):                         # a frame's picture, its point at (-x0, -y0): widened, cut
        nonlocal nframes, singles, blocks, xlo, xhi
        img = widen(img)
        wx0 = (x0 * 3) // 2
        H, W = img.shape
        grid = []
        for ty in range(0, H, 16):
            row = []
            for tx in range(0, W, 16):
                t = np.full((16, 16), 15, dtype=np.uint8)          # CPS pen 15: transparent
                b = img[ty:ty + 16, tx:tx + 16]
                t[:b.shape[0], :b.shape[1]] = np.where(b > 0, b - 1, 15)   # SNES pens 1-15 -> CPS 0-14
                row.append(None if (t == 15).all() else (t, 0))
            grid.append(row)
        entry = []
        for c, r, k, attr, w, _pal in place_blocks(grid, codes, index, runs):
            entry.append((wx0 + c * 16, y0 + r * 16, k, attr, w))
            if attr & 0xff00:
                blocks += 1
            else:
                singles += 1
        first_of[(s, n)] = len(pieces)
        pieces.append(len(entry))
        pieces_m.append(len(entry))
        for dx, dy, k, attr, w in entry:
            pieces.extend((dx & 0xFFFF, dy & 0xFFFF, k, attr))
            pieces_m.extend(((dx + 16 * (w - 1)) & 0xFFFF, dy & 0xFFFF, k, attr))
            xlo, xhi = min(xlo, dx, -dx - 16 * w), max(xhi, dx + 16 * w, -dx)   # (mirrored: -dx - 16 w to -dx)
        nframes += 1
    for s in range(first, last + 1):
        base = bases[s - 1]
        if base is None:
            continue
        for n, (rec, _box) in enumerate(frame_table(rom, base)):
            try:
                img, x0, y0 = frame_image(rom, rec, base)
            except (IndexError, TypeError):
                continue
            if img is not None:
                add(s, n, img, x0, y0)
                c = snes_clip(rom, rec)
                if c is not None:
                    clip_of[(s, n)] = len(clip) // 8
                    clip.extend(c)
    for n in range(4):                                  # the shadows: set last + 1, frame kind - 1
        img, x0, y0 = pixels_image(shadow_pixels(rom, n + 1))
        add(last + 1, n, img, x0, y0)
    last += 1
    if len(codes.tiles) > 0x10000:
        raise SystemExit("sprite codes past 16 bits")
    os.makedirs(out, exist_ok=True)
    blank = np.full((16, 16), 15, dtype=np.uint8)
    with open(os.path.join(out, "sprites.bin"), "wb") as f:
        for t in codes.tiles:
            f.write(cps_gfx.encode_16([[int(v) for v in row] for row in (blank if t is None else t)]))
    nsets = last + 1
    maxf = 1 + max((n for (_, n) in first_of), default=0)
    with open(os.path.join(out, "sprites.h"), "w") as h:
        h.write("#include <stdint.h>\n#define SPR_SETS %d\n#define SPR_FRAMES %d\n#define SPR_SHADOW %d\n"
                % (nsets, maxf, nsets - 1))
        h.write("#define SPR_X_LO %d\n#define SPR_X_HI %d\n" % (xlo, xhi))
        h.write("extern const uint32_t spr_first[SPR_SETS][SPR_FRAMES];\n"
                "extern const uint16_t spr_pieces[], spr_pieces_m[];\n"
                "extern const uint16_t spr_clip_of[SPR_SETS][SPR_FRAMES];\nextern const int16_t spr_clip[], spr_clipu[];\n")
    with open(os.path.join(out, "sprites.c"), "w") as c:
        c.write('#include "sprites.h"\nconst uint32_t spr_first[SPR_SETS][SPR_FRAMES] = {\n')
        for s in range(nsets):
            c.write("{" + ",".join(str(first_of.get((s, n), 0xFFFFFFFF)) for n in range(maxf)) + "},\n")
        c.write("};\nconst uint16_t spr_pieces[] = {" + ",".join(str(v) for v in pieces) + "};\n")
        c.write("const uint16_t spr_pieces_m[] = {" + ",".join(str(v) for v in pieces_m) + "};\n")
        if len(clip) // 8 >= 0xFFFF:
            raise SystemExit("clip records past 16 bits")
        c.write("const uint16_t spr_clip_of[SPR_SETS][SPR_FRAMES] = {\n")
        for s in range(nsets):
            c.write("{" + ",".join(str(clip_of.get((s, n), 0xFFFF)) for n in range(maxf)) + "},\n")
        c.write("};\nconst int16_t spr_clip[] = {" + ",".join(str(v) for v in clip) + "};\n")
        c.write("const int16_t spr_clipu[] = {" + ",".join(str(v) for v in clip_union(clip)) + "};\n")
    print(f"{nframes} frames, {len(codes.tiles)} CPS tile codes ({len(codes.tiles) * 128 // 1024} KB), "
          f"{singles} single pieces + {blocks} blocks, {len(pieces)} piece words")


if __name__ == "__main__":
    a = sys.argv
    main(a[1], a[2], *(int(x) for x in a[3:5]))
