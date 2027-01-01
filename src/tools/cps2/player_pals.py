"""The players' colours for duplicates: each character in three sets, from the cart (build time; out/, never committed).

Two or three players may be on one character (the clothing changes, the hair never does): the first copy is
drawn in the SNES's own colours, each later one in a set of its own (game/cps2/main.c `sprite_palettes`, the copy's
variant by `dup_variants`). FF2AE's design (ff2-arcade-cps1 tools/convert/build_palettes3.py: player_pal[character]
[variant], the costume pens recoloured by hue, the checks against the enemies' hues, the comparison picture), with
FF3's differences:

  - FF3 has no second-player colours: the character init ($C0:1DF4, game/engine/spawn.c chr_init) takes a palette
    variant only for ids $05-$13 (the thugs, $C0:206C by +01 bits 6-7); a player (ids 1-4: Guy, Haggar, Lucia, Dean)
    always gets its set's one palette (the set table $C1:0000: the graphics base +3, the palette at base + [base]),
    and no other 32 bytes of the cart hold one of them with its clothes changed (searched: at most 5 of the 15 colours
    alike anywhere). So variants 1 and 2 are both made here; variant 0 is the cart's.
  - FF2's costume pens came from comparing its two sets; FF3's are listed (COSTUME, SNES pens 1-15), read off every
    frame of each character's set (each pen shown alone over all frames): pens that draw clothing and nothing of the
    hair or the skin. Pens shared with the hair, the skin or the outlines stay as the SNES has them. Two exceptions,
    the eyes: Lucia's blue eyes are drawn in her clothes' blue ramp (8-12) and Dean's pupil and a line of his jaw in
    his trousers' 11 and 12 (1-3 pixels a frame); no pen draws only their clothes, so those pixels take the set's
    colour (Lucia's eyes red or green, Dean's pupil a dark tint).
  - The looks: red, blue or green (plain, nothing neon): the
    costume's pens turned so their mean hue, weighted by saturation, is the look's, each keeping its offset and its
    lightness times the look's factor, its saturation held to the look's most; a grey pen (Dean's clothes) takes the
    look's saturation for greys. The first copy has the SNES's own colour (Guy red, Haggar green, Lucia blue, Dean
    grey), the later ones: Guy blue, green; Haggar blue, red; Lucia red, green; Dean red, blue.

  Guy     costume 6-10 (the gi: red)                  skin 1-4, 5 its shadow / the hair's edge, hair 15 (and the belt),
                                                      the shoes and wraps 11-14 kept
  Haggar  costume 11-14 (trousers, strap, gloves,     skin 1-7 (the hair 6-8), the kneepads and boots 9-10, 15 kept
          the boots' bands: green)
  Lucia   costume 8-12 (top, shorts, shoes: blue;     skin 1-4, 5 the outlines, the hair 6, 7, 13, 14, the jacket 15
          her kick's arc is drawn in 8 / 9 and 1,      kept
          so it takes the set's colour too; so do
          her eyes)
  Dean    costume 8, 9, 11, 12 (the vest's and the     the hair 1, skin 2-6, 7 (the vest's highlight is also the
          trousers' greys; 11 / 12 also his pupil      white of an eye), 10 (the shoes' edge, the wristbands), 13-14
          and a jaw line)                              (the trousers' darkest, also the headband and the face's
                                                       lines) kept

The checks (the build stops if one fails): each pen outside COSTUME is the cart's in every set; each look is at least
60 degrees from its character's own costume hue and from the other look; the later sets differ from the first and from
each other in the colours the CPS-2 shows (4 bits a channel: main.c pal_word). The nearest hues of the thugs (ids
$05-$13, every variant) and the bosses ($14-$2D) are listed, not checked: thugs wear red, blue and green too, and the
three colours stand.

usage: python3 -I player_pals.py <cart> <out dir>   (the comparison picture: <out dir>/palettes.png; the build calls
add() from game_assets.py: player_pal[4][3][16] in assets.h / .c)
"""
import colorsys
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
for d in ("../rom", "../census", "."):
    sys.path.insert(0, os.path.join(HERE, d))
import hirom  # noqa: E402

NAMES = {1: "Guy", 2: "Haggar", 3: "Lucia", 4: "Dean"}
COSTUME = {1: (6, 7, 8, 9, 10), 2: (11, 12, 13, 14), 3: (8, 9, 10, 11, 12), 4: (8, 9, 11, 12)}
# the looks of variants 1 and 2 per character (red, blue and green, plain): (hue, the most saturation, lightness factor for coloured pens, saturation and lightness factor for grey
# ones, name); each character's own colour is one of the three (Dean's grey none), its copies take others
RED = (0, 0.80, 1.06, 0.72, 1.35, "red")
BLUE = (220, 0.68, 0.92, 0.55, 1.30, "blue")
GREEN = (128, 0.62, 0.74, 0.50, 1.10, "green")
LOOKS = {1: (BLUE, GREEN), 2: (BLUE, RED), 3: (RED, GREEN), 4: (RED, BLUE)}
ENEMY_IDS = tuple(range(0x05, 0x14))                # (the thugs)
BOSS_IDS = tuple(range(0x14, 0x2E))


