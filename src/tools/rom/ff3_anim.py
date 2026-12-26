"""Animation and AI script scanner: which characters, animations and AI scripts use which script ops.

The characters' data (table $C1:0000, 6 bytes by id 1-$2D: the data pointer, the graphics base): +6 the animation
table (3 bytes an animation: its script), +15 the AI data (4 levels' pointers by +01 bits 6-7). Animation scripts run
in $C0:7AEA (ops $C0:7B39); AI scripts in $C0:5E7F (ops $C0:5F10, op n = entry n - 1). AI scripts are reached from
a level's data: [+0C] (the plan table: script pointers from +$100, 3 bytes each; the start scripts by +96 and the
attacks by the bytes at +$80-+$FF, + 3) and [+09] (the escape scripts: pointers from +$102 by the table's bytes);
the stage walk-ins from each area's table ($C3:4000 + area * 16 - 13: +6 the table, scripts by +AA, 1-based).

Each script is walked down every path (the ops' lengths and jumps below, read from the 65816 code and the C port in
game/engine/script.c / ai.c). An animation table's length is not stored: entries are read while they point into
the cart and lie below the lowest script seen; a walk that meets a byte that is no op is reported ('bad').
usage: ff3_anim.py [--ops 0b,2b,...] [--ai 12,13] [--dump]
Output stays outside git (derived from the cart).
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hirom  # noqa: E402

# animation ops: op -> (fallthrough length or None, [24-bit jump target operand offsets], extra)
# extra: 'tbl' (b1-b3 a table of 16 script pointers), 'jt4' (4 targets at 1, 4, 7, 10)
A = {}
def _a(ops, n, j=(), x=None):
    for o in ops:
        A[o] = (n, list(j), x)
_a([0x04, 0x0e, 0x12, 0x13, 0x14, 0x15, 0x17, 0x18, 0x1a, 0x1d, 0x22, 0x2b, 0x33, 0x38, 0x39, 0x3f, 0x47, 0x4a, 0x62,
    0x6a, 0x6d, 0x77, 0x7a], 1)
_a([0x0a, 0x0b, 0x0c, 0x0d, 0x11, 0x1e, 0x28, 0x2a, 0x2d, 0x32, 0x34, 0x35, 0x36, 0x3a, 0x3c, 0x3d, 0x43, 0x45, 0x4b,
    0x4f, 0x50, 0x53, 0x54, 0x55, 0x58, 0x5c, 0x5d, 0x5e, 0x5f, 0x67, 0x6c, 0x6e, 0x6f, 0x70, 0x73, 0x78, 0x79, 0x7b,
    0x7c], 2)
_a([0x10, 0x20, 0x21, 0x29, 0x2c, 0x3e, 0x41, 0x42, 0x48, 0x49, 0x5b, 0x60, 0x65, 0x72], 3)
_a([0x2e, 0x37, 0x40, 0x44, 0x5a, 0x74, 0x75, 0x24, 0x57], 4)
_a([0x01, 0x08, 0x0f, 0x26, 0x52, 0x4e], 5)
_a([0x30, 0x63, 0x69, 0x3b], 6)
_a([0x02, 0x16, 0x1c, 0x31, 0x61], 7)
_a([0x19, 0x2f, 0x51, 0x59, 0x46], 9)
_a([0x1f], 10)
_a([0x09], 13)
_a([0x27, 0x56], 14)
_a([0x76], 15)
_a([0x25, 0x71], 1)            # $25: 1 or the object ends; $71 below
_a([0x03, 0x1b, 0x05, 0x06], None)   # start an animation (of the same table) / back 5 / the object ends
_a([0x07], None, [1])
_a([0x23, 0x4c], 4, [1])
_a([0x66], 5, [2])
_a([0x68], 6, [3])
_a([0x4d], 0x15, [0x12])
_a([0x64], 4, x="tbl")
_a([0x6b], 0x0d, x="jt4")
_a([0x71], None, x="jt4")
_a([0x00], None, x="trap")     # the table's entry 0 is the error text: BRK, the cart hangs
assert sorted(A) == list(range(0x7d)), sorted(set(range(0x7d)) - set(A))

# AI ops (op n): length or None, jump operand offsets
AI = {0x01: (7, []), 0x02: (4, []), 0x03: (2, []), 0x04: (5, []), 0x05: (6, [3]), 0x06: (1, []), 0x07: (5, []),
      0x08: (7, []), 0x09: (None, [1]), 0x0A: (7, [4]), 0x0B: (1, []), 0x0C: (7, []), 0x0D: (2, []), 0x0E: (3, []),
      0x0F: (3, []), 0x10: (2, []), 0x11: (2, []), 0x12: (7, []), 0x13: (1, []), 0x14: (1, []), 0x15: (1, []),
      0x16: (2, []), 0x17: (5, []), 0x18: (1, [])}

R = hirom.load()


def b(a):
    o = hirom.off(a)
    return None if o is None else R[o]


def p24(a):
    return b(a) | b(a + 1) << 8 | b(a + 2) << 16


def ok(p):
    return 0xC0 <= p >> 16 <= 0xEF


def walk(start, table, seen, hits, who):
    """every path of one script from start (table: A or AI); hits[op] gets (who, address)"""
    todo = [start]
    bad = []
    while todo:
        p = todo.pop()
        while ok(p) and p not in seen:
            seen.add(p)
            op = b(p)
            if table is AI and op == 0:
                break                                  # the AI script's end
            if table is AI and op == 0x04 and b(p + 1) == 0xFF and b(p + 2) == 0xFF:
                hits.setdefault(op, []).append((who, p))
                break                                  # a pad held for $FFFF frames: the walk-in's last op
            if op not in table:
                bad.append((who, p, op))
                break
            hits.setdefault(op, []).append((who, p))
            if table is A:
                n, js, x = A[op]
            else:
                n, js = AI[op]; x = None
            for j in js:
                todo.append(p24(p + j))
            if x == "tbl":                             # (on past it only when an entry is 0)
                t = p24(p + 1)
                qs = [p24(t + 3 * k) for k in range(16)]
                todo += [q for q in qs if q and ok(q)]
                if all(qs):
                    break
            elif x == "jt4":
                for k in range(4):
                    todo.append(p24(p + 1 + 3 * k))
            if n is None:
                break
            p += n
    return bad


def chars():
    out = []
    for i in range(0x2D):
        d = p24(0xC10000 + 6 * i)
        if ok(d):
            out.append((i + 1, d))
    return out


def anim_table(t):
    """the animation table's entries: read while they point into the cart and below the lowest one"""
    ents = []
    lo = 0xFFFFFF
    a = t
    while a < lo:
        p = p24(a)
        if not ok(p):
            if p == 0:
                ents.append(None); a += 3; continue
            break
        ents.append(p)
        if p > t:
            lo = min(lo, p)
        a += 3
    return ents


