"""A cycle-exact profile of the CPS-2 game by game frame, from a MAME trace with each line's total cycles
(mame_play.lua TRACE_AT / TRACE_LIST with TRACE_CYC=1). A game frame runs from play's frame start to the next (its
idle loop left out: play_pcs.py finds both PCs); each instruction is charged the cycles to the next one.
usage: python3 -I trace_frames.py <trace.txt> <game.elf (a -g build of the same program)> [-each [n]] [-frames a,b,..]
       [-min per mille] [-top n]
  -each: one line a frame (its work in per mille of a vertical blank, 197,860 cycles, and its n biggest functions);
  else the profile of the frames chosen (-frames, or those of -min per mille or more; default all) by outer function
  (inlined code counted in its caller), innermost function, and line."""
import collections
import os
import subprocess
import sys

FRAME = 197860


def frames_of(path, start, idle):
    frames = [collections.Counter()]
    prev = None
    for line in open(path, errors="replace"):
        p = line.split(None, 2)
        if len(p) < 2 or not p[0].isdigit() or len(p[1]) != 7 or p[1][6] != ":":
            continue
        tot, pc = int(p[0]), int(p[1][:6], 16)
        if prev is not None and 0 < tot - prev[1] < 400:
            prev[2][prev[0]] += tot - prev[1]
        if pc == start:
            frames.append(collections.Counter())
        if idle[0] <= pc <= idle[1]:
            prev = None
            continue
        prev = (pc, tot, frames[-1])
    return frames[1:-1]                               # (the first and the last are cut by the trace's ends)


def where(elf, pcs):
    out = {}
    pcs = sorted(pcs)
    for k in range(0, len(pcs), 4000):
        r = subprocess.run(["m68k-linux-gnu-addr2line", "-f", "-i", "-a", "-e", elf] + [hex(x) for x in pcs[k:k + 4000]],
                           capture_output=True, text=True).stdout.splitlines()
        i = 0
        while i < len(r):
            pc = int(r[i], 16)
            i += 1
            chain = []
            while i < len(r) and not r[i].startswith("0x"):
                chain.append((r[i], r[i + 1].split("/")[-1]))
                i += 2
            out[pc] = chain or [("?", "?")]
    return out


def main():
    a = sys.argv[1:]
    trace, elf = a[0], a[1]
    opt = lambda k, d: a[a.index(k) + 1] if k in a and a.index(k) + 1 < len(a) else d
    pcs = subprocess.run([sys.executable, "-I", os.path.join(os.path.dirname(os.path.abspath(__file__)), "play_pcs.py"), elf],
                         capture_output=True, text=True).stdout.strip()
    start, idle = (int(x, 16) for x in pcs.split(","))
    frames = frames_of(trace, start, (idle, start - 2))
    at = where(elf, set().union(*frames) if frames else set())
    if "-each" in a:
        n = int(opt("-each", "6")) if opt("-each", "6").isdigit() else 6
        for k, fr in enumerate(frames):
            by = collections.Counter()
            for pc, c in fr.items():
                by[at[pc][-1][0]] += c
            top = " ".join(f"{f}:{v * 1000 // FRAME}" for f, v in by.most_common(n))
            print(f"{k:3d} {sum(fr.values()) * 1000 // FRAME:5d}  {top}")
        return
    if "-frames" in a:
        sel = [frames[int(x)] for x in opt("-frames", "").split(",")]
    else:
        mn = int(opt("-min", "0"))
        sel = [f for f in frames if sum(f.values()) * 1000 // FRAME >= mn]
    nf = max(1, len(sel))
    outer, inner, lines = collections.Counter(), collections.Counter(), collections.Counter()
    for fr in sel:
        for pc, c in fr.items():
            ch = at[pc]
            outer[ch[-1][0]] += c
            inner[ch[0][0]] += c
            lines[f"{ch[0][1]} {ch[0][0]} <- {ch[-1][0]}"] += c
    tot = sum(outer.values())
    print(f"{len(sel)} frames, {tot / nf:.0f} cycles a frame = {tot / nf * 1000 / FRAME:.1f} per mille")
    top = int(opt("-top", "40"))
    for title, c in (("outer", outer), ("inner", inner), ("lines", lines)):
        print("---", title)
        for name, v in c.most_common(top):
            print(f"{v / nf * 1000 / FRAME:6.1f}  {name}")


main()
