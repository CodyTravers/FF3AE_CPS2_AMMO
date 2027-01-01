"""The players' clothes on the select's cards and the continue screen, for the duplicates' colours (build time).

A second or third copy of a character is drawn in a set of its own (player_pals.py: the clothing recoloured, hair and
skin the SNES's); the select's card portrait and the continue screen's lying figure and PLAYER SELECT face show the
same set. These pictures have palettes of their own, not the play's, and most of
their clothing pens also draw something else (Guy's darkest gi red the wall and his hair; Haggar's strap his skin;
Lucia's top and Dean's vest the shackle), so a palette alone cannot do it: the clothing is marked by pixel (MASKS: pens
within outlines, in the picture's SNES pixels) and drawn from tiles of its own in a palette of its own, the picture's
with those pens turned to the set's look (player_pals.LOOKS; Dean's near-white vest by a ramp of the look's hue).
Set 0 is the SNES's picture, its tiles and palettes as before.

  card   the select's portrait (96 x 112): Guy's gi, Haggar's shoulder strap (its buckle kept), Lucia's top, Dean's vest
         (its buckles and his headband kept)
  lie    the continue's lying figure, both parts and every frame of its lists (x, y from its slot): the same clothes,
         and Lucia's shorts; the shackle kept
  face   PLAYER SELECT's face there: Guy's gi, Dean's vest. Haggar's shows no strap and Lucia's only her jacket (kept
         in play too): the SNES's in every set

usage: python3 -I player_cloth.py <cart> <out dir>   (the comparison pictures cards.png, figures.png)
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
for d in ("../rom", "../census", "."):
    sys.path.insert(0, os.path.join(HERE, d))
import hirom  # noqa: E402
import player_pals as P  # noqa: E402

ALL = None                                              # (no outline: everywhere)
# {kind: {id: [(pens, outline or ALL, [outlines left out])]}}
MASKS = {
    "card": {
        1: [((11, 12, 13), ALL, []),
            ((14,), [(30, 50), (22, 52), (17, 55), (10, 58), (6, 62), (4, 74), (4, 90), (8, 112), (19, 112), (16, 100),
                     (16, 85), (21, 70), (25, 62), (33, 50)], []),
            ((14,), [(55, 35), (67, 35), (72, 39), (80, 45), (90, 53), (96, 53), (96, 62), (86, 72), (83, 80), (83, 88),
                     (80, 95), (79, 112), (28, 112), (40, 98), (55, 75), (62, 64), (66, 55), (67, 46), (63, 41),
                     (56, 39)], [])],
        2: [((8, 9, 10, 11, 12), [(16, 42), (30, 37), (33, 38), (27, 44), (22, 57), (12, 58), (12, 55), (17, 48)], []),
            ((8, 9, 10, 11, 12), [(10, 61), (19, 60), (19, 74), (12, 77), (6, 78), (5, 69), (7, 65)], []),
            ((8, 9, 10, 11, 12), [(10, 80), (19, 77), (21, 86), (28, 98), (37, 112), (27, 112), (20, 106), (13, 99),
                                  (9, 90)], [])],
        3: [((3, 4, 5), ALL, [])],
        4: [((1, 2, 13, 14, 15), [(0, 48), (96, 48), (96, 112), (0, 112)],
             [[(3, 73), (14, 71), (19, 73), (24, 88), (10, 91), (5, 84)],
              [(74, 60), (88, 60), (94, 75), (80, 75), (79, 70)]])],
    },
    "lie": {
        1: [((11, 12, 13, 14), ALL, []),
            ((5, 6, 7), [(-25, -52), (-20, -51), (-6, -39), (-9, -36), (-24, -48)], [])],
        2: [((6, 7, 8, 9, 10, 11, 12), [(-64, -38), (-58, -39), (-52, -44), (-48, -46), (-44, -49), (-36, -52),
                                        (-28, -54), (-18, -55), (-11, -54), (-5, -48), (-5, -43), (-18, -46),
                                        (-30, -46), (-38, -43), (-48, -36), (-58, -27), (-64, -21)], [])],
        3: [((2, 3, 4, 5), [(-42, -41), (-30, -50), (-14, -50), (-14, -38), (-22, -30), (-30, -19), (-42, -15)], []),
            ((2, 3, 4, 5), [(-64, -35), (-58, -35), (-58, 1), (-64, 1)], [])],
        4: [((1, 2, 13, 14, 15), [(-64, -50), (-10, -50), (3, -29), (4, -16), (1, -16), (-5, -28), (-13, -34),
                                  (-26, -34), (-36, -31), (-42, -20), (-42, 1), (-64, 1)],
             [[(-26, -36), (-13, -36), (-13, -27), (-26, -27)]])],
    },
    "face": {
        1: [((11, 12, 13, 14), ALL, [])],
        2: [],
        3: [],
        4: [((13, 14), [(-99, 22), (99, 22), (99, 99), (-99, 99)], [])],      # (y from the face's top)
    },
}


def inside(poly, x, y):
    """the pixel (x, y)'s centre within the outline"""
    x, y, c = x + 0.5, y + 0.5, False
    for (x0, y0), (x1, y1) in zip(poly, poly[1:] + poly[:1]):
        if (y0 > y) != (y1 > y) and x < (x1 - x0) * (y - y0) / (y1 - y0) + x0:
            c = not c
    return c


