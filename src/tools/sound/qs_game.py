#!/usr/bin/env python3
"""The CPS-2 game's sound data (build time, from the cart only; output in out/, never committed): every item
(song or effect) of every sound set of the cart's sound bank, converted by qs_song.build into the Z80 ROM with the
game's player (tools/sound/z80/qsgame.c) and one QSound sample image.

Sets: FF3 loads one sound set at a time (the SNES driver's whole ARAM: its songs, its effects and their samples):
per stage area (the area header's first byte, snd_command 1 / 2), the round clear ($2F), the cutscenes ($2E), the
endings ($25 / $26), the shell's screens, the scripts' music ops and the option menu's sound test (any set). All of
them are packed (default --sets all), so whatever set the game asks for plays.

Items are shared between sets (the effects are the same ROM items in nearly every set): a ROM item is converted
once per distinct set of instruments it resolves to, keyed by the instruments' records and BRR data in the order
the item first uses them (ROM items 12, 20, 55, 70 name sample slots whose numbers differ between sets, but they
resolve to the same samples in every set: 77 items for the 77 ROM items).

Z80 ROM (region-shaped, as tools/cps2/pack_ddsom.py packs it): $0000-$7FFF the fixed ROM (the player, then from
the first $100 boundary after it the directory, its address at $0070, the LFO's half-sine (128 bytes,
computed, its address at $0072), then the items that fit), from file offset
$10000 the 16 KB banks the player maps at $8000-$BFFF ($D003; 14 banks are loaded: region $10000-$47FFF). Each
item lies whole in the fixed ROM or in one bank (an item over 16 KB must fit the fixed ROM: stage 1's song).
Directory: "QG", set count, item count; per item its address (word, 0 = none) and bank ($FF = fixed); per set a
word: its list (item count, then an item number per sound number, $FF = none). An item's header byte 3 is 1 when
the item sets its own slot transpose ($DE): the effect commands' transpose (their high byte) is then not applied.

Effects that play through the driver's direct key-on ($DA $02 / $DA $03, e.g. the hits) are decoded as notes by
ff3_seq. An item with no notes (ROM item 0: no tracks) gets no data.
usage: qs_game.py <player .ihx> <out dir> [--sets all | 4,5,47] [--mix 1.4]
"""
import argparse
import hashlib
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ff3_seq as sq  # noqa: E402
import ff3_snd as fs  # noqa: E402
import qs_song as qs  # noqa: E402

TOP = 0x8000
SINE_LEN = 128                        # the LFO's half-sine (the driver's $1532 reads its own at ARAM $181B)
BANK0, BANK_SIZE, BANKS = 0x10000, 0x4000, 14
FIXED = 0xFF


def brr_bytes(ram, a):
    """A BRR sample's bytes in ARAM, its end block included."""
    s = a
    while not ram[a] & 1:
        a += 9
    return bytes(ram[s:a + 9])


def item_key(ram, it, song):
    """What the item sounds like in this set: the ROM item and its instruments (record, sample data, loop) in the
    order the item first uses them."""
    seen, key = [], [it]
    for tr in song['tracks']:
        for n in (tr['notes'] if tr else []):
            if n['ins'] is not None and n['ins'] not in seen:
                seen.append(n['ins'])
    for i in seen:
        ins = fs.instrument(ram, i)
        h = hashlib.sha1(brr_bytes(ram, ins['sample'])).hexdigest()[:16]
        key.append((ins['adsr1'], ins['adsr2'], ins['gain'], ins['pitch'], h, ins['loop'] - ins['sample']))
    return tuple(key)


def own_transpose(song):
    return any(e[0] == 'strans' for tr in song['tracks'] if tr for e in tr['slot_ev'])