def c8(rom, a):
    return rom[hirom.off(a)]


def c16(rom, a):
    return c8(rom, a) | c8(rom, a + 1) << 8


def c24(rom, a):
    return c16(rom, a) | c8(rom, a + 2) << 16


def set_palette(rom, id, y=0):
    """the 16 words the character init ($C0:1DF4) loads for set id (its variant offset y)"""
    g = c24(rom, 0xC10003 + (id - 1) * 6)
    p = (g + c24(rom, g) + y) & 0xFFFFFF
    return [c16(rom, p + 2 * k) for k in range(16)], g, p


def hsv(w):
    return colorsys.rgb_to_hsv((w & 31) / 31, (w >> 5 & 31) / 31, (w >> 10 & 31) / 31)


def word(h, s, v):
    r, g, b = colorsys.hsv_to_rgb(h % 1.0, max(0.0, min(1.0, s)), max(0.0, min(1.0, v)))
    return round(r * 31) | round(g * 31) << 5 | round(b * 31) << 10


def cps(w):
    """the colour the CPS-2 shows for a SNES word (main.c pal_word: each channel's top four bits)"""
    return tuple(((w >> s & 31) >> 1) * 17 for s in (0, 5, 10))


def hue_dist(a, b):
    d = abs(a - b) % 1.0
    return min(d, 1 - d)


def mean_hue(p, pens):
    x = y = 0.0
    for i in pens:
        h, s, _ = hsv(p[i])
        x += s * math.cos(2 * math.pi * h)
        y += s * math.sin(2 * math.pi * h)
    return (math.atan2(y, x) / (2 * math.pi)) % 1.0


def recolour(p, pens, look):
    """p with pens turned to the look: a coloured pen keeps its offset from the costume's mean hue"""
    hue, smax, kv, grey_s, grey_v, _ = look
    m0 = mean_hue(p, pens)
    out = list(p)
    for i in pens:
        h0, s0, v0 = hsv(p[i])
        if s0 > 0.3:
            d = (h0 - m0 + 0.5) % 1.0 - 0.5
            out[i] = word(hue / 360 + d, min(s0, smax), v0 * kv)
        else:
            out[i] = word(hue / 360, grey_s, v0 * grey_v)
    return out


def enemy_hues(rom, ids=ENEMY_IDS):
    out = []
    reg = 8 if c8(rom, 0xC0FFD9) else 0
    for id in ids:
        g = c24(rom, 0xC10003 + (id - 1) * 6)
        if not 0xCE <= g >> 16 <= 0xEF:
            continue
        ys = sorted({c16(rom, 0xC0206C + (id - 5) * 16 + reg + 2 * b) for b in range(4)}) if id < 0x14 else [0]
        for y in ys:
            for w in set_palette(rom, id, y)[0][1:]:
                h, s, v = hsv(w)
                if s > 0.35 and v > 0.25 and not 0 < h * 360 < 50:
                    out.append((h, id))
    return out


def palettes(rom, log=print):
    """{id: [variant 0, 1, 2]} (16 SNES words each, pen 0 as the cart's); the checks"""
    enemy = enemy_hues(rom)
    boss = enemy_hues(rom, BOSS_IDS)
    pals = {}
    for id in NAMES:
        base = set_palette(rom, id)[0]
        pens = COSTUME[id]
        own = mean_hue(base, pens)
        vs = [base] + [recolour(base, pens, lk) for lk in LOOKS[id]]
        for v, p in enumerate(vs[1:], 1):
            for k in range(1, 16):
                if k not in pens and p[k] != base[k]:
                    raise SystemExit(f"{NAMES[id]} set {v}: pen {k} (not a costume pen) changed")
            if all(cps(p[k]) == cps(base[k]) for k in pens):
                raise SystemExit(f"{NAMES[id]} set {v}: the same as the first on the CPS-2")
        if all(cps(vs[1][k]) == cps(vs[2][k]) for k in pens):
            raise SystemExit(f"{NAMES[id]}: sets 1 and 2 the same on the CPS-2")
        grey = all(hsv(base[k])[1] <= 0.3 for k in pens)
        desc = []
        for v, lk in enumerate(LOOKS[id], 1):
            h = lk[0] / 360
            d_own = hue_dist(h, own) * 360
            d_oth = min(hue_dist(h, o[0] / 360) * 360 for o in LOOKS[id] if o is not lk)
            near = min(enemy, key=lambda e: hue_dist(h, e[0]))
            nb = min(boss, key=lambda e: hue_dist(h, e[0]))
            desc.append(f"set {v} {lk[5]} ({'grey costume' if grey else f'{d_own:.0f} from its own'}, "
                        f"{d_oth:.0f} from the other; nearest thug hue {near[0] * 360:.0f}, set ${near[1]:02X}; "
                        f"nearest boss hue {nb[0] * 360:.0f}, set ${nb[1]:02X})")
            if (not grey and d_own < 60) or d_oth < 60:
                raise SystemExit(f"{NAMES[id]} set {v}: too close to another set")
        log(f"{NAMES[id]}: costume pens {list(pens)} (hue {own * 360:.0f}{', greys' if grey else ''}); " + "; ".join(desc))
        pals[id] = vs
    return pals


