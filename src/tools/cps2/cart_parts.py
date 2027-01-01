"""The cart data linked into the CPS-2 program: banks.bin and bank_base[] (game/engine/mem.h cart_ptr / cart8).

The one place to say what the program carries of the cart. WHOLE: the banks the engine reads at run time, whole.
PARTS: ranges of other banks, as (first, end, what): 24-bit CPU addresses, end exclusive, any number a bank, by
table extent (not only the bytes a recording happened to read). set_parts(): the graphics sets' data the engine reads
outside WHOLE (computed from the cart): all of what CPS-2 needs of TRIMMED ($CE-$EA), whose tiles (the rest, ~1.8
MB) only the build reads (game_sprites.py converts them into gfx.bin). trimmed_parts(): TRIMMED's bytes but the tiles. load_parts():
the blocks the areas' load scripts unpack from banks outside WHOLE ($C5-$C9).

To add a range: a line in PARTS (the bank's other ranges stay; overlapping or touching ones merge), then
tools/cps2/build_game.sh (this step runs every build: no asset rebuild), then tools/harness/cart_reads.sh over the
recordings that exercise it (the harness's -ranges: every cart byte the ports read must be in
out/game/assets/cart_ranges.txt; 0 outside). Reads only CPS-2 makes (game/cps2, game/arcade: the harness never runs
them, e.g. shell_enter's $EC:006C) are covered by this list alone: add their tables here by hand.

Each bank keeps one base (bank_base[b]: where its byte 0 would be), so the accessor stays one table lookup, no slower;
a bank's ranges sit at their own offsets from it, and the gaps between them hold other banks' ranges (pack: each
partial bank, the widest first, where all its ranges land on free bytes and the blob ends lowest). So a partial bank
costs its span (first range to last), less what other banks fit into its gaps; the 30 partial banks' 476 KB of ranges
fit in ~502 KB, where more ranges mostly cost nothing until the gaps fill. A read outside a bank's ranges gets another
bank's bytes, never a fault: the harness's -ranges check and a CART_FULL=1 build's read tap (tools/cps2/mame_play.lua
CART_TAP) are what prove there is none.
"""

WHOLE = tuple(range(0x00, 0x05)) + (0x0A, 0x0B)     # $C0-$C4, $CA-$CB: code tables, scripts, load blocks
TRIMMED = tuple(range(0x0E, 0x2B))                   # $CE-$EA: the graphics sets (tiles: build time only)
                                                     # linked by set_parts(); whole in a debug build (CART_FULL=1)

