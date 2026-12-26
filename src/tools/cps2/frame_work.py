"""Each game frame's own work from mame_play.lua's frames.tsv (FRAME_BP: S at play's frame start, E at its idle loop's
entry, each with the CPU's total cycles), in per mille of a vertical blank (197,860 cycles): the count over 1000 (the
frames that overran on their own; the meter's 1000 also counts the frames after one, which start late), over 950 /
900, the 99th percentile, the most. A frame that runs into the next (no idle between) ends at the next S. The first
30 game frames and an area change (over 3000: it runs inside play's frame) are left out.
usage: python3 -I frame_work.py <frames.tsv> [-tops n min]   (-tops: the n biggest over min, with their MAME frame)"""
import sys

V = 197860


def work(path):
    w, s = [], None
    for line in open(path):
        k, v = line.split()
        v = int(v)
        if k == "S":
            if s is not None:
                w.append((s, (v - s) * 1000 / V))
            s = v
        elif s is not None:
            w.append((s, (v - s) * 1000 / V))
            s = None
    return [x for x in w[30:] if x[1] < 3000]


def main():
    w = work(sys.argv[1])
    if "-tops" in sys.argv:
        k = sys.argv.index("-tops")
        n, mn = int(sys.argv[k + 1]), float(sys.argv[k + 2])
        for s, x in sorted(sorted((x for x in w if x[1] > mn), key=lambda x: -x[1])[:n]):
            print(f"mame {s / V:8.1f}  {x:6.0f}")
        return
    v = sorted(x for _, x in w)
    n = len(v)
    if not n:
        print("no frames")
        return
    o = sum(1 for x in v if x > 1000)
    print(f"{n} frames: mean {sum(v) / n:.1f}, over 1000 {o} ({100 * o / n:.2f}%), over 950 {sum(1 for x in v if x > 950)}, "
          f"over 900 {sum(1 for x in v if x > 900)}, p99 {v[int(n * .99)]:.0f}, most {v[-1]:.0f}")


main()
