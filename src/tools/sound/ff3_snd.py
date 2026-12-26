#!/usr/bin/env python3
"""FF3's SNES sound data read from the cart (Milestone 0 sound proof).

FF3 does NOT use FF2's Capcom driver (FF2AE tools/m5/capsnes_seq.py). Its SPC700 driver is another
build: 12 tracks shared by 4 sound slots with dynamic voice allocation, a sequence format with notes
at $80-$D9 and commands at $DA-$FF (tools/sound/ff3_seq.py), and the samples loaded per stage.

What the 65816 does (bank $CC, read with tools/re/dis65816.py on the x8 trace):
  - boot ($CC:0030): uploads $1300 bytes from $CC:0500 to ARAM $0700 (the driver) through the IPL
    transfer at $CC:0366 (X = count, Y = ARAM address, long pointer at dp $00).
  - stage load ($CC:009C, A = set number 1-$3E): the sound bank at $CC:1800 ("MELD" header) has
      +$04 set count,     +$06 set table    (16-byte entries; +$04 -> list of item numbers, $FF ends)
      +$08 item count,    +$0A item table   (16 bytes: +$02 size, +$04 offset, +$06 bank offset,
                                             +$0A -> list of the item's sample numbers, $FF ends)
      +$0C sample count,  +$0E sample table (16 bytes: +$01 bit 7 = no data (record only), +$02 size,
                                             +$04 offset, +$06 bank offset, +$08 the 6-byte
                                             instrument record, +$0E loop offset)
    (offsets are relative to $CC:1800, bank offsets added to its bank). Items (songs and effects)
    go to ARAM from $1D00 in set order, each preceded by its sample list translated to slot numbers
    (first use allocates the next slot) and $FF; then the samples in slot order. Tables: sample
    directory (slot: start, loop) at $1A00, instrument records (6 bytes: SRCN = slot, ADSR1, ADSR2,
    GAIN, pitch offset 16-bit LE in 1/256 semitone) at $1B00, item addresses at $1C80.
  - The rebuilt ARAM equals a Mesen state's ARAM at stage 1 (captures/stage1_9700.mss) on every byte
    the upload writes (set 4: 45,246 of 45,484 bytes from $0700; the rest are the driver's own
    variables and the unwritten gaps $1AA0-$1AFF, $1BF0-$1C7F): check_aram().

Stage 1 is set 4; its item 1 (ROM item 11) is the stage 1 music.

BRR decoding and the ADSR model come from FF2AE (tools/m5/snes_dsp.py and capsnes_seq.py, same
authors, GPL), adapted.

usage: ff3_snd.py sets                      list the sets and their items
       ff3_snd.py aram <set> <out.bin>      ARAM rebuilt from the cart
       ff3_snd.py check <set> <state.ram>   compare with a Mesen state's ARAM (proof only)
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'rom'))
import hirom  # noqa: E402

DRIVER_SRC, DRIVER_ARAM, DRIVER_LEN = 0xCC0500, 0x0700, 0x1300
BANK = 0xCC1800
ITEM_ARAM = 0x1D00
DIR_ARAM, INS_ARAM, ITEMTAB_ARAM = 0x1A00, 0x1B00, 0x1C80
STAGE1_SET = 4
# driver tables (ARAM addresses inside the driver image; read, never stored)
PAN_TAB = 0x1786      # 21 attenuation offsets by pan position 0-20 (10 = centre)
VOL_TAB = 0x179B      # 128 DSP volumes by attenuation 0-127
TUNE_BASE = 0x00C9    # $7A/$7B at init ($0FD8): added to every pitch (1/256 semitone)


class Rom:
    def __init__(self, path=hirom.DEFAULT):
        self.r = hirom.load(path)

    def rd(self, a, n):
        o = hirom.off(a)
        return self.r[o:o + n]

    def b(self, a):
        return self.r[hirom.off(a)]

    def w(self, a):
        o = hirom.off(a)
        return self.r[o] | self.r[o + 1] << 8

    def ptr(self, e):
        return BANK + self.w(e + 4) + (self.b(e + 6) << 16)

    def lst(self, a):
        out = []
        while self.b(a) != 0xFF:
            out.append(self.b(a))
            a += 1
        return out

    def set_items(self, n):
        e = BANK + self.w(BANK + 6) + 16 * (n - 1)
        return self.lst(BANK + self.w(e + 4))

    def item(self, i):
        e = BANK + self.w(BANK + 0x0A) + 16 * i
        return {'size': self.w(e + 2), 'ptr': self.ptr(e), 'samples': self.lst(BANK + self.w(e + 0x0A))}

    def sample(self, s):
        e = BANK + self.w(BANK + 0x0E) + 16 * s
        return {'nodata': bool(self.b(e + 1) & 0x80), 'size': self.w(e + 2), 'ptr': self.ptr(e),
                'rec': self.rd(e + 8, 6), 'loop': self.w(e + 0x0E)}

    def driver(self):
        return self.rd(DRIVER_SRC, DRIVER_LEN)


def build_aram(rom, setn):
    """The ARAM after the boot upload and the stage load of set `setn` (as $CC:0030 and
    $CC:009C write it). Returns (ram, info): info has items (ARAM address per item slot),
    slots (global sample number per slot), end (first free byte)."""
    ram = bytearray(0x10000)
    ram[DRIVER_ARAM:DRIVER_ARAM + DRIVER_LEN] = rom.driver()
    dirt = bytearray(b'\xff' * 0xA0)
    ins = bytearray(b'\xff' * 0xF0)
    itab = bytearray(b'\xff' * 0x80)
    a = ITEM_ARAM
    alloc = {}
    items = []
    for k, it in enumerate(rom.set_items(setn)):
        d = rom.item(it)
        itab[2 * k:2 * k + 2] = struct.pack('<H', a)
        lst = []
        for s in d['samples']:
            if s not in alloc:
                alloc[s] = len(alloc)
            lst.append(alloc[s])
        lst.append(0xFF)
        items.append({'rom_item': it, 'aram': a})
        ram[a:a + len(lst)] = bytes(lst)
        a += len(lst)
        ram[a:a + d['size']] = rom.rd(d['ptr'], d['size'])
        a += d['size']
    slots = [None] * len(alloc)
    for s, slot in sorted(alloc.items(), key=lambda t: t[1]):
        slots[slot] = s
        d = rom.sample(s)
        rec = bytearray(d['rec'])
        if not d['nodata']:
            rec[0] = slot
            ram[a:a + d['size']] = rom.rd(d['ptr'], d['size'])
            dirt[4 * slot:4 * slot + 4] = struct.pack('<HH', a, a + d['loop'])
            a += d['size']
        ins[6 * slot:6 * slot + 6] = rec
    ram[DIR_ARAM:DIR_ARAM + 0xA0] = dirt
    ram[INS_ARAM:INS_ARAM + 0xF0] = ins
    ram[ITEMTAB_ARAM:ITEMTAB_ARAM + 0x80] = itab
    return bytes(ram), {'items': items, 'slots': slots, 'end': a}


def instrument(ram, n):
    """Instrument record n ($1B00 + 6n) with its sample's directory entry."""
    a = INS_ARAM + 6 * n
    srcn, a1, a2, g = ram[a:a + 4]
    pitch = struct.unpack_from('<h', ram, a + 4)[0]
    start, loop = struct.unpack_from('<HH', ram, DIR_ARAM + 4 * srcn)
    return {'n': n, 'srcn': srcn, 'adsr1': a1, 'adsr2': a2, 'gain': g, 'pitch': pitch,
            'sample': start, 'loop': loop}