PARTS = (
    # the cutscene shell (game/shell; game/cps2/scene.c on CPS-2)
    (0xEC006C, 0xEC00AD, "shell_enter's step by request ($1F00 1-$3F; $40 on not ported): CPS-2 only"),
    (0xEC1229, 0xEC1688, "the OAM high table's bits ($1229 size, $1239 x, $1249 size: shell_loop.c), the intro crawl's "
                         "sprite lists ($1259: 38 pointers, their records to $1687: shell_0b9c)"),
    (0xEC1BA3, 0xEC1C43, "the steps' routines ($0429 0-$4F: the intro's $43-$44 and 0-$0F among them)"),
    (0xEC1E37, 0xEC1E49, "the intro's CAPCOM phases (capcom_run: 9 words)"),
    (0xEC1F3A, 0xEC1F42, "the intro's CAPCOM palettes' table (4 words: $FC88-$FD07)"),
    (0xEC371C, 0xEC3768, "the ending's texts (CONGRATULATIONS, THANKS FOR PLAYING., PRESENTED BY, LET'S PLAY ...)"),
    (0xEC39D5, 0xEC3A32, "the intro's licence lines (4 texts to their $5C)"),
    (0xEC552E, 0xEC554A, "the intro plane's palette cycle (14 words into $EE:F79F)"),
    (0xEC5723, 0xEC5A00, "the intro plane's row steps (host only: the HDMA tables), $5803 (3 starts), the crawl's "
                         "HDMA tables $592B / $595D (scene.c, CPS-2 only: to $5955 / $5969)"),
    (0xEC5C8D, 0xEC5CA1, "the intro crawl's line steps (10 words)"),
    (0xEC9D06, 0xEC9D8E, "the continue's texts (PRESS START, CONTINUE?, PLAYER / SELECT, CREDIT, GAME OVER) and its "
     "lying characters' frames ($9D75, $9D7F, $9D84)"),
    (0xECA405, 0xECA43D, "the continue's breathing lists by character, PLAYER SELECT's portraits ($A433, $A438)"),
    (0xECA925, 0xECA94A, "the continue's getting-up lists by character"),
    (0xECAB0C, 0xECAB16, "the continue's GAME OVER ($AAB1 / $AA0C)"),
    (0xEC5D21, 0xEC5EB2, "the opcodes' routines (read for not_ported's pc only)"),
    (0xEC617A, 0xEC61B4, "the colour window's HDMA tables $617A / $6197 (scene.c gradient())"),
    (0xEC690D, 0xEC695B, "the animation sets' frame tables (39 sets, into $ED:D247)"),
    (0xEC7073, 0xEC7097, "the effects' routines (not_ported's pc only)"),
    (0xEC7108, 0xEC7118, "the effects' slot bits"),
    (0xEC733F, 0xEC7361, "the animation handlers' routines (not_ported's pc only)"),
    (0xEC7B0D, 0xEC7B41, "op $99's ten steps: delays, palettes"),
    (0xEC7BA2, 0xEC7BC6, "effect $9A's nine steps: delays, palettes"),
    (0xEC8903, 0xEC89D7, "the option menu's sound test lists (arcade.c tm_sound, CPS-2 only): its music's sets "
                         "$8903 (codes 0-$16), its sounds' set and item $894B (pairs 0-$45)"),
    (0xECFC08, 0xECFD08, "the ending's / licence's palette ($FC08), the intro's CAPCOM palettes ($FC88-$FD07)"),
    (0xEDB9C9, 0xEDB9F1, "the shell's sprite palette (CGRAM 0-15), the intro's 4 colours at $B9E9"),
    (0xEDD247, 0xEDE1AB, "the animation frame tables (sets 0-4 and $DF67's), to the last list's $FFFF"),
    (0xEE0000, 0xEE0030, "the picture table (pictures 0-$17)"),
    (0xEF0000, 0xEF000E, "the picture table (pictures $18-$1E)"),
)


def _off(a):
    return (a >> 16 & 0x3F) << 16 | (a & 0xFFFF)


def set_parts(rom, nsets=64, pad=8, tiles=None):
    """The graphics sets' data ($C1:0000, 6 bytes a set: +3 the frame table) the engine reads on CPS-2 that lies
    outside WHOLE: the palette (op $37: at [+EA] + its first 24-bit offset), each frame table ([+EA] + 3 + 6 n:
    frame_ptrs), each frame record's chunk list (5 bytes an entry) and piece list (6) to their $FF, each box list (9
    bytes a box, bit 7 ends: frame_boxes); not the tiles (CPS-2 draws the converted ones). Each extent padded by pad
    bytes (the harness counts a pointer-stream read as 8). tiles: a list to get the tiles' (first, end) too (each
    chunk: count x 32 bytes at [+EA] + its offset)."""
    out = []

    def add(a, e, what):
        if (a >> 16 & 0x3F) in WHOLE:
            return
        e = min(e + pad, (a | 0xFFFF) + 1)
        out.append((a, e, what))

    for i in range(nsets):
        o = _off(0xC10000 + 6 * i)
        base = rom[o + 3] | rom[o + 4] << 8 | rom[o + 5] << 16
        if not 0xCE <= base >> 16 <= 0xEF:
            continue
        n, first = 0, None
        while first is None or base + 3 + 6 * n < first:   # (the table ends where the first record starts)
            e = _off(base + 3 + 6 * n)
            rec = rom[e] | rom[e + 1] << 8 | rom[e + 2] << 16
            box = rom[e + 3] | rom[e + 4] << 8 | rom[e + 5] << 16
            if rec == 0 or rec >= 0x200000 or n > 512:
                break
            first = min(first or 1 << 24, base + rec, base + box if box else 1 << 24)
            r = _off(base + rec)
            q = r
            while rom[q] != 0xFF:
                if tiles is not None:
                    t = base + (rom[q + 1] | rom[q + 2] << 8 | rom[q + 3] << 16)
                    tiles.append((t, t + 32 * rom[q]))
                q += 5
            q += 1
            while rom[q] != 0xFF:
                q += 6
            add(base + rec, base + rec + q + 1 - r, f"set ${i:02X}'s record")
            if box:
                b = _off(base + box)
                q = b
                while not rom[q] & 0x80:
                    q += 9
                add(base + box, base + box + q + 1 - b, f"set ${i:02X}'s boxes")
            n += 1
        add(base, base + 3 + 6 * n, f"set ${i:02X}'s frame table")
        pal = base + (rom[_off(base)] | rom[_off(base) + 1] << 8 | rom[_off(base) + 2] << 16)
        add(pal, pal + 0x20, f"set ${i:02X}'s palette")     # (op $37: at the set's first 24-bit offset)
    return out


