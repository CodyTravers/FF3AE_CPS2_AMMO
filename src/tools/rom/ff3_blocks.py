"""The compressed blocks FF3 loads, found from the cart's load scripts.

Load scripts (interpreter $C0:E0FA, entry $C0:E00C; script pointer $1E00-$1E02) are byte streams of ASCII ops:
  'B' addr16 byte ... 0000   poke bytes          ($C0:E157)
  'R'                        clear VRAM          ($C0:E1A9)
  'C' src24 size16 index8    palette DMA to CGRAM ($C0:E1BD)
  'M' src24 dst24            unpack src -> dst    ($C0:E248 -> $C0:E81D)
  'D' src24 vram16 size16    DMA to VRAM          ($C0:E275)
  'E'                        end
  ('W', 'L' are tested by the interpreter too.)
directories() adds the block directories at the start of banks $EE / $EF; code_calls() adds the blocks that code unpacks directly (literal source/destination, then JSL $00:E024 etc.).
blocks() finds every 'M' op (and code call) whose source is a valid stream in the cart (decompresses without error, at least 16
bytes) and whose destination is WRAM ($7E/$7F). Mesen proof: tools/mesen/unpack_all.lua runs the game's own
$C0:E81D on each source; tools/rom/check_unpack.py compares.

usage: ff3_blocks.py [--list]   (--list: one source address per line, for unpack_all.lua)
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hirom  # noqa: E402
import ff3_unpack  # noqa: E402


def m_ops(rom):
    """(script byte address, source, destination) for every plausible 'M' op."""
    for i in range(len(rom) - 7):
        if rom[i] != 0x4D:
            continue
        src = rom[i + 1] | rom[i + 2] << 8 | rom[i + 3] << 16
        dst = rom[i + 4] | rom[i + 5] << 8 | rom[i + 6] << 16
        if 0xC0 <= src >> 16 <= 0xEF and dst >> 16 in (0x7E, 0x7F):
            yield hirom.cpu(i), src, dst


CALLS = (0x00E024, 0xC0E024, 0x00E81D, 0xC0E81D)


def code_calls(rom):
    """(call address, source, destination) for code that sets $1E04-$1E09 with literals (LDA #imm / STA $1E0x,
    8-bit) and then JSLs the decompressor (the intro, title and scenes in bank $EC call $00:E024 this way)."""
    for tgt in CALLS:
        pat = bytes([0x22, tgt & 0xFF, tgt >> 8 & 0xFF, tgt >> 16])
        i = rom.find(pat)
        while i >= 0:
            vals = {}
            j = i - 1
            while j > i - 64:
                # LDA #imm (a9 xx) followed by STA $1E0k (8d 0k 1e)
                if rom[j] == 0x8D and rom[j + 2] == 0x1E and 4 <= rom[j + 1] <= 9 and rom[j - 2] == 0xA9:
                    vals.setdefault(rom[j + 1], rom[j - 1])
                j -= 1
            if all(k in vals for k in range(4, 10)):
                src = vals[4] | vals[5] << 8 | vals[6] << 16
                dst = vals[7] | vals[8] << 8 | vals[9] << 16
                yield hirom.cpu(i), src, dst
            i = rom.find(pat, i + 1)


def directories(rom):
    """Block directories at a bank's start (banks $EE and $EF: the intro and scenes): a word table of offsets in
    the bank, the first entry being the table's own size. Yields (table entry address, source, 0)."""
    for bank in range(0xC0, 0xF0):
        o = hirom.off(bank << 16)
        w0 = rom[o] | rom[o + 1] << 8
        if w0 % 2 or not 4 <= w0 <= 0x400:
            continue
        ents = [rom[o + 2 * i] | rom[o + 2 * i + 1] << 8 for i in range(w0 // 2)]
        if ents != sorted(ents) or ents[0] != w0:
            continue
        for i, e in enumerate(ents):
            yield (bank << 16) + 2 * i, (bank << 16) + e, 0


def blocks(rom):
    """source -> dict(size, packed, refs=[(script or call address, destination)])"""
    out = {}
    for at, src, dst in list(m_ops(rom)) + list(code_calls(rom)) + list(directories(rom)):
        if src in out:
            out[src]["refs"].append((at, dst))
            continue
        try:
            d, used = ff3_unpack.unpack(rom, hirom.off(src))
        except (ff3_unpack.UnpackError, IndexError):
            continue
        if len(d) < 16:
            continue
        out[src] = dict(size=len(d), packed=used, refs=[(at, dst)])
    return out


if __name__ == "__main__":
    rom = hirom.load()
    bl = blocks(rom)
    if "--list" in sys.argv:
        for s in sorted(bl):
            print(f"{s:06x}")
    else:
        for s in sorted(bl):
            b = bl[s]
            print(f"{s:06x}  {b['packed']:6d} -> {b['size']:6d}  " +
                  " ".join(f"{a:06x}>{d:06x}" for a, d in b["refs"][:4]))
        print(f"{len(bl)} blocks, {sum(b['packed'] for b in bl.values())} packed bytes, "
              f"{sum(b['size'] for b in bl.values())} unpacked bytes")
