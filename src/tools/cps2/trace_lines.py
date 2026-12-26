"""A trace profile by outer function (inlined code counted in its caller) and by source line, from a -g build.
usage: python3 -I trace_lines.py <trace.txt> <game.elf> [top N]"""
import collections
import subprocess
import sys

sys.path.insert(0, __import__("os").path.dirname(__file__))
from trace_profile import weight  # noqa: E402


def main(trace, elf, top=25):
    cyc = collections.Counter()
    total = 0
    for line in open(trace):
        if len(line) > 8 and line[6] == ":":
            try:
                pc = int(line[:6], 16)
            except ValueError:
                continue
            w = weight(line[8:].strip())
            cyc[pc] += w
            total += w
    pcs = sorted(cyc)
    out = subprocess.run(["m68k-linux-gnu-addr2line", "-f", "-i", "-a", "-e", elf] + [hex(p) for p in pcs],
                         capture_output=True, text=True).stdout.splitlines()
    outer, lines = collections.Counter(), collections.Counter()
    i = 0
    frames = total / 197000
    while i < len(out):
        pc = int(out[i], 16)
        i += 1
        chain = []
        while i < len(out) and not out[i].startswith("0x"):
            chain.append((out[i], out[i + 1].split("/")[-1]))
            i += 2
        outer[chain[-1][0]] += cyc[pc]
        lines[chain[0][0] + " " + chain[0][1] + " <- " + chain[-1][0]] += cyc[pc]
    print(f"{frames:.2f} frames")
    for k, v in outer.most_common(top):
        print(f"{v / frames / 197:6.1f} per mille/frame  {k}")
    print("--- lines")
    for k, v in lines.most_common(top):
        print(f"{v / frames / 197:6.1f}  {k}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2], *(int(x) for x in sys.argv[3:4]))