def trimmed_parts(rom):
    """TRIMMED's bytes that are not tiles: every bank of it whole but the tiles the sets' chunk lists send (the SNES's
    sprite DMA; on CPS-2 game_sprites.py has converted them into gfx.bin and nothing reads them). Not only set_parts()'s
    structures: these banks also hold the characters' move tables and command patterns ($C0:4F82's [+C0], $C0:6878's
    [+D8]: chr.c) and other data the engine reads by pointer, all kept so. A chunk overlapping a set's structures
    stops the build (a frame table misread)."""
    tiles = []
    structs = set_parts(rom, pad=0, tiles=tiles)
    drop = {}
    for a, e in tiles:
        while a < e:
            b, lo = (a >> 16) & 0x3F, a & 0xFFFF
            hi = min(lo + e - a, 0x10000)
            if b in TRIMMED:
                drop.setdefault(b, []).append((lo, hi))
            a += hi - lo
    for a, e, w in structs:
        for lo, hi in drop.get((a >> 16) & 0x3F, []):
            if lo < (e - 1 & 0xFFFF) + 1 and (a & 0xFFFF) < hi:
                raise SystemExit(f"cart_parts: {w} at {a:06x} overlaps a chunk's tiles")
    out = []
    for b in TRIMMED:
        at = 0
        for lo, hi in sorted(drop.get(b, [])) + [(0x10000, 0x10000)]:
            if lo > at:
                out.append((0xC00000 | b << 16 | at, (0xC00000 | b << 16) + lo, f"${0xC0 + b:02X}: not tiles"))
            at = max(at, hi)
    return out


def load_parts(rom):
    """The blocks the areas' load scripts unpack (stage.c load_script 'M', $C0:E0FA) and the palettes they copy ('C')
    outside WHOLE: the common script $C3:4000 and each area's ($C3:4003, 16 bytes an area: 1-$2B, $30-$35), each block
    to the end of its compressed stream (tools/rom/ff3_unpack.py). These are BG tiles for $7F:0000 (dropped on CPS-2,
    whose BGs are converted at build time), but stage.c unpacks them all the same: linked so that it reads the cart's
    bytes, not another bank's (banks $C5-$C9 were never linked: those reads got the program's first bytes)."""
    import os
    import sys
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "rom"))
    import ff3_scripts
    import ff3_unpack

    def c24(a):
        return rom[_off(a)] | rom[_off(a) + 1] << 8 | rom[_off(a) + 2] << 16
    scripts = {c24(0xC34000)} | {c24(0xC34003 + 16 * (a - 1) + 3) for a in tuple(range(1, 0x2C)) + tuple(range(0x30, 0x36))}
    out = []
    for sc in sorted(scripts):
        for op in ff3_scripts.parse(rom, sc):
            if op[0] not in "MC" or (op[2] >> 16 & 0x3F) in WHOLE:
                continue
            n = (ff3_unpack.unpack(rom, _off(op[2]))[1] if op[0] == "M" else op[3] + 2) + 8   # (+8: the reads
            # past a stream's end, the harness's 8 bytes a traced read)
            a = op[2]
            while n > 0:                                 # (a block may run on into the next bank)
                k = min(n, 0x10000 - (a & 0xFFFF))
                if (a >> 16 & 0x3F) not in WHOLE:
                    out.append((a, a + k, f"load script {sc:06x}'s {op[0]} {op[2]:06x}"))
                a, n = (a | 0xFFFF) + 1, n - k
    return out


