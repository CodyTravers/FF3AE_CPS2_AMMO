"""The cutscenes' pictures for CPS-2 (build time, from the cart; M3): each scene's script (tools/rom/ff3_scenes.py)
replayed for its picture opcodes as the shell does them (game/shell/shell.c: $8B the pictures' screen (VRAM
cleared, the counters), $8C load picture n ($EE:0000's table, unpacked into $7F at $082E), $8D place it (palette to
CGRAM at $0824, tiles to VRAM at $081E, its map words on BG1 ($3000) or BG2 ($3800) at (x, y), priority on BG1),
$96 mirror a rectangle), giving the BG1 / BG2 maps of each picture screen (a state at each $8B and after each
place / mirror). usage: python3 -I scene_assets.py <cart> <out dir> [scene ...]   (PNG renders for checking)"""
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
for d in ("../rom", "../census", "."):
    sys.path.insert(0, os.path.join(HERE, d))
import hirom  # noqa: E402
import ff3_unpack  # noqa: E402
import ff3_scenes as S  # noqa: E402
import bg_census as B  # noqa: E402
import player_cloth  # noqa: E402


def c16(rom, a):
    o = hirom.off(a)
    return rom[o] | rom[o + 1] << 8


def picture_src(rom, n):
    """picture n's block: the table $EE:0000 (pictures 0-$17) or $EF:0000 ($18 on), op $8C"""
    if n < 0x18:
        return 0xEE0000 | c16(rom, 0xEE0000 + n * 2)
    return 0xEF0000 | c16(rom, 0xEF0000 + (n - 0x18) * 2)