def cloth(kind, id, px):
    """the pixels of a picture ({(x, y): SNES pen}) that are clothes"""
    return {(x, y) for (x, y), v in px.items() for pens, on, off in MASKS[kind][id]
            if v in pens and (on is ALL or inside(on, x, y)) and not any(inside(o, x, y) for o in off)}


def recoloured(kind, id, pal):
    """the palettes of the clothes in sets 1 and 2 (16 SNES words each) from the picture's own"""
    pens = sorted({k for m in MASKS[kind][id] for k in m[0]})
    out = []
    for look in P.LOOKS[id]:
        if not pens:
            out.append(list(pal))
            continue
        hue, smax, kv, grey_s, _, _ = look
        turn = hue / 360 - P.mean_hue(pal, pens)
        q = list(pal)
        for k in pens:
            h, s, v = P.hsv(pal[k])
            if id == 4:                                 # (Dean's vest, near white here: light to dark the look's
                w = pal[k]                              # colour, as his greys in play)
                l = (0.3 * (w & 31) + 0.59 * (w >> 5 & 31) + 0.11 * (w >> 10 & 31)) / 31
                q[k] = P.word(hue / 360, grey_s + 0.12 * (1 - l) - 0.06 * l, 0.12 + (0.62 + 0.12 * kv) * l)
            else:                                       # (every pen turned by the same angle, the pale ones as
                                                        # deep as the rest: no pink)
                q[k] = P.word(h + turn, max(smax - 0.14, min(s, smax)), min(0.92, v * kv))
        out.append(q)
    return out


def words(rom, a):
    return [P.c16(rom, a + 2 * k) for k in range(16)]


def card_pixels(rom, id):
    """the select's portrait of id as {(x, y): pen} (arcade_assets.py's: 12 x 14 tiles of its block) and its palette"""
    import arcade_assets as A
    blk = A.unpack(rom, A.PORTRAIT[id])
    px = {}
    for r in range(14):
        for c in range(12):
            t = A.tile4(blk, r * 16 + c)
            for y in range(8):
                for x in range(8):
                    if t[y][x]:
                        px[(8 * c + x, 8 * r + y)] = int(t[y][x])
    return px, words(rom, 0xEDB8E9 + 32 * (id - 1))


# ---- the continue's figures: frames of its sprite set (scene_assets.ContMem), a pixel's place from its slot
def frame_cells(mem, f):
    """frame f's 8x8s as (tile source at SET0, x, y), the first on top (the records' order); no record is flipped"""
    import scene_assets as S
    pieces, recs = S.frame_pieces(mem, f)
    vr = {vt + i: src + 32 * i for n, src, vt in pieces for i in range(n)}
    out = []
    for r in recs:
        if r[1] & 0xC0:
            raise SystemExit(f"the continue's frame {f}: a flipped record")
        sz = 4 if r[1] & 2 else 2
        x = r[4] | r[5] << 8
        x -= 65536 * (x > 32767)
        y = 0x40 - (r[2] | r[3] << 8)
        for ty in range(sz):
            for tx in range(sz):
                t = ((r[0] + 16 * ty) & 0xF0) | ((r[0] + tx) & 15)
                if t in vr:
                    out.append((vr[t], x + 8 * tx, y + 8 * ty))
    return out


