"""The CPS-2 game's assets from the cart (build time; output in out/, never committed).

  gfx.bin      the graphics ROM image: sprite tiles from code 0 (game_sprites.py), the 8 MB scroll window at $800000:
               a blank code 0 for each layer, scroll1 (8x8) = our font, scroll2 (16x16) = BG1, scroll3 (32x32) = BG2
  assets.h/.c  the sprite frame tables, the stage 1 areas' BG tables (below), the font
  (banks.bin   the cart data the program reads at run time, and bank_base[]: tools/cps2/cart_parts.py)

The BGs as the SNES has them: four 32x32 VRAM map slots, BG1 at $4000 / $4400 (slots 0, 1: scroll2) and BG2 at
$4800 / $4C00 (slots 2, 3: scroll3), 64 x 32 entries a layer, so the world's screen j shows slot j mod 2 of its
layer. An area's load script (after the stage's common one, $C3:4000) fills VRAM; then its sequence script (the
stage table's $0DB0 pointer, game/engine/seq.c) copies into it as the camera goes on: op 08 a map block piece
(main loop mode 7, $C0:2670), op 09 a zero fill (mode 6, $C0:263B), op 0A a queued copy (tiles, $C0:26C6). The
sequence is linear in stage 1, so the copies are replayed here in order: state 0 = after the load, state k = after
the k-th copy. Each state's slots are rendered from the cart (tile graphics of that state), widened 3/2 (a SNES
screen = 24 scroll2 columns of 16 px, 12 scroll3 columns of 32 px) and cut into CPS tiles; the program
(game/cps2/main.c) steps the state when the engine reports a finished copy (game/engine/frame.c bg_copy_done).
Palettes stay the SNES's, built at run time from the engine's BG palette buffer ($1800, 8 lines of 16): CPS
palettes 0-7 of a layer are SNES lines 0-7 (SNES pens 1-15 -> CPS pens 0-14, pen 0 -> 15 transparent); a widened
tile that straddles SNES tiles of different lines gets a merged palette (8-31) given as a recipe: for each CPS pen
the (SNES line, pen) it shows.
usage: python3 -I game_assets.py <cart> <out dir>
"""
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
for d in ("../rom", "../census", "."):
    sys.path.insert(0, os.path.join(HERE, d))
import hirom  # noqa: E402
import cps_gfx as G  # noqa: E402
import game_sprites  # noqa: E402
import scene_assets  # noqa: E402
import crawl_assets  # noqa: E402
import arcade_assets  # noqa: E402
import player_pals  # noqa: E402
import ff3_scripts  # noqa: E402
import ff3_unpack  # noqa: E402
import bg_census as B  # noqa: E402
import cart_parts  # noqa: E402

BANKS = cart_parts.WHOLE                             # the banks linked whole (the parts: cart_parts.PARTS)
# every area with a map ($C3:4003, 16 bytes an area: 1-$2B and $30-$35; $2C-$2F empty, past $35 other data)
AREAS = tuple(range(1, 0x2C)) + tuple(range(0x30, 0x36))
BG_AREAS = 0x35                                      # bg_areas[] by area - 1 (empty entries: area 1's tables)
# the sequence ops' lengths (game/engine/seq.c); $17 jumps either way (bytes 2-4 / 6-8), $21 maybe (bytes 4-6)
SEQ_LEN = {0x00: 3, 0x02: 4, 0x04: 2, 0x05: 3, 0x06: 2, 0x07: 3, 0x08: 7, 0x09: 5, 0x0A: 8, 0x0B: 6, 0x0C: 3,
           0x0D: 4, 0x0E: 4, 0x0F: 2, 0x10: 2, 0x11: 2, 0x12: 2, 0x13: 10, 0x14: 4, 0x15: 2, 0x16: 3, 0x18: 4,
           0x19: 2, 0x1A: 1, 0x1E: 7, 0x1F: 4, 0x20: 4, 0x21: 7}
LAYERS = ((16, (0, 1)), (32, (2, 3)))                # (CPS tile size, VRAM slots): scroll2 = BG1, scroll3 = BG2


def c8(rom, a):
    return rom[hirom.off(a)]


def c16(rom, a):
    return c8(rom, a) | c8(rom, a + 1) << 8


def c24(rom, a):
    return c16(rom, a) | c8(rom, a + 2) << 16


def replay(rom, scripts):
    """The load scripts' effect on VRAM, work RAM ($7E-$7F) and CGRAM (as tools/census/render_area.py)."""
    vram = bytearray(0x10000); wram = bytearray(0x20000); cg = [0] * 256
    for script in scripts:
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


