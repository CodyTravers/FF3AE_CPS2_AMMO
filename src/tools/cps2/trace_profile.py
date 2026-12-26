"""An exact profile of the CPS-2 game from a MAME debugger trace (mame_play.lua TRACE_AT): every traced 68000
instruction counted against the function holding its PC (m68k nm of the build's ELF), weighted by a rough cycle
cost by mnemonic (68000 timings: memory operands, multiply / divide, movem).
usage: python3 -I trace_profile.py <trace.txt> <game.elf> [top N]
"""
import subprocess
import sys
from bisect import bisect_right


def weight(ins):
    m = ins.split()[0] if ins.split() else ""
    base = m.split(".")[0]
    if base in ("divu", "divs"):
        return 140
    if base in ("mulu", "muls"):
        return 70
    if base == "movem":
        return 8 + 8 * 6
    w = 4
    ops = ins[len(m):]
    w += 4 * ops.count("(") + 8 * ops.count(".l") + 4 * ops.count("$")
    if base in ("jsr", "bsr", "rts", "jmp"):
        w += 12
    if m.endswith(".l"):
        w += 4
    return w


def main(trace, elf, top=40):
    syms = []
    out = subprocess.run(["m68k-linux-gnu-nm", "-n", elf], capture_output=True, text=True).stdout
    for line in out.splitlines():
        p = line.split()
        if len(p) == 3 and p[1] in "tTwW":
            syms.append((int(p[0], 16), p[2]))
    addrs = [a for a, _ in syms]
    cnt, cyc = {}, {}
    total = 0
    for line in open(trace):
        if len(line) < 8 or line[6] != ":":
            continue
        try:
            pc = int(line[:6], 16)
        except ValueError:
            continue
        i = bisect_right(addrs, pc) - 1
        name = syms[i][1] if i >= 0 else "?"
        w = weight(line[8:].strip())
        cnt[name] = cnt.get(name, 0) + 1
        cyc[name] = cyc.get(name, 0) + w
        total += w
    print(f"total ~{total} cycles ({total / 197000:.2f} frames of 197k)")
    for name in sorted(cyc, key=cyc.get, reverse=True)[:top]:
        print(f"{cyc[name] * 1000 // total:5d} per mille  {cyc[name]:8d} cyc {cnt[name]:7d} ins  {name}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2], *(int(x) for x in sys.argv[3:4]))
