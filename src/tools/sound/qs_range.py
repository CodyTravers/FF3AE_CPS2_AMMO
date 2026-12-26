#!/usr/bin/env python3
"""The static check (906c5d0's): replays the QSound register writes MAME logged (tools/sound/qs_play.lua, LOGW=1:
emulated time, register, value) through a model of QSound's voice update (MAME qsoundhle.cpp qsound_voice::update:
the sample at the current address, then address += rate in 4.12, and back by the loop length when at or past the
end; address and end signed 16-bit) and counts the output samples a voice plays at a non-zero volume from outside its
sample: below the start written at its key-on or at / past its end, or in another bank than the one set with it.
The old key-on order (the start before the new end) played the data below the new sample: 677,898 such samples in
906c5d0's run; 0 is the pass.

Each write is taken at the output sample of its emulated time (24,038.46 Hz); between writes a voice moves in closed
form (sample by sample only when it is out of its range or its rate outruns its loop). Measurement only.

usage: qs_range.py <qswrites.tsv> [--from s] [--to s]
"""
import argparse
import sys

QS_RATE = 60e6 / 2 / 1248


def s16(v):
    return v - 0x10000 if v & 0x8000 else v


class Voice:
    def __init__(self):
        self.bank = self.addr = self.phase = self.rate = self.loop = self.end = self.vol = 0
        self.lo, self.lobank = None, None      # the start and bank at the last start write

    def pos(self):
        return (self.addr << 12) | (self.phase >> 4)

    def setpos(self, p):
        p = max(-0x8000000, min(0x7FFFFFF, p))
        self.addr = s16((p >> 12) & 0xFFFF)
        self.phase = (p << 4) & 0xFFFF

    def bad(self):
        return self.lo is not None and (self.addr < self.lo or self.addr >= s16(self.end) or self.bank != self.lobank)

    def run(self, n):
        """n output samples; returns how many were read out of range at a non-zero volume."""
        if self.lo is None:
            return 0
        bad, spin = 0, 0
        end, L, r = s16(self.end), s16(self.loop), self.rate
        E, LL = end << 12, L << 12
        while n > 0:
            p = self.pos()
            inr = self.lo <= (p >> 12) < end and self.bank == self.lobank
            if inr and 0 < r < LL and end - L >= self.lo:
                # in range and it stays there: closed form up to the next write
                tot = p + n * r
                self.setpos(tot if tot < E else (E - LL) + (tot - (E - LL)) % LL)
                return bad
            if not inr:
                if self.vol:
                    bad += 1
                else:
                    spin += 1
                    if spin > 4096:          # silent and lost: not counted until its next key-on
                        self.lo = None
                        return bad
            p += r
            if (p >> 12) >= end:
                p -= LL
            self.setpos(p)
            n -= 1
        return bad


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('log')
    ap.add_argument('--from', dest='t0', type=float, default=0)
    ap.add_argument('--to', dest='t1', type=float, default=1e9)
    a = ap.parse_args()
    v = [Voice() for _ in range(16)]
    now, total, bad_ch, writes = None, 0, [0] * 16, 0
    for line in open(a.log):
        if line.startswith('time') or not line.strip():
            continue
        t, reg, val = line.split()
        t, reg, val = float(t), int(reg), int(val)
        n = int(t * QS_RATE)
        if now is None:
            now = n
        if n > now:
            for c in range(16):
                b = v[c].run(n - now)
                if a.t0 <= t <= a.t1:
                    bad_ch[c] += b
                    total += b
            now = n
        writes += 1
        if reg < 0x80:
            c, k = reg >> 3, reg & 7
            if k == 0:
                v[(c + 1) & 15].bank = val & 0x7FFF
            elif k == 1:
                v[c].addr, v[c].lo, v[c].lobank = s16(val), s16(val), v[c].bank
            elif k == 2:
                v[c].rate = val
            elif k == 3:
                v[c].phase = val
            elif k == 4:
                v[c].loop = val
            elif k == 5:
                v[c].end = val
            elif k == 6:
                v[c].vol = s16(val)
    print(f'{writes} writes over {now / QS_RATE if now else 0:.1f} s; samples played out of their range: {total} '
          f'(per channel {bad_ch})')
    sys.exit(1 if total else 0)


if __name__ == '__main__':
    main()