def all_parts(rom):
    """PARTS, the sets' structures outside WHOLE, TRIMMED's bytes that are not tiles and the load scripts' blocks:
    what pack() links."""
    return PARTS + tuple(set_parts(rom)) + tuple(trimmed_parts(rom)) + tuple(load_parts(rom))


def merged(parts=PARTS):
    """{bank: [(lo, hi), ...]} the ranges of each bank as offsets, sorted, overlapping or touching ones merged."""
    by = {}
    for a, e, _ in parts:
        if e <= a or (e - 1) >> 16 != a >> 16:
            raise SystemExit(f"cart_parts: {a:06x}-{e:06x}: not a range inside one bank")
        b = (a >> 16) & 0x3F
        if b in WHOLE:
            raise SystemExit(f"cart_parts: {a:06x}: bank linked whole already")
        by.setdefault(b, []).append((a & 0xFFFF, (e - 1 & 0xFFFF) + 1))
    for b, rs in by.items():
        rs.sort()
        out = [list(rs[0])]
        for lo, hi in rs[1:]:
            if lo <= out[-1][1]:
                out[-1][1] = max(out[-1][1], hi)
            else:
                out.append([lo, hi])
        by[b] = [tuple(r) for r in out]
    return by


def pack(rom, parts=None, full=False):
    """(blob, bases, ranges, dropped): the bytes of banks.bin; per bank the offset in it of the bank's byte 0; the
    linked ranges as (first, end) CPU addresses; dropped: with full (a debug build: TRIMMED linked whole too, as
    before), the blob offsets (first, end) of TRIMMED's bytes the trimmed build leaves out (for a read tap), else [].
    Each partial bank, the widest first, goes at the base where all its ranges land on free bytes and the blob ends
    lowest (then the lowest base): a bitmap of the blob and its prefix sums, every even base tried at once (numpy)."""
    import numpy as np
    whole = WHOLE + (TRIMMED if full else ())
    size = len(whole) << 16
    bases, ranges = {}, []
    for i, b in enumerate(whole):
        bases[b] = i << 16
        ranges.append((0xC00000 | b << 16, 0xC00000 | (b + 1) << 16))
    if parts is None:                                   # (the debug build: TRIMMED whole leaves no room for the load
        parts = PARTS + tuple(set_parts(rom)) if full else all_parts(rom)   # blocks: unlinked there, as before)
    by = merged(parts)
    if full:
        by = {b: rs for b, rs in by.items() if b not in whole}
    total = sum(hi - lo for rs in by.values() for lo, hi in rs)
    occ = np.zeros(size + total + 0x20000 * (len(by) + 1), dtype=np.int32)
    occ[:size] = 1
    for b in sorted(by, key=lambda b: (by[b][0][0] - by[b][-1][1], b)):   # the widest first (its gaps for the rest)
        rs = by[b]
        P = np.concatenate(([0], np.cumsum(occ)))
        cand = np.arange(-rs[0][0] & ~1, size - rs[0][0] + 2, 2)          # (even: a byte keeps its parity)
        cand = cand[cand + rs[0][0] >= 0]
        for lo, hi in rs:                                                 # the bases where this range is free
            cand = cand[P[cand + hi] - P[cand + lo] == 0]
        ends = np.maximum(size, cand + rs[-1][1])
        k = int(np.lexsort((cand, ends))[0])
        base = int(cand[k])
        size = int(ends[k])
        bases[b] = base
        for lo, hi in rs:
            occ[base + lo:base + hi] = 1
        ranges += [(0xC00000 | b << 16 | lo, (0xC00000 | b << 16) + hi) for lo, hi in rs]
    blob = bytearray(b"\xff" * size)
    for b in whole:
        blob[bases[b]:bases[b] + 0x10000] = rom[b << 16:(b + 1) << 16]
    for b, rs in by.items():
        for lo, hi in rs:
            blob[bases[b] + lo:bases[b] + hi] = rom[(b << 16) + lo:(b << 16) + hi]
    for a, e in ranges:                                 # every linked byte where its bank's base says
        b = (a >> 16) & 0x3F
        o = bases[b] + (a & 0xFFFF)
        if blob[o:o + e - a] != rom[(b << 16) + (a & 0xFFFF):(b << 16) + (a & 0xFFFF) + e - a]:
            raise SystemExit(f"cart_parts: {a:06x}-{e:06x} overlaps another range")
    dropped = []
    if full:                                            # (TRIMMED's bytes outside the ranges the trimmed build links)
        keep = merged(all_parts(rom))
        for b in TRIMMED:
            at = 0
            for lo, hi in keep.get(b, []) + [(0x10000, 0x10000)]:
                if lo > at:
                    dropped.append((bases[b] + at, bases[b] + lo))
                at = hi
    return bytes(blob), bases, sorted(ranges), dropped


