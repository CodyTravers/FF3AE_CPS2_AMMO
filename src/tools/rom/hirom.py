"""HiROM address layer for Final Fight 3 (USA): CPU address <-> file offset, and readers.

FF3 is a 3 MB (24 Mbit) HiROM FastROM cart. HiROM maps 64 KB of ROM per bank:
  banks $C0-$FF (and $40-$7D): the whole bank, offset = (bank & $3F) * $10000 + addr
  banks $00-$3F and $80-$BF:   addr $8000-$FFFF only, same offset (the low half is system/WRAM)
A 3 MB image covers banks $C0-$EF (and $00-$2F / $80-$AF upper halves, $40-$6F). Banks $F0-$FF, $30-$3F,
$B0-$BF and $70-$7D are mirrors whose contents depend on the cart's decoding (Mesen maps every one of them onto
$200000-$200FFF); FF3 never reads them (captures: tools/mesen/explore.lua romread.tsv), so off() refuses them
rather than guess. tools/mesen/explore.lua's probe.tsv checks off() against Mesen's own mapping.
"""
import hashlib
import os

SIZE = 3 * 1024 * 1024
SHA1 = "09d542fbb06dcafec26602bdc626bcdaf56b23cb"
DEFAULT = os.path.join(os.path.dirname(__file__), "..", "..", "rom", "ff3.sfc")


def load(path=DEFAULT, check=True):
    data = open(path, "rb").read()
    if check:
        h = hashlib.sha1(data).hexdigest()
        if len(data) != SIZE or h != SHA1:
            raise SystemExit(f"{path}: not Final Fight 3 (USA) ({len(data)} bytes, sha1 {h})")
    return data


def off(addr):
    """File offset of a 24-bit CPU address, or None if it maps no ROM."""
    bank, a = addr >> 16 & 0xFF, addr & 0xFFFF
    if 0x7E <= bank <= 0x7F:
        return None
    if (bank & 0x40) == 0 and a < 0x8000:      # $00-$3F / $80-$BF low halves: not ROM
        return None
    o = (bank & 0x3F) << 16 | a
    return o if o < SIZE else None              # mirror banks: not used by the game


def cpu(o, bank_base=0xC0):
    """Canonical CPU address of a file offset ($C0-$EF)."""
    return (bank_base + (o >> 16)) << 16 | (o & 0xFFFF)


class Rom:
    def __init__(self, path=DEFAULT, check=True):
        self.b = load(path, check)

    def u8(self, a):
        return self.b[off(a)]

    def u16(self, a):
        o = off(a)
        return self.b[o] | self.b[o + 1] << 8

    def u24(self, a):
        o = off(a)
        return self.b[o] | self.b[o + 1] << 8 | self.b[o + 2] << 16

    def bytes(self, a, n):
        o = off(a)
        return self.b[o:o + n]