def check_samples(blob, base, qlen):
    """Every instrument of an item inside the sample image, start < end, the end register within the start's 32 KB
    half (QSound's address and end are signed 16-bit) and the loop inside the sample: no voice can run outside its
    sample (the static of the key-on order bug)."""
    ntr = blob[2]
    ins_t, rates_t = struct.unpack_from('<HH', blob, 6)
    n = (rates_t - ins_t) // 10        # an upper bound: the envelopes follow the table; stop at the first env
    env0 = None
    for k in range(n):
        o = ins_t - base + 10 * k
        if env0 is not None and o >= env0:
            break
        bank, start, loop_len, end, env = struct.unpack_from('<HHHHH', blob, o)
        env0 = env - base if env0 is None else min(env0, env - base)
        bank &= 0x7FFF
        assert start < end, (k, start, end)
        assert start >> 15 == end >> 15, (k, start, end)   # the end register too (0x8000 would read negative)
        assert (bank << 16) + end <= qlen, (k, bank, end, qlen)
        assert 0 < loop_len <= end - start, (k, loop_len, start, end)
    return ntr


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('ihx')
    ap.add_argument('out')
    ap.add_argument('--sets', default='all')
    ap.add_argument('--mix', type=float, default=1.4)
    a = ap.parse_args()
    rom = fs.Rom()
    nsets = rom.w(fs.BANK + 4)
    sets = list(range(1, nsets + 1)) if a.sets == 'all' else [int(x, 0) for x in a.sets.split(',')]
    z80 = bytearray(qs.ihx_to_bin(a.ihx))
    code_end = max(i for i in range(TOP) if z80[i] != 0xFF) + 1
    BASE = (code_end + 0xFF) & ~0xFF          # the directory after the player (the player reads it from $0070)

    # each (set, sound number) to a converted item, keyed by what it sounds like
    keys, where, lists, src = {}, {}, {}, {}
    for s in sets:
        ram, _ = fs.build_aram(rom, s)
        lst = []
        for n, it in enumerate(rom.set_items(s), 1):
            song = sq.decode(ram, n)
            k = item_key(ram, it, song)
            if k not in keys:
                keys[k] = len(keys)
                src[keys[k]] = (s, n, it, own_transpose(song))
            lst.append(keys[k])
        lists[s] = lst
    # pass 1: sizes (the samples placed in the image once; the cache keeps them where they are in pass 2)
    qimg, cache = bytearray(), {}
    size, log = {}, {}
    rams = {}

    def build(i, base):
        s, n, it, _ = src[i]
        if s not in rams:
            rams.clear()
            rams[s] = fs.build_aram(rom, s)[0]
        return qs.build(s, n, a.mix, base=base, qimg=qimg, cache=cache, ram=rams[s], fx=True)
    for i in sorted(src, key=lambda i: src[i][0]):
        blob, _, info = build(i, 0x8000)
        notes = sum(info['streams'])
        size[i] = len(blob) if notes else 0
        log[i] = (notes, info['tempo'])
    qlen = len(qimg)
    # placement: the directory, then the fixed ROM's room (largest first), then the banks (first fit, largest first)
    nitems = len(src)
    dir_len = 4 + 3 * nitems + 2 * nsets + sum(1 + len(lists[s]) for s in sets)
    free_fixed = TOP - (BASE + dir_len + SINE_LEN)
    place = {}
    banks = [0] * BANKS
    for i in sorted(src, key=lambda i: -size[i]):
        if not size[i]:
            continue
        if size[i] <= free_fixed:
            place[i] = (FIXED, TOP - free_fixed)
            free_fixed -= size[i]
            continue
        if size[i] > BANK_SIZE:
            raise SystemExit(f"item {i} ({size[i]} bytes) fits neither the fixed ROM nor a bank")
        b = next((b for b in range(BANKS) if banks[b] + size[i] <= BANK_SIZE), None)
        if b is None:
            raise SystemExit("sound data over the Z80's 14 banks")
        place[i] = (b, 0x8000 + banks[b])
        banks[b] += size[i]
    # pass 2: each item at its address
    nb = max([b + 1 for b in range(BANKS) if banks[b]] or [0])
    img = bytearray(z80[:TOP]) + bytes(BANK0 - TOP) + bytes(BANK_SIZE * nb)
    for i in sorted(src, key=lambda i: src[i][0]):
        if i not in place:
            continue
        b, addr = place[i]
        blob, _, _ = build(i, addr)
        blob = bytearray(blob)
        assert len(blob) == size[i]
        blob[3] = 1 if src[i][3] else 0
        try:
            check_samples(blob, addr, len(qimg))
        except AssertionError as e:
            raise SystemExit(f"item {i} {src[i]}: {e}")
        o = addr if b == FIXED else BANK0 + b * BANK_SIZE + addr - 0x8000
        img[o:o + len(blob)] = blob
    assert len(qimg) == qlen, "pass 2 placed new samples"
    d = bytearray(b'QG') + bytes([nsets, nitems])
    for i in range(nitems):
        b, addr = place.get(i, (FIXED, 0))
        d += struct.pack('<HB', addr, b)
    lst_at = BASE + len(d) + 2 * nsets
    tabs, lsts = bytearray(), bytearray()
    for s in range(1, nsets + 1):
        if s not in lists:
            tabs += struct.pack('<H', 0)
            continue
        tabs += struct.pack('<H', lst_at + len(lsts))
        lsts += bytes([len(lists[s])] + lists[s])
    d += tabs + lsts
    assert len(d) == dir_len - sum(1 + len(lists[s]) for s in sets) + len(lsts)
    assert BASE + len(d) <= TOP - sum(size[i] for i in place if place[i][0] == FIXED)
    img[BASE:BASE + len(d)] = d
    # the LFO's half-sine after the directory: round(128 sin(pi i / 128)), computed here (equal to the driver's
    # table at ARAM $181B, which ff3_seq's LFO notes describe)
    sine_at = BASE + len(d)
    assert sine_at + SINE_LEN <= TOP - sum(size[i] for i in place if place[i][0] == FIXED)
    img[sine_at:sine_at + SINE_LEN] = bytes(int(math.floor(128 * math.sin(math.pi * i / 128) + 0.5))
                                            for i in range(SINE_LEN))
    assert img[0x70:0x74] == b'\xff' * 4
    img[0x70:0x72] = struct.pack('<H', BASE)
    img[0x72:0x74] = struct.pack('<H', sine_at)
    if len(qimg) > 0x400000:
        raise SystemExit(f"QSound image {len(qimg)} bytes: over the 4 MB of ddsom's qsound region")
    os.makedirs(a.out, exist_ok=True)
    open(os.path.join(a.out, 'z80.bin'), 'wb').write(img)
    open(os.path.join(a.out, 'qsound.bin'), 'wb').write(qimg)
    fixed_used = sum(size[i] for i in place if place[i][0] == FIXED)
    with open(os.path.join(a.out, 'map.txt'), 'w') as f:
        f.write(f"player $0000-${code_end:04X}; directory ${BASE:04X} ({len(d)} bytes, {len(sets)} sets, {nitems} "
                f"items); fixed ROM items {fixed_used} bytes (to ${TOP - free_fixed:04X}); banks {nb} of {BANKS} "
                f"({sum(banks)} bytes: {', '.join(str(x) for x in banks[:nb])}); QSound image {len(qimg)} bytes\n")
        for i in range(nitems):
            s, n, it, own = src[i]
            b, addr = place.get(i, (None, 0))
            users = [f"{s2}.{k}" for s2 in sets for k, j in enumerate(lists[s2], 1) if j == i]
            where = 'none (no notes)' if b is None else f"{'fixed' if b == FIXED else f'bank {b}'} ${addr:04X}"
            f.write(f"item {i}: ROM item {it} (first set {s} sound {n}) {where} {size[i]} bytes, {log[i][0]} events, "
                    f"tempo {log[i][1]}{', own transpose' if own else ''}; sets.sounds {len(users)}: "
                    f"{' '.join(users[:6])}{' ...' if len(users) > 6 else ''}\n")
    print(open(os.path.join(a.out, 'map.txt')).read().splitlines()[0])


if __name__ == '__main__':
    main()