def ranges_txt(ranges):
    """cart_ranges.txt (the harness's -ranges): a line a linked range, "first end" (end exclusive)."""
    lines = ["# the cart ranges linked into the CPS-2 program (tools/cps2/cart_parts.py): first end, CPU addresses"]
    lines += [f"{a:06x} {e:06x}" for a, e in ranges]
    return "\n".join(lines) + "\n"


def main():
    """usage: python3 -I cart_parts.py <cart> <out dir>: banks.bin, banks.c (bank_base), cart_ranges.txt (the ranges
    the trimmed build links: the harness's -ranges). CART_FULL=1 (a debug build): TRIMMED linked whole as before (the
    load blocks left out: no room), and cart_tap.txt: the blob offsets of the bytes the trimmed build leaves out (build_game.sh makes them addresses for
    mame_play.lua's CART_TAP read tap)."""
    import os
    import sys
    rom, out = open(sys.argv[1], "rb").read(), sys.argv[2]
    if len(rom) & 0x7FFF:
        rom = rom[len(rom) & 0x7FFF:]                    # (a copier header)
    blob, bases, ranges, _ = pack(rom)
    open(os.path.join(out, "cart_ranges.txt"), "w").write(ranges_txt(ranges))
    part = sum(e - a for a, e in ranges) - (len(WHOLE) << 16)
    print(f"banks.bin {len(blob)} bytes: {len(WHOLE)} banks whole, {part} bytes of {len(bases) - len(WHOLE)} banks' "
          f"ranges ({len(ranges) - len(WHOLE)} ranges)")
    tap = os.path.join(out, "cart_tap.txt")
    if os.environ.get("CART_FULL") == "1":
        blob, bases, _, dropped = pack(rom, full=True)
        with open(tap, "w") as f:
            f.write("".join(f"{a:x} {e:x}\n" for a, e in dropped))
        print(f"CART_FULL: banks.bin {len(blob)} bytes; {sum(e - a for a, e in dropped)} bytes the trimmed build "
              f"leaves out, in {len(dropped)} ranges (cart_tap.txt)")
    elif os.path.exists(tap):
        os.remove(tap)
    open(os.path.join(out, "banks.bin"), "wb").write(blob)
    with open(os.path.join(out, "banks.c"), "w") as f:
        f.write("/* generated by tools/cps2/cart_parts.py from the cart: never committed */\n#include <stdint.h>\n"
                "extern const uint8_t _binary_banks_bin_start[];\nconst uint8_t *const bank_base[0x40] = {" +
                ",".join(f"[{b}]=_binary_banks_bin_start+{bases[b]}" for b in sorted(bases)) + "};\n")


if __name__ == "__main__":
    main()