class Screen:
    """The shell's VRAM (words) / CGRAM as its picture opcodes leave them (the address arithmetic as
    game/shell/shell.c's, map words past a screen's 32 columns or rows included)."""
    def __init__(self):
        self.vram = [0] * 0x8000
        self.cg = [0] * 256
        self.pics = {}
        self.tall = False                              # BG2's map 32 x 64 (scenes $0C on: $2108 = $3A)
        self.clear()

    def clear(self, scene=0):                          # $8B
        self.vram = [0] * 0x8000
        self.v1e, self.m20, self.m22, self.c24, self.t26, self.p28 = 0x10, 0x3000, 0x3800, 0x10, 0, 1
        self.tall = scene >= 0x0C

    def load(self, rom, n):                            # $8C
        d, _ = ff3_unpack.unpack(rom, hirom.off(picture_src(rom, n)))
        self.pics[n] = bytes(d)

    def _header(self, p, keep):
        w, h, npal = p[0], p[1], p[2]
        tlen = p[3] | p[4] << 8
        mo, po, to = (p[5] | p[6] << 8), (p[7] | p[8] << 8), (p[9] | p[10] << 8)
        a2a, a2c = self.t26, ((self.p28 & 0xFF) << 8 | self.p28 >> 8) << 2 & 0xFFFF
        for i in range(npal * 16):                     # the palette into CGRAM at $0824
            self.cg[(self.c24 + i) & 0xFF] = p[po + 2 * i] | p[po + 2 * i + 1] << 8
        for i in range(tlen // 2):                     # the tiles into VRAM at $081E
            self.vram[(self.v1e + i) & 0x7FFF] = p[to + 2 * i] | p[to + 2 * i + 1] << 8
        self.c24 += npal * 16
        self.p28 += npal
        self.v1e += tlen // 2
        self.t26 += tlen // 32
        return w, h, mo, a2a, a2c

    def place(self, n, bg, x, y, keep=False, ybig=0x400):
        """$8D (keep: $9B, each word keeping the palette of the word it covers); x / y past 31 start on the
        map's next screen (+$400 across, ybig down)"""
        p = self.pics[n]
        w, h, mo, a2a, a2c = self._header(p, keep)
        a = x - 0x20 + 0x400 if x >= 0x20 else x
        a += ((y - 0x20) << 5) + ybig if y >= 0x20 else y << 5
        prio = 0x2000 if bg == 0 else 0
        a = ((self.m20 if bg == 0 else self.m22) + a) & 0xFFFF
        row, k, col, line = a, mo, x, y
        for r in range(h):
            a, col = row, x
            for c in range(w):
                m = p[k] | p[k + 1] << 8
                k += 2
                if m & 0x3FF:
                    if keep:
                        v = (m & 0xE3FF) + a2a + (self.vram[a & 0x7FFF] & 0x1C00) + prio
                    else:
                        v = m + a2a + a2c + prio
                    self.vram[a & 0x7FFF] = v & 0xFFFF
                if c + 1 < w:
                    col += 1
                    a += 0x3E1 if col == 0x20 else 1
            line += 1
            row = (row + (0x420 if line == 0x20 else 0x20)) & 0xFFFF

    def copy(self, bg0, x0, y0, bg1, x1, y1, w, h):     # $8E: read back, the priority cleared (BG1's set)
        def at(bg, x, y):
            a = x - 0x20 + 0x400 if x >= 0x20 else x
            a += ((y - 0x20) << 5) + 0x400 if y >= 0x20 else y << 5
            return ((self.m22 if bg else self.m20) + a) & 0xFFFF
        s0, s1, set_ = at(bg0, x0, y0), at(bg1, x1, y1), 0 if bg1 else 0x2000
        for r in range(h):
            a, b, c0, c1 = s0, s1, x0, x1
            for c in range(w):
                self.vram[b & 0x7FFF] = (self.vram[a & 0x7FFF] & 0xDFFF) | set_
                if c + 1 < w:
                    c0 += 1
                    a += 0x3E1 if c0 == 0x20 else 1
                    c1 += 1
                    b += 0x3E1 if c1 == 0x20 else 1
            s0, s1 = s0 + 0x20, s1 + 0x20

    def mirror(self, bg, x0, y0, x1, y1):              # $96: rows of (x1 - x0) words from x0, reversed, x flip
        base = (self.m22 if bg else self.m20) + x0 + y0 * 32
        w, h = (x1 - x0) & 0xFF, (y1 - y0) & 0xFF
        rows = h if h else 1                           # (the read loop ends after the row where its count reaches 1)
        buf = []
        for r in range(rows):
            for c in range(w):
                buf.append(self.vram[(base + r * 32 + c) & 0x7FFF] ^ 0x4000)
        a = base + (max(h - 1, 0)) * 32
        i = len(buf) - 1
        while i >= 0:
            for c in range(w):
                if i < 0:
                    break
                self.vram[(a + c) & 0x7FFF] = buf[i]
                i -= 1
            a -= 32

    def vbytes(self):
        return b"".join(bytes((v & 0xFF, v >> 8)) for v in self.vram)

    def layer(self, bg, base=None, size=None):
        """the BG's map as one image of CGRAM indices: 64 x 32 (512 x 256), 32 x 64 (BG2 when tall: 256 x 512) or
        32 x 32 (256 x 256)"""
        t8 = B.tiles_8x8(self.vbytes())
        if base is None:
            base = 0x3000 if bg == 0 else 0x3800
        if size is None:
            size = "tall" if bg == 1 and self.tall else "wide"
        scr = []
        for k in range(1 if size == "one" else 2):
            ents = np.array(self.vram[base + k * 0x400:base + k * 0x400 + 0x400], dtype=np.uint16)
            scr.append(B.screen_image(t8, ents))
        if size == "one":
            return scr[0]
        return np.vstack(scr) if size == "tall" else np.hstack(scr)


def picture_op(scr, rom, op, raw):
    """one picture opcode replayed on scr ($8B-$8E, $96, $9B)"""
    if op == 0x8C:
        scr.load(rom, raw[1] | raw[2] << 8)
    elif op == 0x8D:
        scr.place(raw[1] | raw[2] << 8, raw[3], raw[4], raw[5])
    elif op == 0x9B:
        scr.place(raw[1] | raw[2] << 8, raw[3], raw[4], raw[5], keep=True)
    elif op == 0x8E:
        scr.copy(*raw[1:9])
    elif op == 0x96:
        scr.mirror(raw[1], raw[2], raw[3], raw[4], raw[5])


PICTURE_OPS = (0x8B, 0x8C, 0x8D, 0x8E, 0x96, 0x9B)


def scene_screens(rom, n):
    b = S.script(rom)
    scr, states = Screen(), []
    for x, op, raw, name in S.scene_ops(b, n):
        if op == 0x8B:
            scr.clear(n)
        elif op in PICTURE_OPS:
            picture_op(scr, rom, op, raw)
            if op in (0x8D, 0x9B):
                states.append((x, [scr.layer(0), scr.layer(1)], list(scr.cg)))
            elif op in (0x8E, 0x96) and states:
                states[-1] = (x, [scr.layer(0), scr.layer(1)], list(scr.cg))
    return states


def screen_ons(rom, n):
    """the picture screen at each screen-on ($81) of scene n: (the $81's offset, [BG1, BG2] images, CGRAM)"""
    b = S.script(rom)
    scr, on, out, cur = Screen(), True, [], None
    for x, op, raw, name in S.scene_ops(b, n):
        if op == 0x80:
            on = False
        elif op == 0x81:
            on = True
            if cur is not None:
                out.append((x, cur[0], cur[1]))
        elif op in PICTURE_OPS:
            if on:
                raise SystemExit(f"scene {n}: picture op {op:02x} at {x:04x} with the screen on")
            if op == 0x8B:
                scr.clear(n)
            else:
                picture_op(scr, rom, op, raw)
            if op != 0x8C:
                cur = ([scr.layer(0), scr.layer(1)], list(scr.cg))
    return out


def blend_screens(rom, n):
    """op $99 (colour math: BG1 on the sub screen added to BG2, BG1's palette 1 stepped by the effect $99 through
    the cart's $EB palettes at $EC:7B2D): per screen-on followed by a $99 (before the next screen-off), BG2's picture
    with BG1's laid over it at their scrolls ($83: both still while it shows), each pixel a pair (BG2's CGRAM index,
    BG1's or 0) numbered from 1. Returns [(the $81's offset, the composite in BG2's 512 x 256, pairs)]"""
    b = S.script(rom)
    ops = S.scene_ops(b, n)
    out = []
    for i, (x, op, raw, name) in enumerate(ops):
        if op != 0x81:
            continue
        scroll = {}
        for _, o2, r2, _n in ops[:i]:
            if o2 == 0x83:
                scroll[r2[1]] = ((r2[2] | r2[3] << 8), (r2[4] | r2[5] << 8))
        after = []
        for _, o2, r2, _n in ops[i + 1:]:
            if o2 == 0x80:
                break
            after.append((o2, r2))
        if not any(o2 == 0x99 for o2, _ in after):
            continue
        if any(o2 in (0x89, 0x93) and r2[3] in (0, 1) for o2, r2 in after):
            raise SystemExit(f"scene {n}: BG1 / BG2 move while blended")
        on = [s for s in screen_ons(rom, n) if s[0] == x][0]
        bg1, bg2 = on[1]
        (x1, y1), (x2, y2) = scroll.get(0, (0, 0)), scroll.get(1, (0, 0))
        ys, xs = np.mgrid[0:256, 0:512]
        p1 = bg1[(ys - y2 + y1) % 256, (xs - x2 + x1) % 512]
        comp = np.zeros((256, 512), dtype=np.uint8)
        pairs = {}
        for v2, v1 in sorted(set(zip(bg2[bg2 > 0].tolist(), p1[bg2 > 0].tolist()))):
            pairs[(v2, v1)] = len(pairs) + 1
        if len(pairs) > 127:
            raise SystemExit(f"scene {n}: {len(pairs)} blend pairs (127 at most)")
        for (v2, v1), k in pairs.items():
            comp[(bg2 == v2) & (p1 == v1)] = k
        out.append((x, comp, [None] + list(pairs)))
    return out


def blend_final(rom):
    """BG1's palette 1 at the effect $99's last step ($EC:7B2D's ninth)"""
    a = 0xEB0000 | c16(rom, 0xEC7B2D + 9 * 2)
    return [c16(rom, a + 2 * i) for i in range(16)]


def add555(a, b):
    return sum(min(31, (a >> s & 31) + (b >> s & 31)) << s for s in (0, 5, 10))


# ---------------------------------------------------------------- CPS-2 (game_assets.py calls cps_scenes)
SCENES = tuple(range(1, 14))                         # $05A4 & $FF: the intro's story (1, $1F00 = 1), the
                                                     # scenes after stages 1-3 ($1F00 = $20-$22), the
                                                     # last one (5, $23) and the ending's pages (6-13, $30)
CONGRATS = (4, 5, 6, 7)                              # the congratulations' pages ($B004-$B007: the script $EF:35AB)
SPRITE_WINDOW = (4,)                                 # scenes whose window 1 masks only the sprites (scene 4's
                                                     # $85: $212E = $10), their 8x8s also cut by its edges
BLEND_KEY = 0x1000000                                # a blend's pairs in blocks (no cart address: not unpacked)
SET0 = 0x7E2000                                      # the sprite set 0 ($EC:73CA): $ED:0000 at $7E:2000 (to
                                                     # $7E:FFFF), $ED:7294 after it at $7F:0000; sets 1 on: the game's
                                                     # graphics sets (the table $C1:0000), read from the cart
CRAWL_KEY = 0x7D0000                                 # the crawl font's 8x8s (a bank no block uses)
CRAWL_SPAN = 0x100                                   # the bytes of each of scene 0's strings the crawl shows (24 a
                                                     # line, ten lines: 240)
LOGO = 0xEBECC1                                      # step $40's picture (CAPCOM), unpacked to $7F:0000 ($EC:19AB)
FONT2 = 0xEDBA31                                     # the congratulations' and PRESENTED BY's BG3 font
CONT_SET = 0xECB800                                  # the continue's sprite set ($EC:99C6: unpacked to $7E:2000,
                                                     # set 0's place): its lying characters, PLAYER SELECT's portraits
CONT_KEY = 0x7C0000                                  # its 8x8s keyed $7C:xxxx (the same offsets in a bank no block
                                                     # uses: set 0's are at $7E:xxxx; scene.c maps the DMA sources)
CONT_PIC = 0xEF5107                                  # the continue's press (BG1, $EC:19AB)


class SetMem:
    """the sprite sets' memory: set 0 as the shell's unpacks leave it (its CPU-read bytes marked), the cart beyond"""
    def __init__(self, rom):
        self.rom = rom
        self.a, _ = ff3_unpack.unpack(rom, hirom.off(0xED0000))
        self.b, _ = ff3_unpack.unpack(rom, hirom.off(0xED7294))
        assert len(self.a) == 0xE000
        self.read = set()
        self.font, _ = ff3_unpack.unpack(rom, hirom.off(0xEF3A2A))

    def byte(self, addr, mark=True):
        if CRAWL_KEY <= addr < CRAWL_KEY + 0x8000:    # the crawl's font made 4 bpp ($EC:5ACD: $7F:4000 on)
            t, o = (addr - CRAWL_KEY) >> 5, (addr - CRAWL_KEY) & 31
            return self.font[16 * t + o] if o < 16 and 16 * t + o < len(self.font) else 0
        if 0x7E2000 <= addr < 0x7F0000:
            if mark:
                self.read.add(addr)
            return self.a[addr - 0x7E2000]
        if 0x7F0000 <= addr < 0x7F0000 + len(self.b):
            if mark:
                self.read.add(addr)
            return self.b[addr - 0x7F0000]
        return self.rom[hirom.off(addr)]

    def word(self, addr):
        return self.byte(addr) | self.byte(addr + 1) << 8

    def base(self, k):                                 # frame_set: the set's address ($0536 / $0538)
        if not k:
            return SET0
        y = (k - 1) * 6 + 3
        return self.rom[hirom.off(0xC10002 + y)] << 16 | c16(self.rom, 0xC10000 + y)

    def ptr(self, k, y):                               # set_ptr: the 24-bit offset at the set + y, from its start
        b = self.base(k)
        s = self.word(b + y) + (b & 0xFFFF)
        bank = (self.byte(b + y + 2) + (b >> 16) + (s >> 16)) & 0xFF
        return bank << 16 | (s & 0xFFFF)


class ContMem(SetMem):
    """the continue's sprite set as set 0 ($EC:B800 at $7E:2000; its CPU-read bytes marked); its 8x8s read back by
    their keys CONT_KEY + the same offset"""
    def __init__(self, rom):
        self.rom = rom
        self.a, _ = ff3_unpack.unpack(rom, hirom.off(CONT_SET))
        self.b = b""
        self.read = set()
        self.font = b""

    def byte(self, addr, mark=True):
        if CONT_KEY + 0x2000 <= addr < CONT_KEY + 0x10000:
            o = addr - CONT_KEY - 0x2000
            return self.a[o] if o < len(self.a) else 0
        if 0x7E2000 <= addr < 0x7F0000:
            if mark:
                self.read.add(addr)
            o = addr - 0x7E2000
            return self.a[o] if o < len(self.a) else 0
        return self.rom[hirom.off(addr)]


def cont_frames(rom):
    """the continue's frames and palettes (game/shell/shell_cont.c): the lying characters ($EC:9D75 words: palette
    << 8 | frame, $9D7F the second part, $9D84 the crush's), their breathing ($EC:A405's lists) and getting up
    ($EC:A925's), PLAYER SELECT's portraits ($EC:A433 palettes, $A438 frames); characters 1-4"""
    c8 = lambda a: rom[hirom.off(a)]
    frames, pals = set(), set()
    for k in range(1, 5):
        frames |= {c8(0xEC9D75 + 2 * k), c8(0xEC9D7F + k), c8(0xEC9D84 + 2 * k), c8(0xECA438 + k)}
        pals |= {c8(0xEC9D76 + 2 * k), c8(0xECA433 + k)}
        for t in (0xECA405, 0xECA925):
            p = 0xEC0000 | c16(rom, t + 2 * k)
            while c8(p) != 0xFF:
                frames.add(c8(p))
                p += 2
    return sorted(frames), sorted(pals)


def cont_screen(rom):
    """the continue's screen ($EC:99C6, keyed scene 0 at $25, the step its screen-on comes in): BG1 the press, picture
    $EF:5107 placed by $EC:19AB on the 64 x 32 map $5000 at (0, 12) (tiles from VRAM $0010, palettes at CGRAM $10);
    BG2 the wall, the cart's tiles $EB:D000 at VRAM $2000 and map $EB:D410 at $5C00 (32 x 28); CGRAM 0-31 $EB:EC81,
    $40-$4F $EB:DB10 (Mesen2's VRAM / CGRAM after the step: equal word for word)"""
    scr = Screen()
    for i in range(32):
        scr.cg[i] = c16(rom, 0xEBEC81 + 2 * i)
    for i in range(16):
        scr.cg[0x40 + i] = c16(rom, 0xEBDB10 + 2 * i)
    for i in range(0x200):
        scr.vram[0x2000 + i] = c16(rom, 0xEBD000 + 2 * i)
    for i in range(0x380):
        scr.vram[0x5C00 + i] = c16(rom, 0xEBD410 + 2 * i)
    scr.m20 = 0x5000
    d, _ = ff3_unpack.unpack(rom, hirom.off(CONT_PIC))
    scr.pics[-1] = bytes(d)
    scr.place(-1, 0, 0, 12)
    bg1 = scr.layer(0, base=0x5000, size="wide")
    t8 = B.tiles_8x8(scr.vbytes())                     # (BG2's tiles from VRAM $2000: tile numbers + $200 in t8)
    ents = np.array([(w & ~0x3FF) | ((w & 0x3FF) + 0x200) for w in scr.vram[0x5C00:0x6000]], dtype=np.uint16)
    bg2 = B.screen_image(t8, ents)
    return (0, 0x25, [bg1, bg2], list(scr.cg))


def entry_frames(rom, k, f):
    """the frames frame table entry f of set k shows ($EC:690D, its table at $ED:D247: 9-byte entries to $FFFF;
    a frame with handler 1 shows nothing)"""
    base = (c16(rom, 0xEC690D + k * 2) - 0xD247) & 0xFFFF
    e = (c16(rom, 0xEDD247 + ((f * 2 + base) & 0xFFFF)) + base) & 0xFFFF
    e += 4
    frames = []
    while c16(rom, 0xEDD247 + e) != 0xFFFF:
        h = rom[hirom.off(0xEDD24F + e)]
        if h > 1:
            raise SystemExit(f"an animation frame with handler {h}")
        if not h:
            frames.append(c16(rom, 0xEDD247 + e))
        e += 9
    return frames


def anim_frames(rom, raw):
    """the set, entry and frames an op $8F's animation shows"""
    k, f = raw[1], raw[2] | raw[3] << 8
    return k, f, entry_frames(rom, k, f)


def list_frames(rom, b, raw):
    """the set and frames an op $92's animation shows: its list of entries in the script (from the op's offset, to
    $FF; $05AC is 0 in every scene)"""
    k, at = raw[1], raw[2] | raw[3] << 8
    frames = []
    while b[at] != 0xFF:
        frames += entry_frames(rom, k, b[at])
        at += 1
    return k, frames


def frame_pieces(mem, f, k=0):
    """frame f of set k ($EC:74CD): its DMA pieces (tiles, source, VRAM tile) and its OAM records; marks the bytes
    the CPU reads (set 0's)"""
    b = mem.base(k)
    p = mem.ptr(k, f * 6 + 3)
    for i in range(3):
        mem.byte(b + f * 6 + 3 + i)
    y, pieces = 0, []
    while mem.byte(p + y) != 0xFF:
        n = mem.byte(p + y)
        o = mem.word(p + y + 1) + (b & 0xFFFF)
        bank = (mem.byte(p + y + 3) + (b >> 16) + (o >> 16)) & 0xFF
        pieces.append((n, bank << 16 | (o & 0xFFFF), mem.byte(p + y + 4)))
        y += 5
    q = p + y + 1
    recs = []
    while mem.byte(q) != 0xFF:
        recs.append([mem.byte(q + i) for i in range(6)])
        q += 6
    return pieces, recs


def obj_8x8(mem, src):
    """the SNES 4bpp 8x8 tile at src as CPS pens (pen 0 -> 15, pens 1-15 -> 0-14), 8 rows of 8"""
    d = bytes(mem.byte(src + i, False) for i in range(32))
    t = [[15] * 8 for _ in range(8)]
    for y in range(8):
        for x in range(8):
            v = sum(((d[2 * y + (k & 1) + (k >> 1) * 16] >> (7 - x)) & 1) << k for k in range(4))
            t[y][x] = v - 1 if v else 15
    return t


def wide_rows(rows):
    """rows of SNES pixels widened 3/2 across (the playfield's rule, bg_census.widen: CPS column x shows SNES
    column 2 x // 3: an even pixel 2 CPS pixels, an odd one 1)"""
    return [[r[x * 2 // 3] for x in range(len(r) * 3 // 2)] for r in rows]


def in_tile(rows):
    """rows (up to 16 x 16) at the top left of a 16x16 sprite tile, 15 around"""
    t = [[15] * 16 for _ in range(16)]
    for y, r in enumerate(rows):
        t[y][:len(r)] = r
    return t


def obj_tile(mem, src):
    """the SNES 8x8 at src widened (12 x 8) at the top left of a CPS 16x16 sprite tile"""
    return in_tile(wide_rows(obj_8x8(mem, src)))


def crawl_tile(mem, src):
    """a crawl letter: its top 8x8 (src) over its bottom one (16 tiles on), 1:1 (text: the ruling "text 1:1"), in one
    sprite tile"""
    return in_tile(obj_8x8(mem, src) + obj_8x8(mem, src + 16 * 32))


def ranges_of(marked, gap=16):
    """sorted addresses -> (start, length) runs, joined across gaps under gap bytes"""
    out = []
    for a in sorted(marked):
        if out and a - (out[-1][0] + out[-1][1]) < gap:
            out[-1][1] = a - out[-1][0] + 1
        else:
            out.append([a, 1])
    return out


def cps_scenes(rom):
    """Everything the CPS-2 build needs for the scenes (game/cps2/scene.c):
    blocks   per block the shell unpacks for the CPU: its source, size and the ranges of it the CPU reads (the
             script, the sprite set's lists, each picture's header / map / palette); tiles only DMA'd stay out
    objs     the sprite set's 8x8 tiles the frames send to VRAM, by source address (sorted), widened 3/2 (12 x 8) at
             a 16x16 sprite tile's top left
    e16/e32  the frames' OAM entries whole (16x16: four 8x8s, 32x32: sixteen) by their 8x8s' indices in objs (sorted),
             widened 3/2 (24 x 16, 48 x 32) as 16x16 sprite tiles: a 2 x 1 block / a 3 x 2 one
    screens  per scene and screen-on the BG1 / BG2 images and CGRAM (encoded by game_assets.py on scroll2 / 3)
    font     the shell's BG3 font ($EF:3A2A's first $1000 bytes, VRAM $7000), 256 tiles
    font2    the congratulations' and PRESENTED BY's BG3 font ($ED:BA31, VRAM $6800 / $4800), 256 tiles"""
    b = S.script(rom)
    mem = SetMem(rom)
    srcs, blocks, pics = set(), [], set()
    mem.byte(SET0), mem.byte(SET0 + 1), mem.byte(SET0 + 2)
    pal_ptr = mem.ptr(0, 0)

    def frames_of(k, f, frames):
        if not k and f is not None:                    # its palette ($EC:7412: set 0's palettes + f * 32)
            for i in range(32):
                mem.byte(pal_ptr + f * 32 + i)
        for fr in frames:
            pieces, recs = frame_pieces(mem, fr, k)
            for nt, src, v in pieces:
                srcs.update(src + 32 * i for i in range(nt))
                if cur[0] in SPRITE_WINDOW:
                    cut.update(src + 32 * i for i in range(nt))
            combos(pieces, recs)
    e16, e32 = set(), set()

    def combos(pieces, recs):                          # each OAM record's 8x8s by source (the frame's own pieces:
        vm = {}                                        # VRAM tile = piece + the slot's base, OAM tile = record +
        for nt, src, v in pieces:                      # the same base; the rows wrap within 16 tiles)
            for i in range(nt):
                vm[(v + i) & 0xFF] = src + 32 * i
        for r in recs:
            sz = 4 if r[1] & 2 else 2
            q = tuple(vm.get(((r[0] + 16 * dy) & 0xF0) | ((r[0] + dx) & 0x0F)) for dy in range(sz) for dx in range(sz))
            if None in q:
                continue
            if sz == 2:
                e16.add(q)
            else:
                e32.add(q)
    screens = []
    cut, cur = set(), [None]
    for blk, scenes in ((b, SCENES), (S.script(rom, S.CONGRATS), CONGRATS)):
        for n in scenes:
            cur[0] = n if blk is b else None
            for x, op, raw, name in S.scene_ops(blk, n):
                if op == 0x8F:
                    frames_of(*anim_frames(rom, raw))
                elif op == 0x92:
                    k, frames = list_frames(rom, blk, raw)
                    at = raw[2] | raw[3] << 8
                    while blk[at] != 0xFF:             # (each entry's palette: $065D = the entry)
                        frames_of(k, blk[at], [])
                        at += 1
                    frames_of(k, None, frames)
                elif op == 0x8C:
                    pics.add(raw[1] | raw[2] << 8)
            if blk is b:
                screens += [(n, x, layers, cg) for x, layers, cg in screen_ons(rom, n)]
    screens.append(logo_screen(rom))
    screens.append(logo_screen(rom, intro=True))
    screens.append(cont_screen(rom))
    # the continue's sprites (its own set at set 0's place): keyed CONT_KEY + the offset; the palettes' and the
    # frames' bytes the CPU reads marked
    cmem = ContMem(rom)
    cmem.byte(SET0), cmem.byte(SET0 + 1), cmem.byte(SET0 + 2)
    cpal = cmem.ptr(0, 0)
    cfr, cpals = cont_frames(rom)
    for p in cpals:
        for i in range(32):
            cmem.byte(cpal + p * 32 + i)
    for fr in cfr:
        pieces, recs = frame_pieces(cmem, fr, 0)
        keyed = [(nt, src - SET0 + CONT_KEY + 0x2000, v) for nt, src, v in pieces]
        for nt, src, v in keyed:
            srcs.update(src + 32 * i for i in range(nt))
        combos(keyed, recs)
    # the intro's crawl ($EC:5B4C): each letter of its text (the script's scene 0 strings) two 8x8s of the font made
    # 4 bpp at $7F:4000 ($EC:5ACD), the top one in VRAM a tile row over the bottom one: keyed CRAWL_KEY + the top's
    # offset there, one sprite tile holding both (crawl_tile; scene.c maps the crawl's DMA sources, the bottom's to
    # none: the sprite count halved)
    starts = [raw[4] | raw[5] << 8 for _x, op, raw, _n in S.scene_ops(b, 0) if op == 0x88]
    for c in set(v for v in b[min(starts):max(starts) + CRAWL_SPAN] if v):
        t = 32 * (c >> 4) + (c & 15)
        if any(mem.font[16 * t:16 * t + 16]) or any(mem.font[16 * (t + 16):16 * (t + 16) + 16]):
            srcs.add(CRAWL_KEY + 32 * t)
    # the blocks: the scripts whole; the set's two blocks by the bytes read; the pictures up to their tiles (the
    # logo too)
    for src in (0xEF2330, S.CONGRATS):
        script, _ = ff3_unpack.unpack(rom, hirom.off(src))
        blocks.append((src, len(script), [(0, bytes(script))]))
    for src, dst, data, m in ((0xED0000, 0x7E2000, mem.a, mem), (0xED7294, 0x7F0000, mem.b, mem),
                              (CONT_SET, 0x7E2000, cmem.a, cmem)):
        marked = [a - dst for a in m.read if dst <= a < dst + len(data)]
        blocks.append((src, len(data), [(o, bytes(data[o:o + ln])) for o, ln in ranges_of(marked)]))
    for src in [picture_src(rom, n) for n in sorted(pics)] + [LOGO, CONT_PIC]:
        d, _ = ff3_unpack.unpack(rom, hirom.off(src))
        to = d[9] | d[10] << 8
        if to < max(d[5] | d[6] << 8, d[7] | d[8] << 8):
            raise SystemExit(f"picture {src:06x}: its tiles are not last")
        blocks.append((src, len(d), [(0, bytes(d[:to]))]))
    # the blends (op $99): per screen a variant (scene | $80, the same $81) with BG1 off and BG2 the composite of
    # pairs, its CGRAM each pair's colour at the last step (for the packing); the pairs as a block keyed
    # BLEND_KEY | scene << 16 | the $81's offset (2 bytes a pair from 1: BG2's CGRAM index, BG1's)
    fin = blend_final(rom)
    for n in SCENES:
        for x, comp, pairs in blend_screens(rom, n):
            cg = [s_ for s_ in [sc for sc in screens if sc[0] == n and sc[1] == x][0][3]]
            fake = [0] * 256
            for k in range(1, len(pairs)):
                v2, v1 = pairs[k]
                fake[k] = add555(cg[v2], fin[v1 - 16] if 16 <= v1 < 32 else cg[v1] if v1 else 0)
            screens.append((n | 0x80, x, [np.zeros_like(comp), comp], fake))
            blocks.append((BLEND_KEY | n << 16 | x, 2 * len(pairs),
                           [(2, bytes(v for pr in pairs[1:] for v in pr))]))
    # the cart's palettes the shell sends from bank $EB (not in the program's banks): scene 4's cycle ($EC:1107:
    # $EB:F318-$F397, sprites' palette 7), op $99's steps ($EC:7B2D: ten of $20 bytes), the effect $9A's ($EC:7BB4:
    # steps 1-8), PRESENTED BY's palettes ($EB:EC81, $40 bytes)
    eb = [(0xF318, 0x80)] + [(c16(rom, 0xEC7B2D + 2 * k), 0x20) for k in range(10)]
    eb += [(c16(rom, 0xEC7BB4 + 2 * k), 0x20) for k in range(1, 9)] + [(0xEC81, 0x40)]
    eb += [(0xDB10, 0x20)]                             # (the continue's wall: CGRAM $40-$4F)
    marked = set(a for o, ln in eb for a in range(o, o + ln))
    blocks.append((0xEB0000, 0xFFFF, [(o, bytes(rom[hirom.off(0xEB0000 | o):hirom.off(0xEB0000 | o) + ln]))
                                      for o, ln in ranges_of(marked)]))
    # the intro crawl's palette cycle ($EC:543A: $EE:F79F + the table $EC:552E, $20 bytes each; bank $EE past its
    # first page is not in the program's)
    blocks.append((0xEE0000, 0xFFFF, [(0xF79F, bytes(rom[hirom.off(0xEEF79F):hirom.off(0xEEF79F) + 0x100]))]))
    objs = sorted(srcs)
    def mem_of(a):                                     # (the continue's keys read from its set)
        return cmem if CONT_KEY <= a < CONT_KEY + 0x10000 else mem
    obj_tiles = [crawl_tile(mem, a) if CRAWL_KEY <= a < CRAWL_KEY + 0x8000 else obj_tile(mem_of(a), a) for a in objs]
    # the OAM entries whole: a 16x16 entry's four 8x8s as one 16x16 sprite tile, a 32x32's sixteen as a 2 x 2 block
    # of them (scene.c draws one sprite an entry when its tiles are one of these; keys by the 8x8s' indices in objs)
    ix = {a: i for i, a in enumerate(objs)}
    e16 = sorted(tuple(ix[a] for a in q) for q in e16)
    e32 = sorted(tuple(ix[a] for a in q) for q in e32)

    def whole(q, w):                                   # the entry's w x w 8x8s widened (24 x 16 / 48 x 32) cut in
        rows = [[15] * (8 * w) for _ in range(8 * w)]  # 16x16 sprite tiles, row by row (2 x 1 / 3 x 2)
        for dy in range(w):
            for dx in range(w):
                o = obj_8x8(mem_of(objs[q[dy * w + dx]]), objs[q[dy * w + dx]])
                for y in range(8):
                    rows[8 * dy + y][8 * dx:8 * dx + 8] = o[y]
        rows = wide_rows(rows)
        return [in_tile([r[x:x + 16] for r in rows[y:y + 16]]) for y in range(0, len(rows), 16)
                for x in range(0, len(rows[0]), 16)]
    e16_tiles = [whole(q, 2) for q in e16]
    e32_tiles = [whole(q, 4) for q in e32]
    font, _ = ff3_unpack.unpack(rom, hirom.off(0xEF3A2A))
    font_tiles = []
    for t in range(256):
        bb = font[t * 16:t * 16 + 16]
        font_tiles.append([[((bb[2 * y] >> (7 - x) & 1) | (bb[2 * y + 1] >> (7 - x) & 1) << 1) or 15
                            for x in range(8)] for y in range(8)])
    font2, _ = ff3_unpack.unpack(rom, hirom.off(FONT2))
    font2_tiles = []
    for t in range(256):
        bb = font2[t * 16:t * 16 + 16]
        font2_tiles.append([[((bb[2 * y] >> (7 - x) & 1) | (bb[2 * y + 1] >> (7 - x) & 1) << 1) or 15
                             for x in range(8)] for y in range(8)])
    # the continue's clothes for a second and a third copy's colours (player_cloth.py): by the 8x8's index in objs
    ctiles, cpals2 = player_cloth.cont_cloth(rom, ContMem(rom))
    cloth = {ix[a - SET0 + CONT_KEY + 0x2000]: in_tile(wide_rows(t)) for a, t in ctiles.items()}
    return {"cloth": cloth, "cloth_pals": cpals2, "blocks": blocks, "objs": objs, "cut": sorted(ix[a] for a in cut), "obj_tiles": obj_tiles,
            "screens": screens, "font": font_tiles,
            "font2": font2_tiles, "e16": e16, "e16_tiles": e16_tiles, "e32": e32, "e32_tiles": e32_tiles}


def logo_screen(rom, intro=False):
    """step $40's screen (PRESENTED BY CAPCOM, $EC:3767): the logo $EB:ECC1 placed by $EC:19AB on BG1 (map $5000,
    32 x 32) at (10, 15), its palette at CGRAM $10 over $EB:EC81's 32 colours; keyed scene 0 at 0 (its screen-on
    comes with $05A4 and $05AA cleared)"""
    scr = Screen()
    scr.m20 = 0x5000
    if intro:                                          # the intro's CAPCOM (step 0, $EC:1CBC): at (10, 12), its
        scr.c24, scr.p28 = 0, 0                        # palette at CGRAM 0 (palette 0); keyed scene 0 at 1
    else:
        for i in range(32):
            scr.cg[i] = c16(rom, 0xEBEC81 + 2 * i)
    d, _ = ff3_unpack.unpack(rom, hirom.off(LOGO))
    scr.pics[-1] = bytes(d)
    scr.place(-1, 0, 0x0A, 0x0C if intro else 0x0F, ybig=0x800)
    bg1 = scr.layer(0, base=0x5000, size="one")
    return (0, 1 if intro else 0, [bg1, np.zeros_like(bg1)], list(scr.cg))


def main(cart, out, scenes):
    from PIL import Image
    rom = hirom.load(cart)
    os.makedirs(out, exist_ok=True)
    for n in scenes:
        for k, (x, layers, cg) in enumerate(scene_screens(rom, n)):
            pal = np.array([[(w & 31) * 8, (w >> 5 & 31) * 8, (w >> 10 & 31) * 8] for w in cg], dtype=np.uint8)
            img = np.zeros((max(lay.shape[0] for lay in layers), max(lay.shape[1] for lay in layers), 3), dtype=np.uint8)
            for lay in (layers[1], layers[0]):         # BG2 under BG1 (each at the top left)
                m = np.zeros(img.shape[:2], dtype=bool)
                m[:lay.shape[0], :lay.shape[1]] = lay > 0
                img[m] = pal[lay[lay > 0]]
            Image.fromarray(img).save(os.path.join(out, f"scene{n}_{k:02d}_{x:04x}.png"))
            print(f"scene {n} screen {k} at {x:04x}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2], [int(a, 0) for a in sys.argv[3:]] or [2])
