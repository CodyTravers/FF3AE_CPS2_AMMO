"""FF3's graphics/data decompressor, $C0:E81D (jump table entry $C0:E024), rewritten from the 65816 code.

Calling convention (direct page $1E04): source pointer $1E04-$1E06 (24-bit), destination $1E07-$1E09 (16-bit
address, bank byte). The load-script op 'M' ($C0:E248) fills both from the script and calls it.

Stream at the source:
  +0        one byte the routine skips (the routine starts with Y = 1)
  +1, +2    16-bit token count N (little-endian): N >> 3 full groups of 8 tokens, then N & 7 tokens
  then, per group, a flag byte read LSB first:
    1: a literal byte, copied to the destination
    0: a back-reference, two bytes b0 b1 (and b2):
         distance = (b0 | (b1 & $0F) << 8) + 1        (bytes back from the current destination)
         if b1 >> 4: length = (b1 >> 4) + 2           (3..17)
         else:       length = b2 + $12                (18..273), b2 is a third byte
       copied with a self-written MVN at $00:1E12 (MVN bank,bank / RTL), byte by byte, so overlaps repeat.
Edge: when N > 0 and the low byte of N >> 3 is 0, the 65816 code's 8-bit counter test at $C0:E850 skips the
first group test and runs on stale state; unpack() refuses such a stream (none occurs in the cart's load scripts).
"""


class UnpackError(Exception):
    pass


def unpack(rom_bytes, off, limit=0x20000):
    """Decompress the stream at file offset `off`. Returns (data, consumed bytes)."""
    b = rom_bytes
    n = b[off + 1] | b[off + 2] << 8
    groups, rest = n >> 3, n & 7
    if n and (groups & 0xFF) == 0:
        raise UnpackError(f"token count {n:#x}: group count low byte 0 (stale-counter path)")
    y = off + 3
    out = bytearray()
    flags = bits = 0
    for t in range(n):
        if t % 8 == 0:
            flags = b[y]; y += 1
        bit = flags & 1
        flags >>= 1
        if bit:
            out.append(b[y]); y += 1
        else:
            b0, b1 = b[y], b[y + 1]
            dist = (b0 | (b1 & 0x0F) << 8) + 1
            if b1 >> 4:
                ln = (b1 >> 4) + 2
                y += 2
            else:
                ln = b[y + 2] + 0x12
                y += 3
            src = len(out) - dist
            if src < 0:
                raise UnpackError(f"distance {dist} before the start at token {t}")
            for i in range(ln):
                out.append(out[src + i])
        if len(out) > limit:
            raise UnpackError("output over the limit")
    return bytes(out), y - off


if __name__ == "__main__":
    import sys
    import os
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import hirom
    rom = hirom.load(sys.argv[1] if len(sys.argv) > 2 else hirom.DEFAULT)
    a = int(sys.argv[-1], 16)
    d, used = unpack(rom, hirom.off(a))
    print(f"{a:06x}: {used} bytes -> {len(d)} bytes")