def ai_scripts(data):
    """the AI script starts a level's data reaches: (where, pointer)"""
    out = []
    pl = p24(data + 0x0C)
    if ok(pl):
        idx = set(range(3))
        for k in range(0x80):
            v = b(pl + 0x80 + k)
            if v is not None:
                idx.add(v + 3)
        for i in range(max(idx) + 1):
            q = p24(pl + 0x100 + 3 * i)
            if ok(q):
                out.append((f"plan+{i:02x}", q))
    es = p24(data + 0x09)
    if ok(es):
        idx = set()
        for k in range(2, 0x102):
            v = b(es + k)
            if v is not None:
                idx.add(v)
        for v in sorted(idx):
            if v:
                q = p24(es + 0x102 + 3 * (v - 1))
                if ok(q):
                    out.append((f"esc{v:02x}", q))
    return out


def main():
    args = sys.argv[1:]
    want = [int(x, 16) for x in args[args.index("--ops") + 1].split(",")] if "--ops" in args else \
        [0x00, 0x0B, 0x2B, 0x3A, 0x3B, 0x46, 0x4C, 0x60, 0x6E, 0x78, 0x7A]
    want_ai = [int(x, 16) for x in args[args.index("--ai") + 1].split(",")] if "--ai" in args else [0x12, 0x13]
    # the held poses: entries $17 and $1B-$24 of every table are 7-byte pose records for $C0:8512 (op $1F / $46
    # byte 7, op $2F bytes 6 / 8 name them in the held object's table), not scripts: checked here to be one shared
    # record or a packed run 7 bytes apart; any other entry pointing at one of them is a pose too (props' $1A)
    POSE = [0x17] + list(range(0x1B, 0x25))
    seen, hits, bad, pose = set(), {}, [], set()
    for cid, d in chars():
        t = p24(d + 6)
        if not ok(t):
            continue
        ents = anim_table(t)
        pp = sorted({ents[k] for k in POSE if k < len(ents) and ents[k]})
        if len(pp) > 1 and any(b2 - a2 != 7 for a2, b2 in zip(pp, pp[1:])):
            print(f"id{cid:02x}: pose entries not a 7-byte run:", " ".join(f"{x:06x}" for x in pp))
        for k, p in enumerate(ents):
            if p and p in pp:
                pose.add(k)
            elif p:
                bad += walk(p, A, seen, hits, f"id{cid:02x} anim{k:02x}")
    for op, offs in ((0x1F, (7,)), (0x46, (7,)), (0x2F, (6, 8))):   # the poses the scripts name
        named = {b(p + i) for _, p in hits.get(op, []) for i in offs} - {0xFF}
        if named - set(POSE):
            print(f"op {op:02x} names poses outside $17 / $1B-$24:", " ".join(f"{k:02x}" for k in sorted(named - set(POSE))))
    print(f"animation scripts: {len(seen)} op bytes walked, {sum(len(v) for v in hits.values())} ops")
    for op in want:
        h = hits.get(op, [])
        print(f"anim op {op:02x}: {len(h)} uses")
        for who, p in h[:40]:
            print(f"   {p:06x} {who}: " + " ".join(f"{b(p + i):02x}" for i in range(max(1, A[op][0] or 1))))
    if bad:
        print(f"{len(bad)} walks met a byte that is no op:", " ".join(f"{o}@{p:06x}={v:02x}" for o, p, v in bad[:20]))
    # AI
    seen2, hits2, bad2 = set(), {}, []
    for cid, d in chars():
        lv = p24(d + 15)
        if not ok(lv):
            continue
        for k in range(4):
            data = p24(lv + 3 * k)
            if not ok(data):
                continue
            for where, q in ai_scripts(data):
                bad2 += walk(q, AI, seen2, hits2, f"id{cid:02x} L{k} {where}")
    walkins = 0
    for area in range(1, 0x40):
        x = (area - 1) * 16 + 3
        t = p24(0xC34006 + x)
        if not ok(t):
            continue
        for i, q in enumerate(anim_table(t)):         # (the same layout: pointers, then the scripts)
            if q:
                walkins += 1
                bad2 += walk(q, AI, seen2, hits2, f"area{area:02x} walk{i + 1}")
    print(f"AI scripts: {len(seen2)} op bytes walked ({walkins} walk-in entries), "
          f"{sum(len(v) for v in hits2.values())} ops")
    for op in want_ai:
        h = hits2.get(op, [])
        print(f"AI op {op:02x}: {len(h)} uses")
        for who, p in h[:40]:
            print(f"   {p:06x} {who}: " + " ".join(f"{b(p + i):02x}" for i in range(AI[op][0] or 1)))
    if bad2:
        print(f"{len(bad2)} AI walks met a byte that is no op:", " ".join(f"{o}@{p:06x}={v:02x}" for o, p, v in bad2[:20]))
    if "--dump" in args:
        print("anim op counts:", " ".join(f"{k:02x}:{len(v)}" for k, v in sorted(hits.items())))
        print("AI op counts:", " ".join(f"{k:02x}:{len(v)}" for k, v in sorted(hits2.items())))


if __name__ == "__main__":
    main()