def add(rom, log=print):
    """(assets.h lines, assets.c lines): player_pal[character - 1][variant][16], SNES words"""
    pals = palettes(rom, log)
    H = ["/* the players' three sets of colours (tools/cps2/player_pals.py): [character - 1][variant][pen], SNES BGR555 "
         "words as the character init loads them (variant 0 the cart's; 1, 2 the clothing recoloured) */",
         "extern const uint16_t player_pal[4][3][16];"]
    C = ["const uint16_t player_pal[4][3][16] = {" + ",".join(
        "{" + ",".join("{" + ",".join(f"0x{w:04x}" for w in p) + "}" for p in pals[id]) + "}" for id in NAMES) + "};"]
    return H, C


def picture(rom, pals, path):
    """every character in every set (two frames each), the stage enemies' sets below for the hues around them"""
    from PIL import Image, ImageDraw
    import ff3_sprites as F
    import game_sprites as GS
    W, H = 100, 104
    img = Image.new("RGB", (W * 6 + 70, H * 4 + 3 * 70 + 30), (36, 36, 52))
    d = ImageDraw.Draw(img)
    for v in range(3):
        d.text((70 + v * 2 * W + 4, 4), ("set 0 (the SNES's)", "set 1 (a second copy)", "set 2 (a third copy)")[v],
               fill=(255, 255, 0))
    for r, id in enumerate(NAMES):
        g = c24(rom, 0xC10003 + (id - 1) * 6)
        fr = GS.frame_table(rom, g)
        pxs = [F.frame_pixels(rom, fr[j][0], g) for j in (0, 40)]
        d.text((4, 20 + r * H + H // 2), NAMES[id], fill=(255, 255, 255))
        for v in range(3):
            for n, px in enumerate(pxs):
                x0, y0 = 70 + (v * 2 + n) * W, 20 + r * H
                for (x, y), c in px.items():
                    X, Y = x0 + W // 2 + x, y0 + H - 6 + y
                    if x0 <= X < x0 + W and y0 <= Y < y0 + H and c:
                        img.putpixel((X, Y), cps(pals[id][v][c]))
    # the thugs (ids $05-$13, each variant), small
    y0 = 20 + 4 * H + 4
    d.text((4, y0 + 4), "enemies", fill=(255, 255, 255))
    reg = 8 if c8(rom, 0xC0FFD9) else 0
    x = 70
    for id in range(0x05, 0x14):
        g = c24(rom, 0xC10003 + (id - 1) * 6)
        if not 0xCE <= g >> 16 <= 0xEF:
            continue
        fr = GS.frame_table(rom, g)
        if not fr:
            continue
        try:
            px = F.frame_pixels(rom, fr[0][0], g)
        except Exception:
            continue
        for y in sorted({c16(rom, 0xC0206C + (id - 5) * 16 + reg + 2 * b) for b in range(4)}):
            pal = set_palette(rom, id, y)[0]
            sm = {}
            for (px_, py_), c in px.items():
                sm[(px_ // 2, py_ // 2)] = c
            for (px_, py_), c in sm.items():
                X, Y = x + 20 + px_, y0 + 64 + py_
                if x <= X < x + 40 and y0 <= Y < y0 + 68 and Y < img.height and c:
                    img.putpixel((X, Y), cps(pal[c]))
            x += 40
            if x + 40 > img.width:
                x, y0 = 70, y0 + 70
    img.resize((img.width * 2, img.height * 2), Image.NEAREST).save(path)


def main():
    cart, out = sys.argv[1:3]
    rom = hirom.load(cart)
    pals = palettes(rom)
    os.makedirs(out, exist_ok=True)
    picture(rom, pals, os.path.join(out, "palettes.png"))


if __name__ == "__main__":
    main()