def cont_figures(rom):
    """{(kind, id): (frames, palette's number)}: the lying figure's ($EC:9D75, $9D7F, $9D84, $A405, $A925) and the
    face's ($EC:A433, $A438)"""
    c8, c16 = P.c8, P.c16
    out = {}
    for id in P.NAMES:
        fr = [c8(rom, 0xEC9D75 + 2 * id), c8(rom, 0xEC9D7F + id), c8(rom, 0xEC9D84 + 2 * id)]
        for t in (0xECA405, 0xECA925):
            p = 0xEC0000 | c16(rom, t + 2 * id)
            while c8(rom, p) != 0xFF:
                fr.append(c8(rom, p))
                p += 2
        out["lie", id] = sorted(set(fr)), c8(rom, 0xEC9D76 + 2 * id)
        out["face", id] = [c8(rom, 0xECA438 + id)], c8(rom, 0xECA433 + id)
    return out


def cont_cloth(rom, mem):
    """({tile source at SET0: its 8 x 8 clothing pixels as CPS pens, 15 none}, {(kind, id): [palette, set 1, set 2]})"""
    import scene_assets as S
    tiles, seen, pals = {}, {}, {}
    pbase = mem.ptr(0, 0)
    for (kind, id), (frames, pn) in cont_figures(rom).items():
        pal = [mem.word(pbase + 32 * pn + 2 * k) for k in range(16)]
        pals[kind, id] = [pal] + recoloured(kind, id, pal)
        for f in frames:
            cells = frame_cells(mem, f)
            top = min(y for _, _, y in cells)
            for src, x0, y0 in cells:
                o = S.obj_8x8(mem, src)
                px = {(x0 + x, y0 + y - (top if kind == "face" else 0)): o[y][x] + 1
                      for y in range(8) for x in range(8) if o[y][x] < 15}
                on = cloth(kind, id, px)
                t = [[o[y][x] if (x0 + x, y0 + y - (top if kind == "face" else 0)) in on else 15 for x in range(8)]
                     for y in range(8)]
                if seen.setdefault(src, t) != t:
                    raise SystemExit(f"the continue's {kind} {id}, frame {f}: tile {src:06x} is clothes in one place only")
                if on:
                    tiles[src] = t
    return tiles, pals


def main():
    from PIL import Image
    import scene_assets as S
    rom, out = hirom.load(sys.argv[1]), sys.argv[2]
    os.makedirs(out, exist_ok=True)
    img = Image.new("RGB", (4 * 100, 3 * 116), (24, 24, 32))
    for id in P.NAMES:
        px, pal = card_pixels(rom, id)
        on, sets = cloth("card", id, px), [pal] + recoloured("card", id, pal)
        for v in range(3):
            for (x, y), c in px.items():
                img.putpixel(((id - 1) * 100 + x, v * 116 + y), P.cps(sets[v][c] if (x, y) in on else pal[c]))
    img.resize((img.width * 3, img.height * 3), Image.NEAREST).save(os.path.join(out, "cards.png"))
    mem = S.ContMem(rom)
    tiles, pals = cont_cloth(rom, mem)
    img = Image.new("RGB", (4 * 116, 3 * 104), (60, 60, 70))
    for (kind, id), (frames, _) in cont_figures(rom).items():
        first = frames if kind == "face" else [P.c8(rom, 0xEC9D75 + 2 * id), P.c8(rom, 0xEC9D7F + id)]
        for v in range(3):
            ps = pals[kind, id]
            for f in reversed(first):
                for src, x0, y0 in reversed(frame_cells(mem, f)):
                    o, cl = S.obj_8x8(mem, src), tiles.get(src)
                    for y in range(8):
                        for x in range(8):
                            if o[y][x] < 15:
                                p = ps[v] if cl and cl[y][x] < 15 else ps[0]
                                X, Y = (id - 1) * 116 + x0 + x + (66 if kind == "lie" else 6), v * 104 + y0 + y + (
                                    100 if kind == "lie" else 2)
                                if 0 <= X < img.width and 0 <= Y < img.height:
                                    img.putpixel((X, Y), P.cps(p[o[y][x] + 1]))
    img.resize((img.width * 3, img.height * 3), Image.NEAREST).save(os.path.join(out, "figures.png"))
    print(f"the continue's clothes: {len(tiles)} 8x8s")


if __name__ == "__main__":
    main()
