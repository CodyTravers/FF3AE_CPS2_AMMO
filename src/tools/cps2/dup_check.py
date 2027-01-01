"""Checks the duplicates' colours in a MAME run (tools/cps2/mame_play.lua PALLOG=n: pallog.tsv) against the cart's.

Each logged frame: the seats in play (+00 bit 0; P3's slot $1C00) with their characters, and the sprite palettes 0, 1
and 16 as made (P1's line, P2's line, P3's palette; main.c sprite_palettes). Each seat's palette is matched against its
character's three sets (tools/cps2/player_pals.py, as main.c pal_word shows them), or called "black" (every pen
black, or the seat scripted, +00 bit 3: a stage's end or a cutscene, the sprite palettes cleared or pen 1 of P3's
taken by a scene's gradient) or "other" (a palette the engine loaded in
its place: an effect's; its frames listed). Checked:
  - copies of one character in play at once show different sets (two "other"s at once are listed, not failed);
  - a seat's set does not change while it plays on (in play in every logged frame between: no swap);
  - every pen outside the character's costume pens is the cart's (the first set's) in every set shown: the hair,
    the skin and the face as the SNES has them (but Lucia's eyes, in her clothes' blue ramp, and Dean's pupil and a jaw line,
    in his trousers' pens 11 / 12: player_pals.py).
usage: python3 -I dup_check.py <cart> <pallog.tsv> [...]   (exit 1 on a failure)
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "rom"))
import hirom  # noqa: E402
import player_pals as P  # noqa: E402


def cps_word(w):
    """main.c pal_word: the CPS-2 word for a SNES BGR555 word"""
    return 0xF000 | ((w >> 1) & 15) << 8 | ((w >> 6) & 15) << 4 | ((w >> 11) & 15)


def main():
    rom = hirom.load(sys.argv[1])
    pals = P.palettes(rom, log=lambda *a: None)
    sets = {c: [[cps_word(w) for w in pals[c][v][1:16]] + [0] for v in range(3)] for c in pals}
    bad = 0
    for path in [a for a in sys.argv[2:] if a != "-v"]:
        seen = {}                    # seat: (character, set, frame) at its last logged frame in play
        story, last = [], {}         # each seat's (character, set) as it changes: frame, seat, what
        stats = {"frames": 0, "dup": 0, "other": 0, "black": 0}
        others = []
        shown = set()
        for line in open(path):
            f = line.rstrip("\n").split("\t")
            if len(f) < 7:
                continue
            frame = int(f[0])
            st = [tuple(int(x, 16) for x in f[1 + k].split()) for k in range(3)]
            pl = [[int(x, 16) for x in f[4 + k].split()] for k in range(3)]
            stats["frames"] += 1
            now = {}
            for k in range(3):
                live, c = st[k][0] & 1, st[k][1] & 0x3F
                if not live or not 1 <= c <= 4:
                    seen.pop(k, None)
                    continue
                v = next((v for v in range(3) if pl[k] == sets[c][v]), None)
                if v is None:
                    black = all(w == 0xF000 for w in pl[k][:15]) or (st[k][0] & 0x08) != 0   # (scripted)
                    stats["black" if black else "other"] += 1
                    if not black:
                        others.append(f"{frame}:P{k + 1}")
                    now[k] = (c, "black" if black else None)
                    continue
                # (by construction a set's non-costume pens are the first's: checked here on what the CPS-2 shows)
                for i in range(15):
                    if i + 1 not in P.COSTUME[c] and pl[k][i] != sets[c][0][i]:
                        print(f"{path}: frame {frame}: seat {k + 1} ({P.NAMES[c]}) pen {i + 1} not the cart's")
                        bad += 1
                now[k] = (c, v)
                shown.add((c, v))
                if k in seen and seen[k][0] == c and seen[k][1] not in (None, "black") and seen[k][1] != v:
                    print(f"{path}: frame {frame}: seat {k + 1} ({P.NAMES[c]}) changed from set {seen[k][1]} to {v} "
                          f"while in play (last seen at {seen[k][2]})")
                    bad += 1
                seen[k] = (c, v, frame)
            for k in range(3):
                what = f"{P.NAMES[now[k][0]]} {now[k][1] if now[k][1] is not None else 'other'}" if k in now else "out"
                if last.get(k, "out") != what:
                    story.append(f"{frame}:P{k + 1} {what}")
                    last[k] = what
            for c in range(1, 5):
                ks = [k for k in now if now[k][0] == c]
                if len(ks) < 2:
                    continue
                stats["dup"] += 1
                vs = [now[k][1] for k in ks if now[k][1] not in (None, "black")]
                if len(vs) != len(set(vs)):
                    print(f"{path}: frame {frame}: {P.NAMES[c]} copies (seats {[k + 1 for k in ks]}) in one set {vs}")
                    bad += 1
        if "-v" in sys.argv[2:] or len(story) <= 40:
            print(f"{path}: " + ", ".join(story))
        else:
            print(f"{path}: {len(story)} changes (-v: all); first: " + ", ".join(story[:30]))
        print(f"{path}: {stats['frames']} frames, {stats['dup']} with copies of a character in play, "
              f"{stats['black']} seat palettes black or scripted (scenes), {stats['other']} not a set (an effect's"
              f"{': ' + ' '.join(others[:20]) if others else ''}); sets shown: "
              + ", ".join(f"{P.NAMES[c]} {v}" for c, v in sorted(shown)))
    print("DUP CHECK " + ("PASS" if not bad else f"FAILED ({bad})"))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
