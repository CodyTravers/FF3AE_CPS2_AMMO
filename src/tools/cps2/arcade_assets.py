"""The arcade shell's art for CPS-2 (M4; game/cps2/arcade.c), from the cart at build time: FF3's own title and
character select screens, rebuilt as the SNES shell leaves them in VRAM (checked against Mesen VRAM / CGRAM / OAM
dumps of the title at frame 9060 and the 2-player select at 9360; docs/m4.md):

  title     BG1 (4bpp): the tiles block $EF:5695 at VRAM word $5000, the map block $EF:6504 (after its 16-byte
            header) at $7800, CGRAM palette 2 from $EC:FC68; the CAPCOM logo its tiles $E0-$F7 (uncompressed at
            $EE:F9DF; 8 x 3 from column 12, row 24) in palette 7 from $EC:FCE8; the "3" in sprites: tiles from block $EF:668F (from
            byte $E68, at VRAM word $4000; its tile $2E on at VRAM tile $30), its palette at the block's byte $2C88; the sprites' places are the
            title's (nine 16x16 / 32x32 entries, ARC_TITLE_OAM). The logo widened 3/2 as FF2AE's title and the
            playfield (nearest pixel: SNES x -> CPS x floor(1.5 x)); the CAPCOM logo under it 1:1.
  select    a card per player: its frame, 1PLAYER / 2PLAYER label and arrows in sprites (block $EB:F538 at VRAM
            word $6000: a 16-tile wide sheet, 16x16 sprites; 29 entries, ARC_CARD_OAM), the frame's palette $ED:B969;
            the portrait on a BG (each character's 8 KB block, a 16-tile wide sheet: 12 x 14 tiles of portrait in the
            character's palette $ED:B8E9 + 32 (id - 1), then 12 x 2 of its name banner in $EB:F518): Guy $EF:9BD9,
            Haggar $EF:A9B2, Lucia $ED:C226, Dean $EF:415A; the SELECTED! stamp (the sheet's rows 4-6) in $ED:B9A9;
            the heights and weights (text at $EC:9871 and $EC:9891: four strings each, '\\' ends one).
  big font  the select's PLAYER SELECT letters (block $ED:BA31, 2bpp, tile $80 + 4 n for letter n: 2 x 2 tiles,
            $80 the space), 1:1 on scroll1, its palette $EC:FC20 (4 colours).

The picked card's blue frame is ours (the frame's palette with red and blue swapped): the SNES's blue was not in the
dumps. The frame's "3" for a third player's label is the HUD font's (the sheet has 1 and 2 only), drawn by arcade.c.
A CPU partner's card is the AUTO 2P select's COM card: the same frame with the COM label row (CARD_COM_LABEL).
"""
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
for d in ("../rom", "."):
    sys.path.insert(0, os.path.join(HERE, d))
import hirom  # noqa: E402
import ff3_unpack  # noqa: E402
import cps_gfx as G  # noqa: E402
import player_cloth  # noqa: E402

PORTRAIT = {1: 0xEF9BD9, 2: 0xEFA9B2, 3: 0xEDC226, 4: 0xEF415A}
# the title's "3" (x, y, tile, large) and the select card's frame (x, y, tile) as the SNES shows them (OAM; y is the
# line before the sprite's first)
ARC_TITLE_OAM = [(160, 39, 0x00, 1), (160, 71, 0x04, 1), (192, 39, 0x08, 0), (192, 55, 0x0A, 0), (192, 71, 0x0C, 0),
                 (160, 103, 0x0E, 0), (192, 87, 0x28, 0), (176, 103, 0x2A, 0), (192, 103, 0x2C, 0)]