def area_sequence(rom, area, cg):
    """The area's sequence script walked down every path (ops $17 / $21 branch): a tree of copy states. Node 0 is
    the state after the load; each copy (kind, VRAM word, source (work RAM offset) or None, bytes, the VRAM word the
    engine reports when the copy is done) makes a child of the node it is met in. Returns (nodes: [(parent, copy)],
    the BG palette states (CGRAM lines 0-7 after the load, then after each op 0B: words from the cart into the
    buffer $1800 + (operand * 2 & $FF)), per node the palette states it is shown under)."""
    e = 0xC34003 + (area - 1) * 16
    nodes, pals, shown = [(None, None)], [list(cg[:128])], [{0}]
    todo, seen = [(c24(rom, e + 9), 0, 0)], set()
    while todo:
        p, node, pal = todo.pop()
        while (p, node, pal) not in seen:
            seen.add((p, node, pal))
            op = c8(rom, p)
            if op == 0x00:
                break
            if op == 0x17:                             # wait for the trigger or the wave: either jump ($FF: not that one)
                for cond, at in ((1, 2), (5, 6)):
                    if c8(rom, p + cond) != 0xFF:
                        todo.append((c24(rom, p + at), node, pal))
                break
            if op == 0x21:                             # a work RAM bit set: the jump; else on
                todo.append((c24(rom, p + 4), node, pal))
            elif op not in SEQ_LEN:
                raise SystemExit(f"area {area}: sequence op {op:02x} at {p:06x} has no known length")
            copy = None
            if op == 0x08:
                d, src, n = c16(rom, p + 1), c16(rom, p + 3) + 0x8000, c16(rom, p + 5)
                copy = (7, d, src & 0xFFFF, n, (d + n // 2) & 0xFFFF)
            elif op == 0x09:
                d, n = c16(rom, p + 1), c16(rom, p + 3)
                copy = (6, d, None, n, d)
            elif op == 0x0A:
                src = c8(rom, p + 1) | c8(rom, p + 2) << 8 | c8(rom, p + 3) << 16
                d, n = c16(rom, p + 4), c16(rom, p + 6)
                last = n - 0x200 * ((n - 1) // 0x200)
                copy = (8, d, ((src >> 16) - 0x7E) * 0x10000 + (src & 0xFFFF), n, (d + (n - last) // 2) & 0xFFFF)
            elif op == 0x0B:
                src, x, n = c24(rom, p + 1), (c8(rom, p + 4) * 2) & 0xFF, c8(rom, p + 5)
                cur = list(pals[pal]) + [0] * 128
                y = 0
                while True:
                    cur[(x + y) // 2] = c16(rom, src + y)
                    y += 2
                    if y >= n:
                        break
                pals.append(cur[:128])
                pal = len(pals) - 1
                shown[node].add(pal)
            if copy:
                nodes.append((node, copy))
                shown.append({pal})
                node = len(nodes) - 1
            p += SEQ_LEN[op]
    return nodes, pals, shown


def slot_image(vram, t8, slot):
    """256 x 384 widened: SNES (line << 4 | pen), 0 transparent; bit 7: the pixel's tile has the priority bit (in front
    of priority-2 sprites, FF3's characters in most areas)"""
    ents = np.frombuffer(bytes(vram[0x8000 + slot * 0x800:0x8000 + (slot + 1) * 0x800]), dtype="<u2")
    img = B.screen_image(t8, ents)
    pri = np.zeros((256, 256), dtype=np.uint8)
    for i, e in enumerate(ents):
        if e & 0x2000:
            pri[i // 32 * 8:i // 32 * 8 + 8, i % 32 * 8:i % 32 * 8 + 8] = 0x80
    return B.widen(np.where(img > 0, img | pri, 0).astype(np.uint8))


def scenery_patches(rom, area):
    """The area's breakable scenery's BG patches (the table [header + 63], $0FAF: game/engine/scenery.c): per entry
    (VRAM word, its data's pointer) as $C0:BE9C writes it: the data's width w and height h, then h rows of w map
    words from the VRAM word on (a row's next word past the map's 32 columns goes to the other 32x32 map, as the
    SNES's address there; the rows 32 words apart). Entries outside the BG maps ($4000-$4FFF) are none."""
    t = c24(rom, c24(rom, 0xC34003 + (area - 1) * 16) + 63)
    if not t:
        return []
    out, y = [], 3
    for _ in range(8):
        v = c16(rom, t + y)
        if v & 0x8000:
            break
        ptr = c16(rom, t + y + 2) | c8(rom, t + y + 4) << 16
        if 0x4000 <= v < 0x5000 and 0xC0 <= ptr >> 16 <= 0xFF:
            out.append((v, ptr))
        y += 8
    return out


def anim_patches(rom, area):
    """The area's BG animation's patches (the table [header + 60], $0FAC: game/engine/scenery.c bg_anim_task): up to
    four entries of 6 bytes (+3 a script: records of a time word, a VRAM word, a data pointer, 7 bytes; time 0 a jump
    to the pointer after it, pointer 0 the end); per entry its script's (VRAM word, data pointer)s, each once, in
    order. Returns [(VRAM word, data pointer, entry)]; the data are as the scenery's (apply_patch)."""
    t = c24(rom, c24(rom, 0xC34003 + (area - 1) * 16) + 60)
    out = []
    for n in range(4 if t else 0):
        if c16(rom, t + 6 * n) & 0x8000:
            break
        p, seen = c24(rom, t + 6 * n + 3), set()
        while p and p not in seen:
            seen.add(p)
            if not c16(rom, p):
                p = c24(rom, p + 2)
                continue
            v, ptr = c16(rom, p + 2), c24(rom, p + 4)
            if not 0x4000 <= v < 0x5000:
                raise SystemExit(f"area {area}: an animated patch outside the BG maps ({v:04x})")
            if (v, ptr) not in [(a, b) for a, b, _ in out]:
                out.append((v, ptr, n))
            p += 7
    return out


def patch_words(rom, v, ptr):
    """The VRAM words apply_patch writes, in its order"""
    w, h = c8(rom, ptr), c8(rom, ptr + 1)
    out = []
    for _ in range(h):
        a = row = v
        for _ in range(w):
            out.append(a)
            a += 1
            if not a & 0x1F:
                a = ((a + 0x3E0) & 0x7FF) | (a & 0xF800)
        v = row + 0x20
    return out


def apply_patch(rom, vram, v, ptr):
    p = ptr + 2
    for a in patch_words(rom, v, ptr):
        vram[a * 2:a * 2 + 2] = bytes((c8(rom, p), c8(rom, p + 1)))
        p += 2


def area_patches(rom, area):
    """Every BG patch the area's tasks send through $0FA7, numbered as main.c bg_patch_take knows them: the
    scenery's first (each its own group: once broken it stays, cumulative), then the animation's by group (the frames
    on the same cells: VRAM word, width, height; one shown at a time), each group's numbers consecutive.
    Returns [(VRAM word, data pointer, the group's first number, the group's size, animated)]"""
    out = [(v, ptr, n, 1, 0) for n, (v, ptr) in enumerate(scenery_patches(rom, area))]
    groups = {}
    for v, ptr, _ in anim_patches(rom, area):
        groups.setdefault((v, c8(rom, ptr), c8(rom, ptr + 1)), []).append(ptr)
    for (v, _, _), ptrs in groups.items():
        g0 = len(out)
        out += [(v, ptr, g0, len(ptrs), 1) for ptr in ptrs]
    if len(out) > 32:
        raise SystemExit(f"area {area}: {len(out)} BG patches (main.c keeps 32 bits a slot)")
    return out


def bg_area(rom, area):
    """[layer] -> (slot images (list of 2-D arrays), per node the image index of each of the layer's slots,
    per image the palette states it is shown under), the nodes (area_sequence), the palette states, and the
    BG patches' records (area_patches: the scenery's and the animation's): [(VRAM word, data pointer, layer, slot
    0 / 1, the base image, the patched image)] (the patched images after the layer's own: encoded with them for the
    palettes, kept as cell overlays, and their front pieces where they differ from the base's)"""
    e = 0xC34003 + (area - 1) * 16
    vram0, wram, cg = replay(rom, [c24(rom, 0xC34000), c24(rom, e + 3)])
    nodes, pals, shown = area_sequence(rom, area, cg)
    layers = [([], [], {}, []) for _ in LAYERS]
    vrams = []
    for k, (parent, copy) in enumerate(nodes):
        vram = bytearray(vram0) if parent is None else bytearray(vrams[parent])
        if copy:
            kind, d, src, n, _ = copy
            vram[d * 2:d * 2 + n] = bytes(n) if src is None else wram[src:src + n]
        vrams.append(vram)
        t8 = B.tiles_8x8(vram)
        for (_, slots), (imgs, states, seen, rel) in zip(LAYERS, layers):
            ids = []
            for sl in slots:
                img = slot_image(vram, t8, sl)
                key = img.tobytes()
                if key not in seen:
                    seen[key] = len(imgs); imgs.append(img); rel.append(set())
                ids.append(seen[key])
                rel[seen[key]] |= shown[k]
            states.append(ids)
    patches, done = [], set()
    for v, ptr, *_ in area_patches(rom, area):         # each patch over every state's maps (the SNES writes it
        for node, vr in enumerate(vrams):              # over whatever the sequence's copies have left there)
            vram = bytearray(vr)
            apply_patch(rom, vram, v, ptr)
            t8 = None
            for li, ((_, slots), (imgs, states, seen, rel)) in enumerate(zip(LAYERS, layers)):
                for k, sl in enumerate(slots):
                    base = states[node][k]
                    a0, a1 = 0x8000 + sl * 0x800, 0x8000 + (sl + 1) * 0x800
                    if (v, ptr, li, k, base) in done or vram[a0:a1] == vr[a0:a1]:
                        continue
                    done.add((v, ptr, li, k, base))
                    if t8 is None:
                        t8 = B.tiles_8x8(vram)
                    img = slot_image(vram, t8, sl)
                    if img.tobytes() == imgs[base].tobytes():
                        continue
                    imgs.append(img); rel.append(set(rel[base]))
                    patches.append((v, ptr, li, k, base, len(imgs) - 1))
    return layers, nodes, pals, patches


def front_area(layers, cgs, codes, runs, nbase=None):
    """The front pixels (bit 7 of the slot images) of both layers as sprite pieces: 16x16 cells on the widened
    image holding front pixels only, as block sprites (game_sprites.place_blocks; codes from `codes`, equal blocks
    shared through `runs`), palettes packed (<= 15 of 15: sprite palettes 17-31) with recipes as
    encode_layer's. nbase: per layer its base images (the rest: the scenery patches' images); the palettes are
    packed for the base images' cells alone (as without the patches' images), then the patched images' cells
    take those or palettes of their own in the room left. Returns (per layer per image [(x, y, code, attr)], the
    recipes)."""
    def colour(lp, shown):
        out = []
        for k in range(len(cgs)):
            w = cgs[min(shown, key=lambda j: (abs(j - k), j))][lp[0] * 16 + lp[1]]
            out += [w & 31, w >> 5 & 31, w >> 10 & 31]
        return tuple(out)
    weights, weights_all, pair_w, pair_x, cells = {}, {}, {}, {}, []   # cells: (layer, image, x, y, front values,
                                                                       # colours); pair_x: the patched images'
    for li, (imgs, _states, _seen, rel) in enumerate(layers):
        for ii, img in enumerate(imgs):
            shown = rel[ii]
            base = nbase is None or ii < nbase[li]
            H, W = img.shape
            for y in range(0, H, 16):
                for x in range(0, W, 16):
                    t = img[y:y + 16, x:x + 16]
                    f = np.where(t & 0x80, t & 0x7F, 0)
                    if not f.any():
                        continue
                    cols = set()
                    vs, cnt = np.unique(f, return_counts=True)
                    for v, c in zip(vs, cnt):
                        if v:
                            lp = (int(v) >> 4, int(v) & 15)
                            k = colour(lp, shown)
                            cols.add(k)
                            pw = pair_w if base else pair_x
                            if base:
                                weights[k] = weights.get(k, 0) + int(c)
                            weights_all[k] = weights_all.get(k, 0) + int(c)
                            pw[(lp, frozenset(shown))] = pw.get((lp, frozenset(shown)), 0) + int(c)
                    cells.append((li, ii, x, y, f, cols, shown))
    if not cells:
        return [[[] for _ in imgs] for imgs, *_ in layers], []
    is_base = [nbase is None or c[1] < nbase[c[0]] for c in cells]
    red = [G.reduce_colours(c[5], 15, weights if b else weights_all) if len(c[5]) > 15 else None
           for c, b in zip(cells, is_base)]
    sets = [set(m.values()) if m else c[5] for c, m in zip(cells, red)]
    pals = G.optimize_palettes([st for st, b in zip(sets, is_base) if b], limit=15, size=15,
                               weights=weights) if any(is_base) else []
    nb_pals = len(pals)
    rest = [st for st, b in zip(sets, is_base) if not b and not any(st <= set(p) for p in pals)]
    if rest and len(pals) < 15:                        # (the patched cells no base palette holds)
        pals = pals + G.optimize_palettes(rest, limit=15 - len(pals), size=15, weights=weights_all)
    rep = {}
    for pw in (pair_w, pair_x):                        # (a colour the base images show: its pen as without the
        got = set(rep)                                 # patches' images)
        for (lp, shown), w in pw.items():
            k = colour(lp, shown)
            if k not in got and (k not in rep or w > pw[rep[k]]):
                rep[k] = (lp, shown)
    recipes = [[(rep[c][0][0] << 4) | rep[c][0][1] for c in p] + [0] * (15 - len(p)) for p in pals]
    px_of = []
    for (li, ii, x, y, f, cols, shown), m, b in zip(cells, red, is_base):
        if b:
            pal, cmap, _ = G.best_palette(set(m.values()) if m else cols, pals[:nb_pals], weights)
        else:
            pal, cmap, _ = G.best_palette(set(m.values()) if m else cols, pals, weights_all)
        if m:
            cmap = {c: cmap[m[c]] for c in cols}
        px = np.full((16, 16), 15, dtype=np.uint8)
        for v in np.unique(f):
            if v:
                px[f == v] = pals[pal].index(cmap[colour((int(v) >> 4, int(v) & 15), shown)])
        px_of.append((li, ii, x, y, pal, px))
    out = [[[] for _ in imgs] for imgs, *_ in layers]
    grids = {}
    for li, ii, x, y, pal, px in px_of:
        H, W = layers[li][0][ii].shape
        g = grids.setdefault((li, ii), [[None] * (W // 16) for _ in range(H // 16)])
        g[y // 16][x // 16] = (px, pal)
    index = {}
    for (li, ii), g in sorted(grids.items()):           # block sprites (game_sprites.place_blocks)
        for c, r, k, attr, _w, pal in game_sprites.place_blocks(g, codes, index, runs):
            out[li][ii].append((c * 16, r * 16, k, attr | (17 + pal)))
    for layer in out:                                   # by x: main.c bg_front_layers finds the screen's by search
        for pieces in layer:
            pieces.sort(key=lambda q: (q[0], q[1]))
    return out, recipes


def encode_layer(imgs, rel, n, cgs, tiles, index):
    """Cut the layer's slot images into n x n CPS tiles (shared list tiles / index, de-duplicated with flips).
    A pixel's colour is its SNES (line, pen)'s RGB in every palette state of the area (cgs); for a state its image
    is never shown under (rel), the nearest one it is, so the packing (M0's cps_gfx.optimize_palettes, <= 32
    palettes of 15, reducing colours when it must) keeps apart what is ever seen apart, and nothing else; each
    CPS pen's recipe is the (line, pen) with the most pixels among those of its colour.
    Returns (per image the column-major (code, attr) words, the recipes, the number of colours)."""
    imgs = [i & 0x7F for i in imgs]                   # (bit 7, the priority, is the front sprites': front_area)
    H, W = imgs[0].shape

    def colour(lp, shown):
        out = []
        for k in range(len(cgs)):
            w = cgs[min(shown, key=lambda j: (abs(j - k), j))][lp[0] * 16 + lp[1]]
            out += [w & 31, w >> 5 & 31, w >> 10 & 31]
        return tuple(out)
    weights, pair_w, cuts = {}, {}, []
    for img, shown in zip(imgs, rel):
        cells = []
        for x in range(0, W, n):
            for y in range(0, H, n):
                t = img[y:y + n, x:x + n]
                vs, cnt = np.unique(t, return_counts=True)
                cols = set()
                for v, c in zip(vs, cnt):
                    if v:
                        lp = (int(v) >> 4, int(v) & 15)
                        k = colour(lp, shown)
                        cols.add(k)
                        weights[k] = weights.get(k, 0) + int(c)
                        pair_w[(lp, frozenset(shown))] = pair_w.get((lp, frozenset(shown)), 0) + int(c)
                cells.append((t, cols))
        cuts.append((cells, shown))
    over = 0
    for cells, _ in cuts:                             # a tile with more than 15 colours: reduce it first (as M0)
        for i, (t, cols) in enumerate(cells):
            if len(cols) > 15:
                cells[i] = (t, cols, G.reduce_colours(cols, 15, weights)); over += 1
            else:
                cells[i] = (t, cols, None)
    pals = G.optimize_palettes([set(m.values()) if m else c for cells, _ in cuts for _, c, m in cells],
                               limit=32, size=15, weights=weights)
    if any(len(p) > 15 for p in pals):
        raise SystemExit("a palette over 15 colours")
    rep = {}
    for (lp, shown), w in pair_w.items():
        k = colour(lp, shown)
        if k not in rep or w > pair_w[rep[k]]:
            rep[k] = (lp, shown)
    rep = {k: v[0] for k, v in rep.items()}
    recipes = [[(rep[c][0] << 4) | rep[c][1] for c in p] + [0] * (15 - len(p)) for p in pals]
    out = []
    for cells, shown in cuts:
        words = []
        for t, cols, m in cells:
            if not cols:
                words += [0, 0]; continue
            pal, cmap, _ = G.best_palette(set(m.values()) if m else cols, pals, weights)
            if m:
                cmap = {c: cmap[m[c]] for c in cols}
            px = np.full((n, n), 15, dtype=np.uint8)
            for v in np.unique(t):
                if v:
                    px[t == v] = pals[pal].index(cmap[colour((int(v) >> 4, int(v) & 15), shown)])
            found = None
            for fx, fy in ((0, 0), (1, 0), (0, 1), (1, 1)):
                v = px[:, ::-1] if fx else px
                v = v[::-1, :] if fy else v
                k = index.get(v.tobytes())
                if k is not None:
                    found = (k, fx, fy); break
            if found is None:
                index[px.tobytes()] = len(tiles); tiles.append(px); found = (len(tiles) - 1, 0, 0)
            words += [found[0], pal | found[1] << 5 | found[2] << 6]
        out.append(words)
    return out, recipes, (len(weights), over)


def recipe_masks(recipes):
    """per recipe (15 pens: SNES line << 4 | pen, 0 none) the entries it reads as four 32-bit words (bit e & 31 of
    word e >> 5), and the lines all of them read (bit line): main.c bg_palettes rebuilds only the palettes that read an
    entry that changed"""
    words, rows = [], 0
    for r in recipes:
        m = [0, 0, 0, 0]
        for v in r:
            if v:
                if v >= 0x80:
                    raise SystemExit("a BG recipe reads past line 7")
                m[v >> 5] |= 1 << (v & 31)
                rows |= 1 << (v >> 4)
        words += m
    return words, rows


def bg3_sprite_tile(b, mirror):
    """A BG3 tile (2bpp, 16 bytes) widened 3/2 at the top left of a 16 x 16 sprite tile (an even pixel 2 CPS pixels,
    an odd one 1; mirrored before widening when asked); SNES pen 0 -> 15. Returns (rows, empty)."""
    img = [[15] * 16 for _ in range(16)]
    empty = True
    for y in range(8):
        row = [(b[2 * y] >> (7 - x) & 1) | (b[2 * y + 1] >> (7 - x) & 1) << 1 for x in range(8)]
        if mirror:
            row = row[::-1]
        xs = 0
        for x, pen in enumerate(row):
            for _ in range(2 if x % 2 == 0 else 1):
                img[y][xs] = pen if pen else 15
                xs += 1
            if pen:
                empty = False
    return img, empty


SCENE_LEN = {1: 8, 2: 8, 3: 3, 4: 4, 5: 9, 6: 8, 7: 4, 8: 1, 9: 1, 10: 1, 11: 1, 12: 2, 13: 1}


def bg3_scene_copies(rom):
    """The scene lists ($C0:D9C4, game/engine/event.c) the areas' sequences start (op $1F into $0448; the branches
    followed: op $17's, $21's and the stage-end pointer op $18 sets, $0450-$0452): each copy
    (command 1) into BG3's tiles ($5000-$5BFF) with its data from the area's work RAM after its load.
    [{area, src, vaddr, n (tiles), data}], one per (area, source)."""
    out, seen = [], set()
    for area in AREAS:
        e = 0xC34003 + (area - 1) * 16
        todo, done, scenes = [c24(rom, e + 9)], set(), []
        while todo:
            p = todo.pop()
            while p not in done:
                done.add(p)
                op = c8(rom, p)
                if op == 0x00 or op not in SEQ_LEN and op != 0x17:
                    break
                if op == 0x17:
                    for cond, at in ((1, 2), (5, 6)):
                        if c8(rom, p + cond) != 0xFF:
                            todo.append(c24(rom, p + at))
                    break
                if op == 0x21:
                    todo.append(c24(rom, p + 4))
                if op == 0x18 and c24(rom, p + 1):        # the stage's end branch ($0450: the bonus stages' timer
                    todo.append(c24(rom, p + 1))          # out: lists 4 / 6, THANKS! and TIME UP)
                if op == 0x1F and c16(rom, p + 1) == 0x0448 and c8(rom, p + 3):
                    scenes.append(c8(rom, p + 3))
                p += SEQ_LEN[op]
        if not scenes:
            continue
        _, wram, _ = replay(rom, [c24(rom, 0xC34000), c24(rom, e + 3)])
        for sc in scenes:
            x = c16(rom, 0xC0D9C4 + (sc - 1) * 2)
            while True:
                k = c8(rom, 0xC0D9C4 + x)
                if k == 0 or k not in SCENE_LEN:
                    break
                X = 0xC0D9C4 + x
                if k == 1:
                    src, n, v = c24(rom, X + 1), c16(rom, X + 4), c16(rom, X + 6)
                    if 0x5000 <= v < 0x5C00 and src >> 16 in (0x7E, 0x7F) and (area, src) not in seen:
                        seen.add((area, src))
                        a = ((src >> 16) - 0x7E) * 0x10000 + (src & 0xFFFF)
                        out.append({"area": area, "src": src, "vaddr": v, "n": n // 16, "data": bytes(wram[a:a + n])})
                x += SCENE_LEN[k]
    return out


def main(cart, out):
    os.makedirs(out, exist_ok=True)
    rom = hirom.load(cart)
    sp = os.path.join(out, "sp")
    game_sprites.main(cart, sp)
    gfx = bytearray(open(os.path.join(sp, "sprites.bin"), "rb").read())
    # FF3's BG3 (the HUD and its texts), widened 3/2 on the playfield's grid (the ruling: the 2P HUD at the
    # SNES's scale): tiles 0-383 as the game's load script $C3:43A5 leaves VRAM $5000-$5BFF (block $CA:12C0
    # unpacked; equal to a Mesen VRAM dump in stage 1). Every tile starts on an even SNES pixel, so each widens the
    # same way: an even pixel 2 CPS pixels, an odd one 1 (12 x 8), at the top left of a 16 x 16 sprite tile; then
    # the same mirrored before widening (the SNES's x flip). SNES pen 0 -> CPS pen 15 (transparent); BG3 palette p
    # -> sprite palette 8 + p (main.c).
    bg3, _ = ff3_unpack.unpack(rom, hirom.off(0xCA12C0))
    sp_bg3 = len(gfx) // 128
    bg3_blank = [0] * 48
    for mirror in (0, 1):
        for t in range(384):
            img, empty = bg3_sprite_tile(bg3[t * 16:t * 16 + 16], mirror)
            if empty and not mirror:
                bg3_blank[t >> 3] |= 1 << (t & 7)
            gfx += G.encode_16(img)
    # the scene lists' BG3 letters (seq op $1F into $0448: areas $12, $23): each copy into BG3's tiles from the
    # area's work RAM, as sprite tiles (n, then n mirrored); the scroll1 forms after S1_BG3 (below)
    scene_chr = bg3_scene_copies(rom)
    for e in scene_chr:
        e["sp"] = len(gfx) // 128
        for mirror in (0, 1):
            for t in range(e["n"]):
                gfx += G.encode_16(bg3_sprite_tile(e["data"][t * 16:t * 16 + 16], mirror)[0])
    # the front pixels (the SNES priority bit) of every area, as sprites ahead of the characters (main.c bg_front)
    while (len(gfx) // 128) % 16:
        gfx += b"\xff" * 128
    fr_base = len(gfx) // 128
    fr_codes, fr_runs = game_sprites.Codes(), {}
    areas = {a: bg_area(rom, a) for a in AREAS}
    def front_imgs(layers, patches):
        """the layers' images for front_area: each layer's own, then the patched images whose front pixels differ
        from their base's (a shutter closed in front of the characters, then open); per patch record its front image
        (main.c bg_front_pick: the base's when none)"""
        out, fmap = [], {}
        for li, (imgs, st, seen, rel) in enumerate(layers):
            nb = len(imgs) - sum(1 for q in patches if q[2] == li)
            fi, fr = list(imgs[:nb]), list(rel[:nb])
            for r, q in enumerate(patches):
                if q[2] != li:
                    continue
                b, p = imgs[q[4]], imgs[q[5]]
                if not np.array_equal(np.where(b & 0x80, b, 0), np.where(p & 0x80, p, 0)):
                    fmap[r] = len(fi); fi.append(p); fr.append(rel[q[5]])
            out.append((fi, st, seen, fr))
        return out, fmap
    fronts, front_of = {}, {}
    for a in AREAS:
        fl, front_of[a] = front_imgs(areas[a][0], areas[a][3])
        fronts[a] = front_area(fl, areas[a][2], fr_codes, fr_runs,   # (the base images' palettes packed first)
                               [len(areas[a][0][li][0]) - sum(1 for q in areas[a][3] if q[2] == li) for li in range(2)])
    blank = np.full((16, 16), 15, dtype=np.uint8)
    for t in fr_codes.tiles:
        gfx += G.encode_16((blank if t is None else t).tolist())
    # the cutscenes (scene_assets.cps_scenes): the shell's sprite set's 8x8 tiles, each at a sprite tile's top left
    sc = scene_assets.cps_scenes(rom)
    sc_obj = len(gfx) // 128
    for t in sc["obj_tiles"]:
        gfx += G.encode_16(t)
    sc_bar = len(gfx) // 128                         # then solid bars: the top k rows pen 0 (k = 1-16; the
    for k in range(1, 17):                           # colour window's gradient, scene.c)
        gfx += G.encode_16([[0] * 16 if y < k else [15] * 16 for y in range(16)])
    while (len(gfx) // 128) % 16:                    # the OAM entries whole, widened: a 16x16 entry as a 2 x 1
        gfx += b"\xff" * 128                         # block (codes c, c + 1: eight to a 16-tile row), a 32x32 one
    sc_e16 = len(gfx) // 128                         # as a 3 x 2 (c .. c + 2, c + 16 .. c + 18: five to a pair
    for j in range(0, len(sc["e16_tiles"]), 8):      # of rows)
        row = [t for q in sc["e16_tiles"][j:j + 8] for t in q]
        for t in row + [None] * (16 - len(row)):
            gfx += G.encode_16(t) if t is not None else b"\xff" * 128
    sc_e32 = len(gfx) // 128
    blk32 = [[None] * 16 for _ in range(2 * ((len(sc["e32_tiles"]) + 4) // 5))]
    for j, q in enumerate(sc["e32_tiles"]):
        for i, t in enumerate(q):
            blk32[j // 5 * 2 + i // 3][j % 5 * 3 + i % 3] = t
    for row in blk32:
        for t in row:
            gfx += G.encode_16(t) if t is not None else b"\xff" * 128
    sc_rows = len(gfx) // 128                        # the bars again, each as a row of 16 (a block sprite up to 256
    for k in range(1, 17):                           # pixels across: the gradient's runs, the windows' black)
        gfx += G.encode_16([[0] * 16 if y < k else [15] * 16 for y in range(16)]) * 16
    # the arcade shell's art (arcade_assets.py: the title, the select's cards; its scroll1 tiles below)
    while (len(gfx) // 128) % 16:
        gfx += b"\xff" * 128
    arc_h, arc_c, arc_s1 = arcade_assets.add(rom, gfx, None)
    # the shell's 8x8s cut by a window that masks only the sprites (scene 4's $85 rectangle: the BGs show outside
    # it, so no black bar over the part outside): per 8x8 those scenes' frames show (scene_assets SPRITE_WINDOW:
    # sc["cut"], indices of sc_obj, sorted) the tile with its top k rows, then its bottom k rows, transparent
    # (k = 1-7; scene.c SC_CUT + 14 j for scene_obj_cut[j])
    sc_cut = len(gfx) // 128
    for t in [sc["obj_tiles"][i] for i in sc["cut"]]:
        for k in range(1, 8):
            gfx += G.encode_16([[15] * 16 if y < k else list(r) for y, r in enumerate(t)])
        for k in range(1, 8):
            gfx += G.encode_16([[15] * 16 if 8 - k <= y < 8 else list(r) for y, r in enumerate(t)])
    WIN = 0x800000
    sc_cloth = len(gfx) // 128                       # the continue's clothes (a copy's colours: player_cloth.py)
    for i in sorted(sc["cloth"]):
        gfx += G.encode_16(sc["cloth"][i])
    if len(gfx) > WIN:
        raise SystemExit("sprites reach the scroll window")
    gfx += b"\xff" * (WIN - len(gfx))
    gfx += b"\xff" * 512                              # code 0 of every layer: blank
    s1_base = (len(gfx) - WIN) // 64                 # the font first: scroll1 codes reach only 4 MB
    from font8 import FONT
    glyphs = sorted(FONT)
    for g in glyphs:
        gfx += G.encode_8_pair(FONT[g], FONT[g])
    # BG3's tiles 1:1 on scroll1 too (the 3-player HUD: FF2AE's layout at CPS pixels, main.c); palette p -> 8 + p
    s1_bg3 = (len(gfx) - WIN) // 64
    for t in range(384):
        b = bg3[t * 16:t * 16 + 16]
        tile = [[((b[2 * y] >> (7 - x) & 1) | (b[2 * y + 1] >> (7 - x) & 1) << 1) or 15 for x in range(8)]
                for y in range(8)]
        gfx += G.encode_8_pair(tile, tile)
    for e in scene_chr:
        e["s1"] = (len(gfx) - WIN) // 64
        for t in range(e["n"]):
            b = e["data"][t * 16:t * 16 + 16]
            tile = [[((b[2 * y] >> (7 - x) & 1) | (b[2 * y + 1] >> (7 - x) & 1) << 1) or 15 for x in range(8)]
                    for y in range(8)]
            gfx += G.encode_8_pair(tile, tile)
    # the shell's BG3 font 1:1 on scroll1 (256 tiles, VRAM $7000), then a solid tile (pen 0: the pillarbox's black)
    s1_sfont = (len(gfx) - WIN) // 64
    for t in sc["font"]:
        gfx += G.encode_8_pair(t, t)
    solid = [[0] * 8 for _ in range(8)]
    gfx += G.encode_8_pair(solid, solid)
    s1_efont = (len(gfx) - WIN) // 64                # the ending's BG3 font ($ED:BA31: CONGRATULATIONS, PRESENTED BY)
    for t in sc["font2"]:
        gfx += G.encode_8_pair(t, t)
    arc_h += arc_s1(gfx, (len(gfx) - WIN) // 64)
    enc = {}
    for li, (n, _) in enumerate(LAYERS):
        tiles, index = [np.full((n, n), 15, dtype=np.uint8)], {}
        index[tiles[0].tobytes()] = 0
        for a in AREAS:
            layers, copies, cgs, _patches = areas[a]
            enc[(a, li)] = encode_layer(layers[li][0], layers[li][3], n, cgs, tiles, index)
        for k, (sn, at, simg, scg) in enumerate(sc["screens"]):   # the shell's picture screens, widened 3/2 (the
            enc[("sc", k, li)] = encode_layer([B.widen(simg[li])], [[0]], n, [scg], tiles, index)   # ruling)
        if li == 0:                                  # the intro's crawl (crawl_assets): its key frames' cells in
            crawl = crawl_assets.cps_crawl(rom)      # order, one tile each (scene.c draws code + i)
            crawl_at = []
            for kf in crawl:
                crawl_at.append(len(tiles))
                tiles += kf[5]
        unit = 128 if n == 16 else 512
        while (len(gfx) - WIN) % unit:
            gfx += b"\xff"
        base = (len(gfx) - WIN) // unit
        for t in tiles:
            gfx += (G.encode_16 if n == 16 else G.encode_32)(t.tolist())
        enc[li] = (base, len(tiles))
        if base + len(tiles) > 0x10000:
            raise SystemExit("scroll codes past 16 bits")
    open(os.path.join(out, "gfx.bin"), "wb").write(bytes(gfx))
    H = ["/* generated by tools/cps2/game_assets.py from the cart: never committed */", "#include <stdint.h>",
         '#include "sp/sprites.h"']
    C = ['#include "assets.h"']
    H.append("extern const uint8_t *const bank_base[0x40];   /* (banks.c: tools/cps2/cart_parts.py) */")
    H.append("""struct bg_layer {
	const uint16_t *img;      /* per image, column by column, (code, attr) */
	const uint16_t *front;    /* the front pieces: x, y (CPS px in the image), sprite code, attribute */
	const uint16_t *front_at; /* per image its first piece; image n's end at n + 1 */
	const uint8_t *recipe;    /* per CPS palette 15 pens: SNES line << 4 | pen (0: none) */
	uint8_t npal;
	uint8_t rows;             /* the SNES lines the recipes read (bit line) */
	const uint32_t *rmask;    /* per CPS palette the entries its recipe reads: 4 words, bit e & 31 of word e >> 5 */
};
struct bg_area {
	struct bg_layer layer[2];  /* scroll2 (BG1: 24 columns x 16 rows a screen), scroll3 (BG2: 12 x 8) */
	const uint8_t *state;      /* per state the image of slots 0-3 (0-1 scroll2, 2-3 scroll3) */
	const uint8_t *parent;     /* per state (a tree: the sequence's branches) the state it follows; 0 for 0 */
	const uint8_t *copy_kind;  /* per state, the copy that leads to it: 6 / 7 the main loop's mode, 8 the queue */
	const uint16_t *copy_end;  /* the VRAM word the engine reports at that copy's end */
	uint8_t nstates;
	const uint8_t *front_rec; /* the front palettes (sprite palettes 17-31): 15 pens each, as recipe */
	uint8_t nfront;
	uint8_t front_rows;       /* their lines and entries (as bg_layer's rows / rmask) */
	const uint32_t *front_mask;
	const uint16_t *ptab;     /* the BG patches the tasks send ($0FA7 / $0FA9: the scenery's, the animation's), by
	                            * number, 6 words each: VRAM word, data pointer (low word), bank << 8 | the group's size
	                            * << 5 | its first number (an animation's frames: one at a time), its rows (last << 12 |
	                            * first << 8) | layer << 2 | the slots it writes (bits 0-1), then per slot its columns
	                            * (first << 8 | last); 0 ends */
	const uint16_t *patch;     /* the patches as cell overlays, one for each patch and image it changes: the count,
	                            * then 4 words each: the number << 3 | layer << 1 | slot, the image, its cells in
	                            * bg_cells (first column << 8 | last, per column from there its first cell, then the
	                            * cells: code; column << 11 | row << 7 | attribute), its front image (0xffff: the base's) */
	const uint16_t *wipe;      /* per state the patches its copy writes over: state << 1 | slot, the bits (low word,
	                            * high word); 0xffff ends */
};
#define BG_AREAS %d
extern const struct bg_area bg_areas[BG_AREAS];
extern const uint16_t bg_cells[];   /* the patch overlays' cells, all areas' (equal ones shared) */""" % BG_AREAS)
    stats = []
    cell_pool, cell_at = [], {}                       # (all areas' overlay cells: equal blocks shared)
    for a in AREAS:
        layers, copies, cg, patches = areas[a]
        pt = area_patches(rom, a)
        pnum = {}
        for n, (v, ptr, *_) in enumerate(pt):
            pnum.setdefault((v, ptr), n)
        # each patch's slots and their CPS columns, and its CPS rows (its group's union: a frame's change undoes the
        # last one's; main.c redraws only those)
        geo = []
        for v, ptr, g0, gn, _anim in pt:
            li, cols, rows = None, {}, [99, -1]
            for q in pt[g0:g0 + gn]:
                for w in patch_words(rom, q[0], q[1]):
                    li = w >> 11 & 1
                    c, unit = w & 31, 16 if li == 0 else 32
                    lo_hi = cols.setdefault(w >> 10 & 1, [99, -1])
                    lo_hi[0] = min(lo_hi[0], 12 * c // unit)
                    lo_hi[1] = max(lo_hi[1], (12 * c + 11) // unit)
                    rows = [min(rows[0], (w >> 5 & 31) * 8 // unit), max(rows[1], (w >> 5 & 31) * 8 // unit)]
            geo.append((li, cols, rows))
        ptab = []
        for (v, ptr, g0, gn, _anim), (li, cols, rows) in zip(pt, geo):
            if gn > 7:
                raise SystemExit(f"area {a}: a group of {gn} patches")
            ptab += [v, ptr & 0xFFFF, (ptr >> 16) << 8 | gn << 5 | g0,
                     rows[1] << 12 | rows[0] << 8 | li << 2 | sum(1 << s for s in cols)]
            ptab += [cols[s][0] << 8 | cols[s][1] if s in cols else 0 for s in (0, 1)]
        # the copies that write over a patch's words in a slot (the SNES's map then holds the copy's, not the patch)
        wipe = []
        for k, (_parent, copy) in enumerate(copies):
            if not copy:
                continue
            _kind, d, _src, n, _ = copy
            bits = [0, 0]
            for p, (v, ptr, *_) in enumerate(pt):
                for s in (0, 1):
                    ws = [w for w in patch_words(rom, v, ptr) if w >> 10 & 1 == s]
                    hit = sum(1 for w in ws if d <= w < d + n // 2)
                    if hit and hit < len(ws):
                        raise SystemExit(f"area {a}: state {k}'s copy writes over {hit} of patch {p}'s {len(ws)} words")
                    if hit:
                        bits[s] |= 1 << p
            wipe += [w for s in (0, 1) if bits[s] for w in (k << 1 | s, bits[s] & 0xFFFF, bits[s] >> 16)]
        recs, holder = [], {}
        for li in range(2):
            words, recipes, reduced = enc[(a, li)]
            base = enc[li][0]
            nbase = len(words) - sum(1 for q in patches if q[2] == li)   # (the patched images: overlays only)
            nrow = 16 if li == 0 else 8
            # the work: each record, in number order (bg_area made them so: the scenery's first); an animated
            # patch drawn over a scenery patch's cells (area $25's shutter over the break beside it: the SNES writes
            # the frames over it) holds those cells of its footprint even where it equals the base, so the
            # scenery's overlay under it does not show through; for an image it leaves as it is, a record of
            # the base's own cells
            have = {(v, ptr, sl, bi) for v, ptr, pl, sl, bi, _ in patches if pl == li}

            def work():
                for n, (v, ptr, _g0, _gn, anim) in enumerate(pt):
                    if pnum[(v, ptr)] != n or geo[n][0] != li:
                        continue
                    yield from [(r, q) for r, q in enumerate(patches) if q[2] == li and (q[0], q[1]) == (v, ptr)]
                    if anim:                           # (holder: as the patches before it have left it)
                        for (_ol, osl, obi) in sorted({k[:3] for k in holder if k[0] == li}):
                            if (v, ptr, osl, obi) not in have:
                                yield None, (v, ptr, li, osl, obi, None)
            for r, (v, ptr, pl, sl, bi, pi) in work():
                pn = pnum[(v, ptr)]
                foot = set()
                if pt[pn][4]:
                    unit = 16 if li == 0 else 32
                    for w in patch_words(rom, v, ptr):
                        if w >> 10 & 1 == sl:
                            c, rw = w & 31, w >> 5 & 31
                            for col in range(12 * c // unit, (12 * c + 11) // unit + 1):
                                foot.add(col * nrow + rw * 8 // unit)
                src = words[pi] if pi is not None else words[bi]
                cells = []
                for i in range(len(words[bi]) // 2):
                    o = holder.get((li, sl, bi, i))
                    forced = i in foot and o is not None and o != pt[pn][2]
                    if src[2 * i:2 * i + 2] != words[bi][2 * i:2 * i + 2] or forced:
                        c = src[2 * i]
                        at = src[2 * i + 1]
                        assert at < 0x80
                        cells.append((i // nrow, i % nrow, c + base if c else 0, at))
                        # two groups on one cell of an image, both animated: overlays made against the same base
                        # would undo each other (an animated one over the scenery's: drawn after it, above)
                        o = holder.setdefault((li, sl, bi, i), pt[pn][2])
                        if o != pt[pn][2] and pt[o][4] and pt[pn][4]:
                            raise SystemExit(f"area {a}: patches {o} and {pn} on one cell")
                fr = front_of[a].get(r, 0xFFFF) if r is not None else 0xFFFF
                if not cells and fr == 0xFFFF:
                    continue
                blk = []
                if cells:
                    c0, c1 = cells[0][0], cells[-1][0]
                    idx = [0] * (c1 - c0 + 2)
                    for col, *_ in cells:
                        idx[col - c0 + 1] += 1
                    for j in range(1, len(idx)):
                        idx[j] += idx[j - 1]
                    blk = [c0 << 8 | c1] + idx + [w for col, row, c, at in cells for w in (c, col << 11 | row << 7 | at)]
                else:
                    blk = [1 << 8 | 0]                 # (no cells: an empty column range)
                key = tuple(blk)
                if key not in cell_at:
                    cell_at[key] = len(cell_pool); cell_pool += blk
                recs.append((pn, [pn << 3 | li << 1 | sl, bi, cell_at[key], fr]))
            words = words[:nbase]
            flat = []
            for w in words:
                flat += [(c + base if c else 0) if i % 2 == 0 else c for i, c in enumerate(w)]
            C.append(f"static const uint16_t bg{a}_img{li}[] = {{" + ",".join(f"0x{v:04x}" for v in flat) + "};")
            if any(len(r) != 15 for r in recipes):
                raise SystemExit("a recipe is not 15 pens")
            C.append(f"static const uint8_t bg{a}_rec{li}[] = {{" + ",".join(str(v) for r in recipes for v in r) + "};")
            C.append(f"static const uint32_t bg{a}_rm{li}[] = {{" + ",".join(f"0x{v:x}" for v in recipe_masks(recipes)[0] or [0])
                     + "};")
            pieces, at, kept, fremap = [], [], [], {}
            for fi, img_pieces in enumerate(fronts[a][0][li]):   # (the base images', then the patched images'
                if fi >= nbase:                                  # whose fronts differ: equal lists shared)
                    same = [j for j, q in enumerate(kept) if q == img_pieces]
                    if same:
                        fremap[fi] = same[0]; continue
                    fremap[fi] = len(kept)
                kept.append(img_pieces)
                at.append(len(pieces) // 4)
                for x, y, k, attr in img_pieces:
                    pieces += [x, y, fr_base + k, attr]
            at.append(len(pieces) // 4)
            for _, w in recs:
                if (w[0] >> 1 & 1) == li and w[3] != 0xFFFF:
                    w[3] = fremap[w[3]]
            C.append(f"static const uint16_t bg{a}_fr{li}[] = {{" + ",".join(str(v) for v in pieces or [0]) + "};")
            C.append(f"static const uint16_t bg{a}_frat{li}[] = {{" + ",".join(str(v) for v in at) + "};")
            stats.append(f"area {a} layer {li}: {len(words)} images, {len(recipes)} palettes, {reduced[0]} colours, "
                         f"{reduced[1]} tiles reduced to 15, {len(kept) - nbase} patched fronts")
        recs.sort(key=lambda q: q[0])                 # (by number: the scenery's in the order they break)
        act = {}                                      # (main.c bg_patch_active: at most 8 on for an image of a slot)
        for pn, q in recs:
            act.setdefault((q[0] & 3, q[1]), set()).add(pt[pn][2])
        if any(len(g) > 8 for g in act.values()) or len(recs) > 255:
            raise SystemExit(f"area {a}: more than 8 patch groups on one image")
        C.append(f"static const uint16_t bg{a}_patch[] = {{" + ",".join(str(v) for v in [len(recs)] + [w for _, q in recs for w in q]) + "};")
        C.append(f"static const uint16_t bg{a}_ptab[] = {{" + ",".join(str(v) for v in ptab + [0]) + "};")
        C.append(f"static const uint16_t bg{a}_wipe[] = {{" + ",".join(str(v) for v in wipe + [0xFFFF]) + "};")
        if pt:
            stats.append(f"area {a}: {len(pt)} patches ({sum(q[4] for q in pt)} animated), {len(recs)} overlays, "
                         f"{len(wipe) // 3} wipes")
        C.append(f"static const uint8_t bg{a}_frec[] = {{" + ",".join(str(v) for r in fronts[a][1] for v in r)
                 + ("" if fronts[a][1] else "0") + "};")
        C.append(f"static const uint32_t bg{a}_frm[] = {{" + ",".join(f"0x{v:x}" for v in recipe_masks(fronts[a][1])[0] or [0])
                 + "};")
        st = [ids0 + ids1 for ids0, ids1 in zip(layers[0][1], layers[1][1])]
        C.append(f"static const uint8_t bg{a}_state[] = {{" + ",".join(str(v) for s in st for v in s) + "};")
        C.append(f"static const uint8_t bg{a}_parent[] = {{" + ",".join(str(pa or 0) for pa, _ in copies) + "};")
        C.append(f"static const uint8_t bg{a}_kind[] = {{" + ",".join(str(c[0] if c else 0) for _, c in copies) + "};")
        C.append(f"static const uint16_t bg{a}_end[] = {{" + ",".join(f"0x{c[4] if c else 0:04x}" for _, c in copies)
                 + "};")
    C.append("const struct bg_area bg_areas[BG_AREAS] = {" + ",".join(
        f"{{{{{{bg{a}_img0,bg{a}_fr0,bg{a}_frat0,bg{a}_rec0,{len(enc[(a, 0)][1])},"
        f"{recipe_masks(enc[(a, 0)][1])[1]},bg{a}_rm0}},"
        f"{{bg{a}_img1,bg{a}_fr1,bg{a}_frat1,bg{a}_rec1,{len(enc[(a, 1)][1])},"
        f"{recipe_masks(enc[(a, 1)][1])[1]},bg{a}_rm1}}}},"
        f"bg{a}_state,bg{a}_parent,bg{a}_kind,bg{a}_end,{len(areas[a][1])},bg{a}_frec,{len(fronts[a][1])},"
        f"{recipe_masks(fronts[a][1])[1]},bg{a}_frm,"
        f"bg{a}_ptab,bg{a}_patch,bg{a}_wipe}}"
        for a in (a if a in AREAS else 1 for a in range(1, BG_AREAS + 1))) + "};")
    if len(cell_pool) > 0x10000:
        raise SystemExit("the patch cells past 16-bit offsets")
    C.append("const uint16_t bg_cells[] = {" + ",".join(str(v) for v in cell_pool or [0]) + "};")
    stats.append(f"patch cells: {len(cell_pool)} words")
    H.append(f"#define S1_BASE {s1_base}\nextern const char font_chars[];")
    H.append(f"#define S1_BG3 {s1_bg3}   /* FF3's BG3 tiles 0-383 1:1 on scroll1 */")
    H.append(f"#define SP_BG3 {sp_bg3}   /* FF3's BG3 tiles 0-383 widened 3/2 as sprites (+384: mirrored) */")
    H.append("extern const uint8_t bg3_blank[48];   /* bit t: BG3 tile t has no pixel */")
    H.append("struct bg3_chr { uint8_t area, bank; uint16_t src, n, sp, s1; };   /* a scene list's BG3 letters */")
    H.append(f"#define BG3_CHRS {len(scene_chr)}\nextern const struct bg3_chr bg3_chrs[{max(1, len(scene_chr))}];")
    C.append(f"const struct bg3_chr bg3_chrs[{max(1, len(scene_chr))}] = {{" + ",".join(
        f"{{{e['area']},{e['src'] >> 16},{e['src'] & 0xFFFF},{e['n']},{e['sp']},{e['s1']}}}" for e in scene_chr)
        + ("" if scene_chr else "{0}") + "};")
    C.append("const uint8_t bg3_blank[48] = {" + ",".join(str(v) for v in bg3_blank) + "};")
    C.append("const char font_chars[] = \"" + "".join(glyphs) + "\";")
    # the cutscenes (game/cps2/scene.c)
    H.append(f"#define S1_SFONT {s1_sfont}   /* the shell's font (256 tiles) on scroll1, then a solid tile (pen 0) */")
    H.append(f"#define S1_EFONT {s1_efont}   /* the ending's BG3 font ($ED:BA31, 256 tiles) on scroll1 */")
    H.append(f"#define SC_OBJ {sc_obj}   /* the shell's sprite tiles: code SC_OBJ + k for scene_obj_src[k] */")
    H.append(f"#define SC_BAR {sc_bar}   /* sprite tiles: the top k rows solid (pen 0) at SC_BAR + k - 1 */")
    H.append(f"#define SC_CUT {sc_cut}   /* SC_OBJ + scene_obj_cut[j]'s 8x8 with its top k rows clear at SC_CUT + 14 j + "
             "k - 1, its bottom k at + 7 */")
    H.append(f"#define SCENE_CUTS {len(sc['cut'])}\nextern const uint16_t scene_obj_cut[{max(1, len(sc['cut']))}];")
    C.append(f"const uint16_t scene_obj_cut[{max(1, len(sc['cut']))}] = {{" + ",".join(str(i) for i in sc["cut"])
             + ("" if sc["cut"] else "0") + "};")
    H.append(f"#define SCENE_OBJS {len(sc['objs'])}\nextern const uint32_t scene_obj_src[SCENE_OBJS];")
    C.append("const uint32_t scene_obj_src[SCENE_OBJS] = {" + ",".join(f"0x{a:06x}" for a in sc["objs"]) + "};")
    ck = sorted(sc["cloth"])
    H.append(f"#define SC_CLOTH {sc_cloth}   /* the continue's 8x8s' clothing pixels: scene_cloth[k - SC_CLOTH_LO] - 1 "
             "on from here for the 8x8 SC_OBJ + k (0: none), drawn over it in a copy's colours */")
    H.append(f"#define SC_CLOTH_LO {ck[0]}\n#define SC_CLOTH_N {ck[-1] - ck[0] + 1}\nextern const uint8_t scene_cloth[SC_CLOTH_N];")
    if len(ck) > 255:
        raise SystemExit("the continue's clothes past 8-bit numbers")
    C.append("const uint8_t scene_cloth[SC_CLOTH_N] = {" + ",".join(
        str(ck.index(k) + 1 if k in sc["cloth"] else 0) for k in range(ck[0], ck[-1] + 1)) + "};")
    H.append("extern const uint16_t scene_cloth_pal[2][4][3][16];   /* [the lying figure, the face][character - 1][set]: "
             "SNES words, set 0 the picture's own */")
    C.append("const uint16_t scene_cloth_pal[2][4][3][16] = {" + ",".join("{" + ",".join("{" + ",".join(
        "{" + ",".join(f"0x{w:04x}" for w in p) + "}" for p in sc["cloth_pals"][kind, id]) + "}" for id in range(1, 5)) + "}"
        for kind in ("lie", "face")) + "};")
    H.append(f"#define SC_E16 {sc_e16}   /* a 16x16 OAM entry whole, widened: the 2 x 1 block at SC_E16 + j / 8 * 16 + "
             "j % 8 * 2 for scene_e16[j] */")
    H.append(f"#define SC_E32 {sc_e32}   /* a 32x32 entry whole, widened: the 3 x 2 block at SC_E32 + j / 5 * 32 + "
             "j % 5 * 3 */")
    H.append(f"#define SC_ROWS {sc_rows}   /* SC_BAR's tiles as rows of 16: k rows solid at SC_ROWS + 16 (k - 1) */")
    H.append(f"#define SCENE_E16 {len(sc['e16'])}\nextern const uint16_t scene_e16[SCENE_E16][4];   "
             "/* their 8x8s (k: SC_OBJ + k), sorted */")
    H.append(f"#define SCENE_E32 {len(sc['e32'])}\nextern const uint16_t scene_e32[SCENE_E32][16];")
    C.append("const uint16_t scene_e16[SCENE_E16][4] = {" + ",".join("{" + ",".join(map(str, q)) + "}"
                                                                    for q in sc["e16"]) + "};")
    C.append("const uint16_t scene_e32[SCENE_E32][16] = {" + ",".join("{" + ",".join(map(str, q)) + "}"
                                                                     for q in sc["e32"]) + "};")
    H.append("""struct shell_block {         /* a block the shell unpacks: the ranges of it the CPU reads */
	uint32_t src;
	uint16_t size, nr;
	const uint16_t *rng;      /* per range its offset and length */
	const uint8_t *data;      /* the ranges' bytes, one after another */
};
struct scene_screen {        /* a cutscene's picture screen at a screen-on ($81) */
	uint8_t scene, npal[2];
	uint8_t cols[2], rows[2]; /* each layer's cells, widened 3/2 (a 64 x 32 map: 48 x 16 on scroll2, 24 x 8 on
	                           * scroll3; 32 x 64 and 32 x 32 maps likewise) */
	uint16_t at;              /* the $81's offset in the script */
	const uint16_t *img[2];   /* BG1 on scroll2, BG2 on scroll3: column by column */
	const uint8_t *rec[2];    /* per CPS palette 15 pens: CGRAM index (0: none) */
};""")
    H.append(f"#define SHELL_BLOCKS {len(sc['blocks'])}\nextern const struct shell_block shell_blocks[SHELL_BLOCKS];")
    H.append(f"#define SCENE_SCREENS {len(sc['screens'])}\nextern const struct scene_screen scene_screens[SCENE_SCREENS];")
    for k, (src, size, rg) in enumerate(sc["blocks"]):
        C.append(f"static const uint16_t shb{k}_rng[] = {{" + ",".join(f"{o},{len(d)}" for o, d in rg) + "};")
        C.append(f"static const uint8_t shb{k}_data[] = {{" + ",".join(str(v) for o, d in rg for v in d) + "};")
    C.append("const struct shell_block shell_blocks[SHELL_BLOCKS] = {" + ",".join(
        f"{{0x{src:06x},{size},{len(rg)},shb{k}_rng,shb{k}_data}}" for k, (src, size, rg) in enumerate(sc["blocks"]))
        + "};")
    for k, (sn, at_, simg, scg) in enumerate(sc["screens"]):
        for li in range(2):
            words, recipes, _ = enc[("sc", k, li)]
            base = enc[li][0]
            flat = [(c + base if c else 0) if i % 2 == 0 else c for i, c in enumerate(words[0])]
            C.append(f"static const uint16_t scs{k}_img{li}[] = {{" + ",".join(f"0x{v:04x}" for v in flat) + "};")
            C.append(f"static const uint8_t scs{k}_rec{li}[] = {{" + ",".join(str(v) for r in recipes for v in r) + "};")
    C.append("const struct scene_screen scene_screens[SCENE_SCREENS] = {" + ",".join(
        f"{{{sn},{{{len(enc[('sc', k, 0)][1])},{len(enc[('sc', k, 1)][1])}}},"
        f"{{{simg[0].shape[1] * 3 // 32},{simg[1].shape[1] * 3 // 64}}},{{{simg[0].shape[0] // 16},{simg[1].shape[0] // 32}}},"
        f"0x{at_:04x},{{scs{k}_img0,scs{k}_img1}},"
        f"{{scs{k}_rec0,scs{k}_rec1}}}}" for k, (sn, at_, simg, scg) in enumerate(sc["screens"])) + "};")
    H.append("struct crawl_key { uint16_t s, code; uint8_t x0, y0, w, h; };   /* the intro's crawl: a key frame of the "
             "plane at $053C = s, its cells' box (16x16 cells from the screen's top left) on scroll2 from code */")
    H.append(f"#define CRAWL_KEYS {len(crawl)}\nextern const struct crawl_key crawl_keys[CRAWL_KEYS];")
    C.append("const struct crawl_key crawl_keys[CRAWL_KEYS] = {" + ",".join(
        f"{{{s_},{enc[0][0] + at_},{x0},{y0},{w},{h}}}" for (s_, x0, y0, w, h, _t), at_ in zip(crawl, crawl_at)) + "};")
    H += arc_h
    C += arc_c
    pp_h, pp_c = player_pals.add(rom)                 # the players' sets of colours for duplicates (player_pals.py)
    H += pp_h
    C += pp_c
    open(os.path.join(out, "assets.h"), "w").write("\n".join(H) + "\n")
    open(os.path.join(out, "assets.c"), "w").write("\n".join(C) + "\n")
    print(f"gfx {len(gfx)} bytes; scroll2 {enc[0][1]} tiles, scroll3 {enc[1][1]} tiles; front {len(fr_codes.tiles)} "
          f"sprite codes from {fr_base}; banks {len(BANKS)}")
    for a in AREAS:
        print(f"area {a}: {len(areas[a][1])} states, copies " +
              " ".join(f"{pa}>{c[0]}:{c[1]:04x}+{c[3]:x}" for pa, c in areas[a][1] if c))
    print("\n".join(stats))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