def dsp_pitch(semis):
    """The driver's pitch value (semitones; key + instrument offset + tune + TUNE_BASE / 256) as the
    DSP's pitch register ($1627: $4000 at 168 semitones, 12 per octave)."""
    return 0x4000 * 2 ** ((semis - 168) / 12)


# ---- BRR (from FF2AE tools/m5/snes_dsp.py _brr_block, adapted) ----
def brr_block(ram, a, p1, p2, out):
    hdr = ram[a]
    sh, flt = hdr >> 4, (hdr >> 2) & 3
    for i in range(16):
        byte = ram[a + 1 + (i >> 1)]
        nib = (byte >> 4) if not i & 1 else (byte & 15)
        if nib >= 8:
            nib -= 16
        s = (nib << sh) >> 1 if sh <= 12 else (-2048 if nib < 0 else 0)
        if flt == 1:
            s += p1 + ((-p1) >> 4)
        elif flt == 2:
            s += (p1 << 1) + ((-((p1 << 1) + p1)) >> 5) - p2 + (p2 >> 4)
        elif flt == 3:
            s += (p1 << 1) + ((-(p1 + (p1 << 2) + (p1 << 3))) >> 6) - p2 + (((p2 << 1) + p2) >> 4)
        s = max(-32768, min(32767, s))
        s = (s << 1) & 0xFFFF
        s = (s - 0x10000 if s >= 0x8000 else s) >> 1
        p2, p1 = p1, s
        out.append(s)
    return p1, p2, hdr


def brr_decode(ram, start, loop, passes=2):
    """Decodes a sample as the S-DSP reads it. Returns (pcm, loop_index or None). A looped sample
    is decoded for `passes` loop passes with the filter history carried over (FF2AE's finding: a
    loop whose first block filters decodes differently on the first pass); the last pass is the
    body to repeat, so pcm[loop_index:] loops cleanly."""
    pcm, p1, p2 = [], 0, 0
    a = start
    pass_start = None
    done = 0
    for _ in range(20000):
        p1, p2, hdr = brr_block(ram, a, p1, p2, pcm)
        if hdr & 1:
            if not hdr & 2:
                return pcm, None
            if done == passes:
                return pcm, pass_start
            done += 1
            pass_start = len(pcm)
            a = loop
        else:
            a += 9
    raise ValueError(f'BRR at ${start:04X}: no end block')


def check_aram(ram, state):
    diff = [i for i in range(DRIVER_ARAM, len(ram)) if ram[i] != state[i]]
    return diff


def main():
    a = sys.argv[1:]
    rom = Rom()
    if a[0] == 'sets':
        for n in range(1, rom.w(BANK + 4) + 1):
            print(n, rom.set_items(n))
    elif a[0] == 'aram':
        ram, info = build_aram(rom, int(a[1]))
        open(a[2], 'wb').write(ram)
        print(f"set {a[1]}: {len(info['items'])} items, {len(info['slots'])} sample slots, "
              f"end ${info['end']:04X}")
    elif a[0] == 'check':
        ram, info = build_aram(rom, int(a[1]))
        st = open(a[2], 'rb').read()
        d = [i for i in range(DRIVER_ARAM, info['end']) if ram[i] != st[i]]
        gaps = [i for i in d if not (0x1AA0 <= i < 0x1B00 or 0x1BF0 <= i < 0x1C80)]
        print(f"{info['end'] - DRIVER_ARAM - len(d)} of {info['end'] - DRIVER_ARAM} bytes equal; "
              f"outside the unwritten gaps {len(gaps)} differ: "
              + ' '.join(f'${i:04X}' for i in gaps))


if __name__ == '__main__':
    main()
