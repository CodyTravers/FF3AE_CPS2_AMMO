#!/usr/bin/env python3
"""Offline model of the QSound player (tools/sound/z80/qsplay.c) running the song data that qs_song.py builds: the
same byte code, tempo accumulator, gates, envelopes, slides and release, with each channel played as MAME's QSound HLE
plays it (no interpolation: the sample at the integer address; rate 4.12; end -> end - loop length; volume / $4000).
Stereo with a constant-power pan (QSound's own pan table is in the DSP ROM and not modelled). Measurement only: it
lets the song data be checked against the SNES original track by track without a MAME run, and MAME against it.

With --set n (and --sound k, default 1) it plays sound k of set n from the game's image (tools/sound/qs_game.py:
the directory at $0070, the item in the fixed ROM or in its bank, mapped at $8000 as the player maps it), with the
game player's ops (qsgame.c): the LFO (vibrato, tremolo) in the player's integer 10 ms steps, the echo sends and set-up,
and the echo as MAME's HLE runs it (a mono delay line of the set length, feedback / 16384 on the mean of the last
two outputs, each channel's output times its send / 16384 in; the output added to both sides here).

usage: qs_model.py <qs dir (z80.bin, qsound.bin)> <out.wav> [seconds] [--tracks 0,5] [--set n [--sound k]]
"""
import argparse
import struct
import wave

import numpy as np

QS_RATE = 60e6 / 2 / 1248
BLOB = 0x1000


def vib(r, o):
    """qsgame.c vib(): the rate moved by o / 256 semitone, from 8-bit products."""
    k = ((r >> 8) * 59 + (((r & 0xFF) * 59) >> 8)) >> 2
    a = abs(o) & 0xFF
    d = (k >> 8) * a + (((k & 0xFF) * a) >> 8)
    if o < 0:
        return r - d if r > d else 1
    return min(0xFFFF, r + d)


def trem(v, o):
    f = (abs(o) * 11) & 0xFF
    d = (v >> 8) * f + (((v & 0xFF) * f) >> 8)
    if o > 0:
        return v - d if v > d else 0
    return v + d


