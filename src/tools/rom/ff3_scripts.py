"""Load-script reader (interpreter $C0:E0FA; ops in ff3_blocks.py). parse(rom, addr) -> list of ops, stops at 'E'
or at a byte that is no op. usage: ff3_scripts.py <hex addr>... | --all (every script start found from the 'M' ops)"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hirom  # noqa: E402

def parse(rom, a, limit=200):
    o = hirom.off(a); ops = []
    while len(ops) < limit:
        c = chr(rom[o]); p = o
        if c == "B":
            pk = []; o += 1
            while rom[o] | rom[o + 1] << 8:
                pk.append((rom[o] | rom[o + 1] << 8, rom[o + 2])); o += 3
            o += 2; ops.append(("B", hirom.cpu(p), pk))
        elif c == "R":
            ops.append(("R", hirom.cpu(p))); o += 1
        elif c == "C":
            src = rom[o+1] | rom[o+2] << 8 | rom[o+3] << 16; n = rom[o+4] | rom[o+5] << 8; idx = rom[o+6]
            ops.append(("C", hirom.cpu(p), src, n, idx)); o += 10   # + the work RAM copy's address (2) and bank (1)
        elif c == "M":
            src = rom[o+1] | rom[o+2] << 8 | rom[o+3] << 16; dst = rom[o+4] | rom[o+5] << 8 | rom[o+6] << 16
            ops.append(("M", hirom.cpu(p), src, dst)); o += 7
        elif c == "D":
            src = rom[o+1] | rom[o+2] << 8 | rom[o+3] << 16; v = rom[o+4] | rom[o+5] << 8; n = rom[o+6] | rom[o+7] << 8
            ops.append(("D", hirom.cpu(p), src, v, n)); o += 8
        elif c == "E":
            ops.append(("E", hirom.cpu(p))); break
        else:
            ops.append(("?", hirom.cpu(p), rom[o])); break
    return ops

def fmt(op):
    k = op[0]
    if k == "M": return f"{op[1]:06x} M {op[2]:06x} -> {op[3]:06x}"
    if k == "D": return f"{op[1]:06x} D {op[2]:06x} -> vram {op[3]:04x} ({op[3]*2:05x} B) size {op[4]}"
    if k == "C": return f"{op[1]:06x} C {op[2]:06x} size {op[3]} -> cgram {op[4]}"
    if k == "B": return f"{op[1]:06x} B " + " ".join(f"{a:04x}={v:02x}" for a, v in op[2])
    if k == "?": return f"{op[1]:06x} ? {op[2]:02x}"
    return f"{op[1]:06x} {k}"

if __name__ == "__main__":
    rom = hirom.load()
    for a in sys.argv[1:]:
        for op in parse(rom, int(a, 16)): print(fmt(op))
        print()