ARC_CARD_OAM = [(104, 31, 0x04), (104, 79, 0x28), (104, 95, 0x28), (104, 111, 0x28), (104, 127, 0x28),
                (104, 143, 0x28), (8, 79, 0x26), (8, 95, 0x26), (8, 111, 0x26), (8, 127, 0x26), (8, 143, 0x26),
                (8, 159, 0x20), (24, 167, 0x4E), (40, 167, 0x4E), (56, 167, 0x4E), (72, 167, 0x4E), (88, 167, 0x4E),
                (104, 159, 0x24), (48, 31, 0x2C), (64, 31, 0x2E), (80, 31, 0x02), (88, 31, 0x03), (32, 31, 0x2A),
                (8, 31, 0x00), (8, 47, 0x26), (104, 47, 0x28)]
CARD_DIGIT = (16, 31)                                 # the label's digit sprite: tile $0E "1", $0C "2"
# the AUTO 2P select's COM card label (a CPU partner's card, docs/partner.md): its label row as the SNES's OAM has it
# for the second card (Mesen OAM dump at frame 9450, captures/partner/x2), moved to the first card's place; the rest of
# the card is the 1PLAYER frame's
CARD_COM_LABEL = [(8, 31, 0x06), (37, 31, 0x07), (51, 31, 0x0A), (60, 31, 0x0B), (76, 31, 0x02), (88, 31, 0x03),
                  (104, 31, 0x04), (24, 31, 0x03)]
CARD_ARROWS = [(8, 63, 0x4A), (104, 63, 0x4C)]
CARD_X0, CARD_Y0 = 8, 32                               # the card's top left on the SNES (P1's)
PORTRAIT_AT = (16, 40)                                 # the portrait's top left on the SNES (BG1, scrolled)


def unpack(rom, a):
    d, _ = ff3_unpack.unpack(rom, hirom.off(a))
    return bytes(d)


def rom_bytes(rom, a, n):
    o = hirom.off(a)
    return bytes(rom[o:o + n])


def tile4(data, t, bpp=4):
    """an 8x8 tile's pens (SNES planar) from data at tile t"""
    b = data[t * 8 * bpp:(t + 1) * 8 * bpp]
    if len(b) < 8 * bpp:
        b = b + bytes(8 * bpp - len(b))
    out = np.zeros((8, 8), np.uint8)
    for y in range(8):
        for x in range(8):
            v = 0
            for pl in range(bpp):
                v |= (b[(pl >> 1) * 16 + y * 2 + (pl & 1)] >> (7 - x) & 1) << pl
            out[y, x] = v
    return out


def cps_words(pal16):
    """a SNES palette (32 bytes, 16 colours) as CPS-2 words: SNES pen k+1 at word k (game_sprites' rule)"""
    w = []
    for k in range(16):
        c = pal16[2 * k] | pal16[2 * k + 1] << 8 if 2 * k + 1 < len(pal16) else 0
        w.append(0xF000 | ((c & 31) >> 1) << 8 | ((c >> 5 & 31) >> 1) << 4 | ((c >> 10 & 31) >> 1))
    return w[1:] + [0]