def run(z80, qimg, secs, keep=None, BLOB=BLOB, sine=None):
    rd16 = lambda a: z80[a] | z80[a + 1] << 8   # noqa: E731
    assert z80[BLOB:BLOB + 2] == b'QS'
    ntr, tempo, ins_t, rates_t = z80[BLOB + 2], rd16(BLOB + 4), rd16(BLOB + 6), rd16(BLOB + 8)
    q = np.frombuffer(qimg, np.int8).astype(float) * 256
    fr_n = int(secs * 250)
    spf = QS_RATE / 250
    out = np.zeros((int(fr_n * spf) + 1, 2))
    tr = []
    for c in range(ntr):
        tr.append(dict(pc=rd16(BLOB + 10 + 2 * c), loop=rd16(BLOB + 10 + 2 * ntr + 2 * c), active=True, on=False,
                       wait=0, gate=0, dw=24, dg=23, vol=200, ins=0, pan=16, slur=False, pnext=None, rel=0,
                       rate=0, slide=0, step=0, rate_to=0, env=None, envpos=0, lastvol=0,
                       addr=0, phase=0, start=0, end=0, loop_len=0, bank=0,
                       lfo=None, lfo_st=0, lfo_cnt=0, lfo_dep=0, lfo_ph=0, lfo_out=0, esend=0))
    acc = 0
    echo = {'fb': 0, 'len': 6, 'line': np.zeros(1024), 'pos': 0, 'last': 0.0}

    def key_on(t):
        a = ins_t + 10 * t['ins']
        t['bank'], t['start'], t['loop_len'], t['end'], env = (rd16(a + 2 * k) for k in range(5))
        t['bank'] &= 0x7FFF
        t['addr'], t['phase'] = t['start'], 0
        n = z80[env]
        t['env'] = list(z80[env + 1:env + 1 + n])
        t['envpos'], t['rel'], t['on'] = 0, 0, True
        t['lastvol'] = 0
        if t['lfo']:
            t['lfo_st'], t['lfo_cnt'], t['lfo_dep'], t['lfo_ph'], t['lfo_out'] = 2, t['lfo'][1], 0, 0, 0

    def key_off(t):
        if t['on']:
            t['on'], t['rel'] = False, 2

    def note(t, rate):
        t['wait'], t['gate'] = t['dw'], t['dg']
        if t['pnext']:
            frm, fr = t['pnext']
            t['pnext'] = None
            t['rate'], t['rate_to'] = frm, rate
            t['step'] = int((rate - frm) / fr)
            t['slide'] = fr
        else:
            t['rate'], t['slide'] = rate, 0
        if not (t['slur'] and t['on']):
            key_on(t)
        t['slur'] = False

    def events(t):
        p = t['pc']
        while True:
            b = z80[p]
            p += 1
            if b < 0xE0:
                note(t, rd16(rates_t + 2 * b))
                break
            if b == 0xE0:
                t['ins'] = z80[p]; p += 1
            elif b == 0xE1:
                t['wait'] = z80[p]; p += 1
                break
            elif b == 0xE2:
                t['pan'] = z80[p]; p += 1
            elif b == 0xE3:
                t['slur'] = True
            elif b == 0xE4:
                t['pnext'] = (rd16(p), z80[p + 2]); p += 3
            elif b == 0xE5:
                t['vol'] = z80[p]; p += 1
            elif b == 0xE6:
                t['dw'], t['dg'] = z80[p], z80[p + 1]; p += 2
            elif b == 0xE7:
                note(t, rd16(p)); p += 2
                break
            elif b == 0xE8:
                t['lfo'] = (z80[p], rd16(p + 1), rd16(p + 3), rd16(p + 5), z80[p + 7]); p += 8
                t['lfo_st'], t['lfo_out'] = 0, 0
            elif b == 0xE9:
                t['lfo'], t['lfo_st'], t['lfo_out'] = None, 0, 0
            elif b == 0xEA:
                t['esend'] = z80[p] << 6; p += 1
            elif b == 0xEB:
                fb = rd16(p)
                echo['fb'] = fb - 0x10000 if fb & 0x8000 else fb
                echo["len"] = max(0, min(0x7FF, rd16(p + 2)) - 0x554); p += 4
            elif b == 0xFE:
                p = t['loop']
            else:
                key_off(t)
                t['active'] = False
                break
        t['pc'] = p

    def lfo_step(t):
        mode, _, ramp, rate, dmax = t['lfo']
        if t['lfo_st'] == 2:
            t['lfo_cnt'] -= 1
            if t['lfo_cnt'] <= 0:
                t['lfo_st'] = 3
            return
        if t['lfo_st'] == 3:
            n = t['lfo_dep'] + ramp
            if n > 0xFFFF or (n >> 8) >= dmax:
                n = dmax << 8
                t['lfo_st'] = 4
            t['lfo_dep'] = n
        t['lfo_ph'] = (t['lfo_ph'] + rate) & 0xFFFF
        i = t['lfo_ph'] >> 8
        o = (sine[i & 0x7F] * (t['lfo_dep'] >> 8)) >> 8
        if i & 0x80:
            o = -o
        t['lfo_out'] = 2 * o if mode & 0x40 else o

    pos = 0.0
    lfo_acc = 0
    for f in range(fr_n):
        lfo_acc += 2
        lfo_tick = lfo_acc >= 5
        if lfo_tick:
            lfo_acc -= 5
        acc += tempo
        while acc >= 625:
            acc -= 625
            for t in tr:
                if not t['active']:
                    continue
                if t['gate']:
                    t['gate'] -= 1
                    if t['gate'] == 0:
                        key_off(t)
                if t['wait']:
                    t['wait'] -= 1
                    if t['wait']:
                        continue
                events(t)
        n0, n1 = int(pos), int(pos + spf)
        pos += spf
        ein = np.zeros(n1 - n0)
        for ci, t in enumerate(tr):
            if t['slide']:
                t['slide'] -= 1
                t['rate'] = (t['rate'] + t['step']) & 0xFFFF if t['slide'] else t['rate_to']
            if lfo_tick and t['lfo_st'] and (t['on'] or t['rel']):
                lfo_step(t)
            orate = vib(t['rate'], t['lfo_out']) if (t['lfo'] and t['lfo'][0] & 0x40 and t['lfo_out']) else t['rate']
            if t['on']:
                v = (t['vol'] * t['env'][t['envpos']]) >> 2
                if t['envpos'] + 1 < len(t['env']):
                    t['envpos'] += 1
                if t['lfo'] and t['lfo'][0] & 0x80 and t['lfo_out']:
                    v = trem(v, t['lfo_out'])
            elif t['rel']:
                t['rel'] -= 1
                v = t['lastvol'] >> 1 if t['rel'] else 0
            else:
                v = 0
            t['lastvol'] = v
            if v == 0 or (keep is not None and ci not in keep):
                # the channel still runs (its address moves) while silent
                pass
            n = n1 - n0
            if t['env'] is None:
                continue
            ph = (t['addr'] << 12) | (t['phase'] >> 4)
            idx = np.empty(n, np.int64)
            for k in range(n):
                idx[k] = ph >> 12
                ph += orate
                if (ph >> 12) >= t['end']:
                    ph -= t['loop_len'] << 12
            t['addr'], t['phase'] = ph >> 12, (ph << 4) & 0xFFFF
            if v == 0 or (keep is not None and ci not in keep):
                continue
            s = q[(t['bank'] << 16) + np.clip(idx, 0, 0xFFFF)] * v / 16384.0
            ang = t['pan'] / 32 * np.pi / 2
            out[n0:n1, 0] += s * np.cos(ang)
            out[n0:n1, 1] += s * np.sin(ang)
            if t['esend']:
                ein += s * t['esend'] / 16384.0
        # the echo (qsoundhle.cpp qsound_echo::apply), a block at a time: the line is longer than a frame
        L, n = echo['len'], n1 - n0
        if L > n:
            ix = (echo['pos'] + np.arange(n)) % L
            old = echo['line'][ix]
            last = np.concatenate([[echo['last']], old[:-1]])
            echo['last'] = old[-1]
            avg = (old + last) / 2
            echo['line'][ix] = ein + avg * echo['fb'] / 16384.0
            echo['pos'] = (echo['pos'] + n) % L
            out[n0:n1, 0] += avg * 0.7071
            out[n0:n1, 1] += avg * 0.7071
    return out / 32768.0


