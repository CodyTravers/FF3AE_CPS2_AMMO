"""Summary of a cart read map (ff3_check -reads: one bit a cart byte, OR'd over runs) against the linked ranges.

usage: python3 -I cart_reads.py <read map> [cart_ranges.txt] [-bank XX ...] [-gap n]
Per bank: the bytes read, the 4 KB pages they touch, the bytes linked; the reads outside the linked ranges (the
first ones listed); -bank: that bank's read runs (runs closer than -gap bytes, default 16, as one).
"""
import sys


def runs(bits, lo, hi, gap):
    out, start, last = [], None, None
    for o in range(lo, hi):
        if bits(o):
            if start is not None and o - last > gap:
                out.append((start, last + 1))
                start = None
            if start is None:
                start = o
            last = o
    if start is not None:
        out.append((start, last + 1))
    return out


def main():
    args = sys.argv[1:]
    m = open(args.pop(0), "rb").read()
    linked = set()
    ranges = []
    banks, gap = [], 16
    while args:
        a = args.pop(0)
        if a == "-bank":
            banks.append(int(args.pop(0), 16) & 0x3F)
        elif a == "-gap":
            gap = int(args.pop(0))
        else:
            for line in open(a):
                if line.startswith("#") or len(line.split()) < 2:
                    continue
                lo, hi = (int(v, 16) for v in line.split()[:2])
                ranges.append((lo, hi))
    lk = bytearray(len(m))
    for lo, hi in ranges:
        for a in range(lo, hi):
            o = (a >> 16 & 0x3F) << 16 | (a & 0xFFFF)
            lk[o >> 3] |= 1 << (o & 7)
            linked.add(o >> 16)

    def bit(o):
        return m[o >> 3] >> (o & 7) & 1

    total = outside = 0
    first = []
    print("bank   read  pages  linked")
    for b in range(len(m) * 8 >> 16):
        lo = b << 16
        n = sum(bin(v).count("1") for v in m[lo >> 3:(lo + 0x10000) >> 3])
        nl = sum(bin(v).count("1") for v in lk[lo >> 3:(lo + 0x10000) >> 3])
        if not n and not nl:
            continue
        pages = sum(1 for p in range(16) if any(m[(lo + p * 4096) >> 3:(lo + p * 4096 + 4096) >> 3]))
        out = sum(bin(m[i] & ~lk[i] & 0xFF).count("1") for i in range(lo >> 3, (lo + 0x10000) >> 3))
        total += n
        outside += out
        if out and len(first) < 8:
            first += [o for o in range(lo, lo + 0x10000) if bit(o) and not lk[o >> 3] >> (o & 7) & 1][:8 - len(first)]
        print(f"${0xC0 + b:02X} {n:6d} {pages:5d}  {nl:6d}" + (f"  OUTSIDE {out}" if out else ""))
    print(f"read {total} bytes; outside the linked ranges {outside}" +
          (": " + " ".join(f"{0xC00000 | o:06x}" for o in first) if first else ""))
    for b in banks:
        print(f"${0xC0 + b:02X} read runs (gap {gap}):")
        for s, e in runs(bit, b << 16, (b + 1) << 16, gap):
            print(f"  {0xC00000 | s:06x}-{0xC00000 | e:06x} ({e - s})")
    return 1 if outside else 0


if __name__ == "__main__":
    sys.exit(main())