class Canvas:
    """an image of (palette index, SNES pen) pixels; pen 0 transparent"""
    def __init__(self, w, h):
        self.pen = np.zeros((h, w), np.uint8)
        self.pal = np.zeros((h, w), np.uint8)

    def put_tile(self, x, y, t, pal, hf=False, vf=False):
        if hf:
            t = t[:, ::-1]
        if vf:
            t = t[::-1, :]
        h, w = self.pen.shape
        for yy in range(8):
            for xx in range(8):
                X, Y = x + xx, y + yy
                if t[yy, xx] and 0 <= X < w and 0 <= Y < h:
                    self.pen[Y, X] = t[yy, xx]
                    self.pal[Y, X] = pal

    def sprite(self, sheet, x, y, n, size, pal):
        """an OBJ of size 16 / 32 at (x, y) from a 16-tile wide sheet, tile n"""
        for ty in range(size // 8):
            for tx in range(size // 8):
                tt = ((n & 0xF0) + ((n + tx) & 0x0F) + ty * 16) & 0x1FF
                self.put_tile(x + tx * 8, y + ty * 8, tile4(sheet, tt), pal)

    def crop(self, x0, y0, x1, y1):
        c = Canvas(x1 - x0, y1 - y0)
        c.pen = self.pen[y0:y1, x0:x1].copy()
        c.pal = self.pal[y0:y1, x0:x1].copy()
        return c

    def widen(self):
        """3/2 nearest: SNES column x covers CPS columns floor(1.5 x) .. floor(1.5 (x + 1)) - 1"""
        h, w = self.pen.shape
        c = Canvas((3 * w) // 2, h)
        for X in range(c.pen.shape[1]):
            x = (2 * X) // 3
            c.pen[:, X] = self.pen[:, x]
            c.pal[:, X] = self.pal[:, x]
        return c


class Sprites:
    """CPS 16x16 sprite tiles (deduplicated) and images as pieces (dx, dy, tile, attr = palette)"""
    def __init__(self):
        self.tiles, self.index, self.imgs, self.pieces = [], {}, [], []

    def tile(self, t):
        key = t.tobytes()
        if key not in self.index:
            self.index[key] = len(self.tiles)
            self.tiles.append(t)
        return self.index[key]

    def image(self, cv, pal_base=0):
        """the canvas cut into 16x16 cells; a cell with pixels of several palettes gives a piece for each"""
        self.imgs.append(len(self.pieces))
        h, w = cv.pen.shape
        for y in range(0, h, 16):
            for x in range(0, w, 16):
                pen = np.zeros((16, 16), np.uint8)
                pal = np.zeros((16, 16), np.uint8)
                ph, pw = min(16, h - y), min(16, w - x)
                pen[:ph, :pw] = cv.pen[y:y + ph, x:x + pw]
                pal[:ph, :pw] = cv.pal[y:y + ph, x:x + pw]
                for p in sorted(set(pal[pen > 0].tolist())):
                    t = np.where((pen > 0) & (pal == p), pen - 1, 15).astype(np.uint8)   # SNES 1-15 -> CPS 0-14
                    self.pieces.append((x, y, self.tile(t), pal_base + p))
        return len(self.imgs) - 1


def build(rom):
    """-> (sprite tiles 16x16 [arrays of CPS pens], scroll1 8x8 tiles [lists], header lines, C lines)"""
    sp = Sprites()
    H, C = [], []
    pals = []                                          # CPS palette words, 16 each
    sets = []                                          # each set's first palette

    # ---- the title (set 0: palette 0 the logo, 1 the "3")
    sets.append(len(pals))
    bg_tiles = unpack(rom, 0xEF5695)
    bg_map = unpack(rom, 0xEF6504)[16:]
    obj = unpack(rom, 0xEF668F)
    obj_tiles, obj_pal = obj[0xE68:], obj[0x2C88:0x2CA8]
    obj_tiles = obj_tiles[:46 * 32] + bytes(64) + obj_tiles[46 * 32:]   # (VRAM tiles $2E-$2F are left out: $30 on
                                                                       # is the block's tile $2E on)
    pals.append(cps_words(rom_bytes(rom, 0xECFC68, 32)))
    pals.append(cps_words(obj_pal))
    cv = Canvas(256, 224)
    for r in range(28):
        for c in range(32):
            m = bg_map[2 * (r * 32 + c)] | bg_map[2 * (r * 32 + c) + 1] << 8
            if m & 0x3FF:
                cv.put_tile(c * 8, r * 8, tile4(bg_tiles, m & 0x3FF), 0, m & 0x4000, m & 0x8000)
    pals.append(cps_words(rom_bytes(rom, 0xECFCE8, 32)))
    capcom_tiles = rom_bytes(rom, 0xEEF9DF, 24 * 32)
    for r in range(3):                                 # the CAPCOM logo: tiles $E0-$F7 (uncompressed at $EE:F9DF),
        for c in range(8):                             # 8 x 3 at column 12, row 24 (written by the shell), palette 7
            cv.put_tile((12 + c) * 8, (24 + r) * 8, tile4(capcom_tiles, r * 8 + c), 2)
    for x, y, n, big in reversed(ARC_TITLE_OAM):       # (the first entry on top: drawn last)
        cv.sprite(obj_tiles, x, y + 1, n, 32 if big else 16, 1)
    rows = np.nonzero(cv.pen.any(axis=1))[0]
    split = 160                                        # the logo above, the CAPCOM logo below
    lo = [r for r in rows if r < split]
    hi = [r for r in rows if r >= split]
    cols = np.nonzero(cv.pen[:split].any(axis=0))[0]
    logo = cv.crop(int(cols[0]), int(lo[0]), int(cols[-1]) + 1, int(lo[-1]) + 1).widen()
    lx, ly = (3 * int(cols[0])) // 2, int(lo[0])
    cols2 = np.nonzero(cv.pen[split:].any(axis=0))[0]
    capcom = cv.crop(int(cols2[0]), int(hi[0]), int(cols2[-1]) + 1, int(hi[-1]) + 1)
    img_logo = sp.image(logo)
    img_capcom = sp.image(capcom)
    H.append(f"#define ARC_LOGO {img_logo}\n#define ARC_LOGO_X {lx}\n#define ARC_LOGO_Y {ly}")
    H.append(f"#define ARC_CAPCOM {img_capcom}\n#define ARC_CAPCOM_X {int(cols2[0]) + 64}\n#define ARC_CAPCOM_Y {int(hi[0])}")

    # ---- the select (set 1: 0 the frame, 1 the picked frame, 2 the stamp, 3 the banner, 4-7 the portraits, 8-15 the
    # portraits' clothes in a second and a third copy's colours: player_cloth.py)
    sets.append(len(pals))
    sheet = unpack(rom, 0xEBF538)
    frame_pal = cps_words(rom_bytes(rom, 0xEDB969, 32))
    pals.append(frame_pal)
    pals.append([(w & 0xF0F0) | (w & 0x0F00) >> 8 | (w & 0x000F) << 8 for w in frame_pal])   # (ours: red <-> blue)
    pals.append(cps_words(rom_bytes(rom, 0xEDB9A9, 32)))
    pals.append(cps_words(rom_bytes(rom, 0xEBF518, 32)))
    for cid in range(1, 5):
        pals.append(cps_words(rom_bytes(rom, 0xEDB8E9 + 32 * (cid - 1), 32)))
    # the frame with its label's digit (1, 2, none: a third player's "3" is the HUD font's, arcade.c), as the
    # SNES's OAM: the digit's entry after the label's left end (entry 23), the first entry on top; each also picked
    frames = []
    for dig in (0x0E, 0x0C, None, "COM"):
        oam = list(ARC_CARD_OAM)
        if dig == "COM":                               # (the COM card: its own label row)
            oam = [e for e in oam if e[1] != 31] + CARD_COM_LABEL
        elif dig is not None:
            oam.insert(24, (CARD_DIGIT[0], CARD_DIGIT[1], dig))
        cv = Canvas(112, 152)
        for x, y, n in reversed(oam):
            cv.sprite(sheet, x - CARD_X0, y + 1 - CARD_Y0, n, 16, 0)
        frames.append(cv)
    img_frame = [sp.image(cv, 0) for cv in frames]
    img_frame_p = [sp.image(cv, 1) for cv in frames]
    ar = Canvas(112, 16)
    for x, y, n in CARD_ARROWS:
        ar.sprite(sheet, x - CARD_X0, 0, n, 16, 0)
    img_arrows = sp.image(ar, 0)
    sides = Canvas(112, 16)                            # (the arrows' tiles hold the frame's sides at their height:
    for (x, y, n), side in zip(CARD_ARROWS, (0x26, 0x28)):   # with the arrows off, the plain sides there)
        sides.sprite(sheet, x - CARD_X0, 0, side, 16, 0)
    img_sides = sp.image(sides, 0)
    img_sides_p = sp.image(sides, 1)
    stamp = Canvas(128, 24)
    for t in range(48):                                # (columns 0-9: the arrows and the frame's foot are after it)
        if t % 16 < 10:
            stamp.put_tile((t % 16) * 8, (t // 16) * 8, tile4(sheet, 64 + t), 0)
    cols = np.nonzero(stamp.pen.any(axis=0))[0]
    stamp = stamp.crop(0, 0, int(cols[-1]) + 1, 24)
    img_stamp = sp.image(stamp, 2)
    portraits, clothed = [], []
    for cid in range(1, 5):
        blk = unpack(rom, PORTRAIT[cid])
        cv = Canvas(96, 128)
        for r in range(16):
            for c in range(12):
                cv.put_tile(c * 8, r * 8, tile4(blk, r * 16 + c), 0 if r < 14 else 1)
        cv.pal = np.where(cv.pal == 0, 3 + cid, 3).astype(np.uint8)
        portraits.append(sp.image(cv, 0))
        clothed.append(cv)
    # a second and a third copy's portrait: the clothes' pixels in tiles and palettes of their own
    copies = []
    for cid in range(1, 5):
        px, pal = player_cloth.card_pixels(rom, cid)
        on = player_cloth.cloth("card", cid, px)
        for v, words in enumerate(player_cloth.recoloured("card", cid, pal)):
            cv = clothed[cid - 1].crop(0, 0, 96, 128)
            for x, y in on:
                cv.pal[y, x] = len(pals) - sets[1]
            pals.append(cps_words(b"".join(w.to_bytes(2, "little") for w in words)))
            copies.append(sp.image(cv, 0))
    H.append(f"#define ARC_FRAME {img_frame[0]}   /* + 0 1PLAYER, 1 2PLAYER, 2 PLAYER, 3 COM (ARC_FRAME_COM) */\n"
             f"#define ARC_FRAME_COM 3\n"
             f"#define ARC_FRAME_PICKED {img_frame_p[0]}\n#define ARC_DIGIT_DX {CARD_DIGIT[0] - CARD_X0 + 4}"
             f"\n#define ARC_DIGIT_DY {CARD_DIGIT[1] + 1 - CARD_Y0 + 4}")
    H.append(f"#define ARC_ARROWS {img_arrows}\n#define ARC_ARROWS_DX 0\n#define ARC_ARROWS_DY {CARD_ARROWS[0][1] + 1 - CARD_Y0}"
             f"\n#define ARC_SIDES {img_sides}   /* the frame's sides where the arrows are, without them */"
             f"\n#define ARC_SIDES_PICKED {img_sides_p}   /* (the picked frame's) */")
    H.append(f"#define ARC_SELECTED {img_stamp}\n#define ARC_SELECTED_DX {(112 - stamp.pen.shape[1]) // 2}"
             f"\n#define ARC_SELECTED_DY 64")
    H.append(f"#define ARC_PORTRAIT {portraits[0]}   /* + id - 1 */\n#define ARC_PORTRAIT_DX {PORTRAIT_AT[0] - CARD_X0}"
             f"\n#define ARC_PORTRAIT_DY {PORTRAIT_AT[1] - CARD_Y0}")
    H.append(f"#define ARC_PORTRAIT_COPY {copies[0]}   /* + 2 (id - 1) + v - 1: a copy's, its clothes in set v */")
    H.append(f"#define ARC_SET_TITLE 0\n#define ARC_SET_SELECT 1\n#define ARC_PALS {len(pals)}")
    H.append(f"#define ARC_IMGS {len(sp.imgs)}")
    H.append("extern const uint16_t arc_img[ARC_IMGS + 1];   /* each image's first piece */")
    H.append("extern const uint16_t arc_piece[];             /* dx, dy, tile (+ ARC_SP), attribute (palette) */")
    H.append("extern const uint16_t arc_pal[ARC_PALS][16];   /* CPS-2 colour words */")
    H.append("extern const uint8_t arc_pal_set[3];           /* each set's first palette */")
    C.append("const uint16_t arc_img[ARC_IMGS + 1] = {" + ",".join(str(v) for v in sp.imgs + [len(sp.pieces)]) + "};")
    C.append("const uint16_t arc_piece[] = {" + ",".join(f"{x},{y},{t},{a}" for x, y, t, a in sp.pieces) + "};")
    C.append("const uint16_t arc_pal[ARC_PALS][16] = {" + ",".join(
        "{" + ",".join(f"0x{w:04x}" for w in p) + "}" for p in pals) + "};")
    C.append("const uint8_t arc_pal_set[3] = {" + ",".join(str(v) for v in sets + [len(pals)]) + "};")
    # heights and weights ($EC:9871, $EC:9891: "5'10\"\" ... '\\' after each), as C strings
    def strings(a, n):
        out, s, o = [], "", hirom.off(a)
        while len(out) < n:
            b = rom[o]
            o += 1
            if b == 0x5C:
                out.append(s.strip())
                s = ""
            else:
                s += chr(b)
        return out
    heights, weights = strings(0xEC9871, 4), strings(0xEC9891, 4)
    H.append("extern const char *const arc_height[4], *const arc_weight[4];   /* by id - 1 (weight: digits; lbs ^ ~) */")
    esc = lambda s: s.replace("\\", "\\\\").replace('"', '\\"')
    C.append("const char *const arc_height[4] = {" + ",".join(f'"{esc(s)}"' for s in heights) + "};")
    C.append("const char *const arc_weight[4] = {" + ",".join(f'"{esc(s)}"' for s in weights) + "};")

    # ---- scroll1: the big letters (tiles $80-$FF of $ED:BA31, 2bpp; pens 1-3 kept, 0 transparent), solid pens
    font = unpack(rom, 0xEDBA31)
    s1 = []
    for t in range(0x80, 0x100):
        b = tile4(font, t, 2)
        s1.append([[int(v) or 15 for v in row] for row in b])
    big_pal = rom_bytes(rom, 0xECFC20, 8)
    w = [0] * 16
    for k in range(1, 4):
        c = big_pal[2 * k] | big_pal[2 * k + 1] << 8
        w[k] = 0xF000 | ((c & 31) >> 1) << 8 | ((c >> 5 & 31) >> 1) << 4 | ((c >> 10 & 31) >> 1)
    C.append("const uint16_t arc_big_pal[16] = {" + ",".join(f"0x{v:04x}" for v in w) + "};")
    H.append("extern const uint16_t arc_big_pal[16];   /* the big letters' scroll1 palette */")
    n_big = len(s1)
    for p in range(15):
        s1.append([[p] * 8 for _ in range(8)])
    return sp.tiles, s1, n_big, H, C


def add(rom, gfx, s1_hook):
    """called by game_assets.py: the sprite tiles appended to gfx now (their first code ARC_SP); s1_hook() later
    appends the scroll1 tiles. -> (H, C, s1_append(gfx, base_code) -> H lines)"""
    tiles, s1, n_big, H, C = build(rom)
    H.insert(0, f"#define ARC_SP {len(gfx) // 128}   /* the arcade shell's sprite tiles (arcade_assets.py) */")
    for t in tiles:
        gfx += G.encode_16(t.tolist())

    def s1_append(gfx, s1_code):
        for t in s1:
            gfx += G.encode_8_pair(t, t)
        return [f"#define ARC_S1_BIG {s1_code}   /* the big letters: tile $80 + k at ARC_S1_BIG + k */",
                f"#define ARC_S1_SOLID {s1_code + n_big}   /* + pen (0-14): solid tiles */"]
    return H, C, s1_append