def game_item(img, setn, sound):
    """The game image's view with sound `sound` of set `setn` mapped as the player maps it: (64 KB, address)."""
    rd16 = lambda a: img[a] | img[a + 1] << 8   # noqa: E731
    d = rd16(0x70)
    assert img[d:d + 2] == b'QG'
    nsets, nitems = img[d + 2], img[d + 3]
    lst = rd16(d + 4 + 3 * nitems + 2 * (setn - 1))
    assert lst and 1 <= sound <= img[lst], 'no such set or sound'
    e = d + 4 + 3 * img[lst + sound]
    addr, bank = rd16(e), img[e + 2]
    assert addr, 'an empty item'
    z = bytearray(0x10000)
    z[:0x8000] = img[:0x8000]
    if bank != 0xFF:
        z[0x8000:0xC000] = img[0x10000 + 0x4000 * bank:0x14000 + 0x4000 * bank]
    return bytes(z), addr


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('qsdir')
    ap.add_argument('out')
    ap.add_argument('secs', type=float, nargs='?', default=30)
    ap.add_argument('--tracks')
    ap.add_argument('--set', type=lambda x: int(x, 0))
    ap.add_argument('--sound', type=int, default=1)
    a = ap.parse_args()
    z80 = open(a.qsdir + '/z80.bin', 'rb').read()
    qimg = open(a.qsdir + '/qsound.bin', 'rb').read()
    keep = None if not a.tracks else {int(x) for x in a.tracks.split(',')}
    blob, sine = BLOB, None
    if a.set is not None:
        sine = z80[(z80[0x72] | z80[0x73] << 8):][:128] if z80[0x72:0x74] != b'\xff\xff' else None
        z80, blob = game_item(z80, a.set, a.sound)
    y = run(z80, qimg, a.secs, keep, blob, sine)
    pk = np.abs(y).max()
    print(f'peak {20 * np.log10(pk + 1e-9):.1f} dBFS, RMS {20 * np.log10(np.sqrt((y ** 2).mean()) + 1e-9):.1f} dBFS')
    with wave.open(a.out, 'wb') as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(int(round(QS_RATE)))
        w.writeframes(np.clip(y * 32767, -32768, 32767).astype('<i2').tobytes())


if __name__ == '__main__':
    main()
