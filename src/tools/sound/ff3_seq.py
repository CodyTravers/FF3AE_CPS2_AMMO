#!/usr/bin/env python3
"""Decoder for FF3's SNES sequence format (the driver at ARAM $0700, see tools/sound/ff3_snd.py).

Read from the driver's own code (SPC700 disassembly of the ARAM rebuilt from the cart; FF2AE's
tools/re/dis_spc700.py), not from any outside description. The format is NOT FF2's Capcom one.

Item (song or effect) in ARAM: sample-slot list ending $FF, a track count n, then n words, each a
pointer relative to the byte after it ($80xx = no track). Tracks are read at $0A8D / $0AC4:
  $00            end of track; inside a $FC call: end of the called block (repeat or return)
  $01-$7F        default length L in ticks (24 = a quarter note); init 24
  $80-$C7        note n = b - $80: key = n + $18 + transpose ($EA) + slot transpose ($DE);
                 it lasts L; then optional bytes: $01-$7F a new L, then $C8 = a tie of the new L
  $C8            rest (keys off a sounding note) for L
  $C9            re-strike the previous note with velocity offset ($DB), or a rest if $DB is 0
  $CA-$D9        drum note: instrument = (b - $CA + drum base ($E9)), played at key $3C
  $DA x ...      sub-command ($0EC7): 0 v (voice tag), 1 (pan off), 2 a b (direct key on/off),
                 3 (wait for the voice); the effects (hits and most common ones) are built from
                 these: $DA 02 a b (b != 0, $0F3E) keys note a (a note byte as $80-$D9, drums
                 included) on with velocity b ^ $7F and does not advance time (no length, no
                 gate, a rest does not key it off); $DA 02 a 00 keys it off ($0F72); $DA 03 sets
                 $11 bit 1: the track is not run ($0A4A) until its voice has gone silent ($160F),
                 i.e. a one-shot sample has played to its end
  $DB s          $C9's velocity (signed)
  $DC p          priority
  $DD a b        ADSR1 / ADSR2 override
  $DE s          slot transpose
  $DF [h] l      tempo (h < 4 optional high byte): per 10 ms step the counter loses tempo, a tick
                 per 250, so ticks/s = tempo * 100 / 250 = tempo * 0.4 (L 24: tempo = BPM)
  $E0 d          track volume + d
  $E1 v / $E2 t v    slot volume / fade
  $E3 v / $E4 t v    echo volume / fade (level $1C: attenuation $7F - v, EVOL at $1213)
  $E5 v / $E6 t v    echo pan / fade (level $1D: position v + 10, as $ED)
  $E7 a b c      echo setup ($113B: EDL a (at most 4), EFB b, FIR set c of 4 at $118E: set 0 is
                 $7F then zeros, a flat pass); the driver then waits 32 steps of 10 ms ($07)
  $E8 i          instrument (i < $40: index into the item's sample-slot list; else slot i & $3F)
  $E9 b          drum base
  $EA s          transpose
  $EB v          track volume (attenuation = $7F - v)
  $EC t v        track volume fade to v over 6 t of the track's ticks (below)
  $ED p          pan (position p + 10 of 0-20)
  $EE t p        pan fade (as $EC)
  $EF / $F0      echo on / off (the voice's EON bit, $15F4)
  $F1 c          tune in cents (signed)
  $F2 a b c d / $F3   vibrato on / off (the LFO below; $F3 and $F5 both stop it)
  $F4 a b c d / $F5   tremolo on / off
  $F6 a b        portamento parameters; $F7 / $F8 portamento on / off
  $F9 g          gate: key-off after duration * (g * 256 / 100) / 256 ticks (g = 99: 253/256)
  $FA / $FB      legato on (no key-off by the gate) / off
  $FC r16 c      call the block at r16, c times (it ends with $00)
  $FD c          loop start (c passes); $FE loop end
  $FF r16        jump (the song loop)
Levels ($13B9 set, $13CB fade, $134D run): a level (track attenuation, pan, ...) is a byte and a fraction.
A fade to v over t: step = (diff * 256 + $80) / t / 6 (16-bit, integer divisions, the sign put back after),
added once per tick of the track's slot (the $016C flag; $134D runs before the sequencer, so the n-th
step counts from the tick after the command) until the byte equals v. Level.
LFO ($F2 vibrato, $F4 tremolo; $11AE sets it up, $1483 runs it every 10 ms step, $1541 restarts it at
each key-on, i.e. not on a legato note): delay D = P(a + $4F, $BA) steps, then the depth (8.8) rises by
P($70 - b, $46) * d / 256 a step up to d, while the phase (16-bit) advances by P($70 - c, $46) a step;
out = (half-sine[phase bits 8-14] * depth >> 8), negated when phase bit 15 is set (the half-sine: 128
bytes at $181B, peak 128). Vibrato adds 2 * out to the pitch (1/256 semitone: d = 100 is 39 cents);
tremolo adds out to the attenuation. P(y, f) is the driver's pitch routine $1627 (semitone y, fraction
f / 256): drv_pitch.
Gate: duration d >= 2: key-off after (d * gate) >> 8 ticks (d - 1 when that equals d); init gate $FF.
Volume (DSP, $1213): attenuation = slot volume + track attenuation + velocity, max $7F; left
= VOL_TAB[PAN_TAB[pan] + att], right = VOL_TAB[PAN_TAB[20 - pan] + att] (tables in the driver).
Pitch: (key << 8) + instrument offset + tune + $C9, in 1/256 semitone (ff3_snd.dsp_pitch).

Output: JSON with, per track, the notes (t, dur, gate, key, ins, tune, vol, vel, pan, legato, echo,
porta [start offset, speed] or None, adsr override or None, lfo [mode $40 vibrato / $80 tremolo, a, b, c,
d] or None, vol_steps: [ticks after t, vol] where a fade changes the volume while the note sounds) and
the loop tick, plus tempo events; and a MIDI file (key as the note number).

usage: ff3_seq.py <aram.bin> <item slot (1-based sound number)> <out prefix> [--loops n]
"""
import json
import os
import struct
import sys
from collections import Counter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ff3_snd as fs  # noqa: E402

PPQN = 24
ARGS = {0xDB: 1, 0xDC: 1, 0xDD: 2, 0xDE: 1, 0xE0: 1, 0xE1: 1, 0xE2: 2, 0xE3: 1, 0xE4: 2, 0xE5: 1,
        0xE6: 2, 0xE7: 3, 0xE8: 1, 0xE9: 1, 0xEA: 1, 0xEB: 1, 0xEC: 2, 0xED: 1, 0xEE: 2, 0xEF: 0,
        0xF0: 0, 0xF1: 1, 0xF2: 4, 0xF3: 0, 0xF4: 4, 0xF5: 0, 0xF6: 2, 0xF7: 0, 0xF8: 0, 0xF9: 1,
        0xFA: 0, 0xFB: 0}


def s8(v):
    return v - 256 if v >= 128 else v


def drv_pitch(ram, y, f):
    """The driver's pitch routine $1627 (Y = semitone, A = fraction / 256), as it computes it: the
    note's 8 sub-steps from the tables at $1666 / $16C6 (base) and $1726 (slope), then shifted right
    by 14 - octave. Exact integers (the LFO's delays and steps are small counts)."""
    octave, note = y // 12, y % 12
    a = (f << 3) & 0xFF
    idx = (note << 3) | (f >> 5)
    v = ram[0x16C6 + idx] | ram[0x1666 + idx] << 8
    v += (ram[0x1726 + idx] * a) >> 8
    sh = 0x0E - octave
    if 0 < sh < 0x80:
        v >>= sh
    return v & 0xFFFF


class Level:
    """A driver level (a track's attenuation or pan): $13B9 set, $13CB fade, $134D's step per tick."""
    def __init__(self, v):
        self.v, self.frac, self.step, self.target, self.t = v & 0xFF, 0, 0, v & 0xFF, 0

    def run_to(self, tt):
        while self.t < tt:
            self.t += 1
            if self.step:
                f = self.frac + (self.step & 0xFF)
                self.frac = f & 0xFF
                self.v = (self.v + (self.step >> 8) + (f >> 8)) & 0xFF
                if self.v == self.target:
                    self.frac = self.step = 0

    def set(self, v):
        self.v = self.target = v & 0xFF
        self.frac = self.step = 0

    def fade(self, ticks, v):
        self.target = v & 0xFF
        diff = (self.target - self.v) & 0xFF
        if not diff:
            return                      # the driver keeps the old step ($13D2)
        x = (diff << 8) | 0x80
        neg = bool(diff & 0x80)
        if neg:
            x = (-x) & 0xFFFF
        q = x // max(1, ticks) // 6
        self.step = ((-q) & 0xFFFF) if neg else q

    def copy(self):
        c = Level(0)
        c.__dict__.update(self.__dict__)
        return c


def item_tracks(ram, slot):
    """Track start addresses of item `slot` (1-based, as the sound command numbers it)."""
    a = struct.unpack_from('<H', ram, fs.ITEMTAB_ARAM + 2 * (slot - 1))[0]
    base = a
    while ram[a] != 0xFF:
        a += 1
    lst = list(ram[base:a])
    a += 1
    n = ram[a]
    a += 1
    out = []
    for _ in range(n):
        w = struct.unpack_from('<H', ram, a)[0]
        a += 2
        out.append(None if (w >> 8) == 0x80 else (a + w) & 0xFFFF)
    return base, lst, out


def parse_track(ram, start, sl_list, max_ticks, stats, slot_state=None, me=0):
    """Walks one track as $0AC4 does. Returns notes, tempo events, loop tick, end tick, and the
    slot-wide settings it makes ($DE slot transpose, $E9 drum base: they live per sound slot, so a
    track sets them for all the slot's tracks). slot_state(name, t, me) gives their value at tick t
    for track me (decode's second pass)."""
    pc, t = start, 0
    slot_ev = []

    def slot_val(name):
        return slot_state(name, t, me) if slot_state else st[name]
    L, gate, legato = 24, 0xFF, False
    st = {'ins': None, 'trans': 0, 'strans': 0, 'tune': 0, 'vol': 0x7F, 'pan': 10, 'drum': 0,
          'c9vel': 0, 'echo': False, 'porta': False, 'pargs': (0, 0), 'adsr': None, 'lfo': None}
    stack = []           # [target, count, return pc or None]
    notes, tempos, other = [], [], []
    visited = {}
    loop_tick = None
    prev_note = None
    lev_vol, lev_pan = Level(0x7F - 0x7F), Level(10)   # attenuation, pan position + 10

    def ins_of(i):
        return sl_list[i] if i < 0x40 else i & 0x3F

    def rd():
        nonlocal pc
        v = ram[pc]
        pc = (pc + 1) & 0xFFFF
        return v

    def rel():
        nonlocal pc
        w = struct.unpack_from('<H', ram, pc)[0]
        pc = (pc + 2) & 0xFFFF
        return (pc + w) & 0xFFFF

    def vol_of(att):
        return 0 if att & 0x80 else 0x7F - att

    def vol_steps(lev, dur):
        """[ticks after the note's start, vol] where a fade running at the start changes the volume
        while the note sounds (the track's next event comes after the note, so nothing stops it)."""
        out, c = [], lev.copy()
        last = vol_of(c.v)
        for k in range(1, dur):
            if not c.step:
                break
            c.run_to(c.t + 1)
            if vol_of(c.v) != last:
                last = vol_of(c.v)
                out.append([k, last])
        return out

    def play(key, ins, vel, dur):
        g = dur if dur < 2 else (dur * gate) >> 8
        if dur >= 2 and g == dur:
            g -= 1
        if legato:
            g = dur
        pv = lev_pan.v
        notes.append({'t': t, 'dur': dur, 'gate': g, 'key': key, 'ins': ins, 'tune': st['tune'],
                      'vol': vol_of(lev_vol.v), 'vel': vel, 'pan': pv if pv < 0x80 else 10,
                      'legato': legato, 'echo': st['echo'],
                      'porta': list(st['pargs']) if st['porta'] else None, 'adsr': st['adsr'],
                      'lfo': list(st['lfo']) if st['lfo'] else None, 'vol_steps': vol_steps(lev_vol, dur)})

    direct = None        # the note a $DA 02 key-on started (its length is set when it stops)

    def direct_stop():
        """The direct note stops here: a key-off, the track's next note on the same voice, its end."""
        nonlocal direct
        if direct is not None:
            direct['dur'] = direct['gate'] = max(1, t - direct['t'])
            direct['vol_steps'] = vol_steps(direct.pop('_lev'), direct['dur'])
            direct = None

    def voice_ticks(n):
        """$DA 03: ticks until note n's voice is silent (the track runs again on the tick after). A
        one-shot plays its sample to the end at the note's pitch; a looped sample is cut at its key-off
        in practice (none of stage 1's effects wait on one): taken as one tick."""
        ins = fs.instrument(ram, n['ins'])
        pcm, li = fs.brr_decode(ram, ins['sample'], ins['loop'], passes=1)
        if li is not None:
            return 1
        s = n['key'] + ins['pitch'] / 256 + n['tune'] / 100 + fs.TUNE_BASE / 256
        secs = len(pcm) / (32000 * min(0x3FFF, fs.dsp_pitch(s)) / 4096)
        tps = (tempos[-1]['v'] if tempos else 120) * 0.4
        return int(secs * tps) + 1

    def length_after():
        """$0B4C: the note lasts the current L; a following $01-$7F sets a new L (for later
        notes), and a $C8 after that ties the new L on ($0B64 adds the new L to the old)."""
        nonlocal L, pc
        d = L
        b = ram[pc]
        if b and b < 0x80:
            L = b
            pc += 1
            b = ram[pc]
        if b == 0xC8:
            d += L
            pc += 1
        return d

    steps = 0
    while t < max_ticks and steps < 500000:
        steps += 1
        if not stack:
            visited.setdefault(pc, t)
        lev_vol.run_to(t)
        lev_pan.run_to(t)
        b = rd()
        stats[b if b >= 0x80 or b == 0 else 0x01] += 1
        if b == 0:
            if not stack:
                direct_stop()
                other.append({'t': t, 'k': 'end'})
                break
            top = stack[-1]
            top[1] -= 1
            if top[1] > 0:
                pc = top[0]
            else:
                pc = top[2] if top[2] is not None else 0
                stack.pop()
        elif b < 0x80:
            L = b
        elif b < 0xC8:
            direct_stop()
            n = b & 0x7F
            dur = length_after()
            prev_note = (n, st['ins'])
            key = n + 0x18 + st['trans'] + slot_val('strans')
            play(key, st['ins'], 0, dur)
            t += dur
        elif b == 0xC8:
            t += L
        elif b == 0xC9:
            if st['c9vel'] and prev_note is not None:
                dur = length_after()
                vel = max(0, -st['c9vel'])
                n, _ = prev_note
                play(n + 0x18 + st['trans'] + slot_val('strans'), st['ins'], vel, dur)
                t += dur
            else:
                t += L
        elif b < 0xDA:
            direct_stop()
            i = ins_of(b - 0xCA + slot_val('drum'))
            st['ins'] = i
            st['adsr'] = None
            dur = length_after()
            prev_note = None
            play(0x3C, i, 0, dur)
            notes[-1]['drum'] = True
            t += dur
        elif b == 0xDA:
            sub = rd()
            if sub == 0:
                rd()
            elif sub == 2:
                a_, v_ = rd(), rd()
                direct_stop()
                if v_:
                    n = a_ & 0x7F
                    if n < 0x4A:
                        play(n + 0x18 + st['trans'] + slot_val('strans'), st['ins'], v_ ^ 0x7F, 0)
                    else:
                        i = ins_of(n - 0x4A + slot_val('drum'))
                        st['ins'] = i
                        st['adsr'] = None
                        play(0x3C, i, v_ ^ 0x7F, 0)
                        notes[-1]['drum'] = True
                    notes[-1]['direct'] = True
                    notes[-1]['_lev'] = lev_vol.copy()
                    direct = notes[-1]
            elif sub == 3 and direct is not None and direct['ins'] is not None:
                t += voice_ticks(direct)
            other.append({'t': t, 'k': 'da', 'v': sub})
        elif b == 0xDF:
            v = rd()
            if v < 4:
                v = v << 8 | rd()
            tempos.append({'t': t, 'v': v})
        elif b <= 0xFB:
            args = [rd() for _ in range(ARGS[b])]
            if b == 0xDB:
                st['c9vel'] = s8(args[0])
            elif b == 0xDD:
                st['adsr'] = args
                other.append({'t': t, 'k': 'adsr', 'v': args})
            elif b == 0xDE:
                st['strans'] = s8(args[0])
                slot_ev.append(('strans', t, st['strans']))
            elif b == 0xE0:            # $0EA8: attenuation - d, a negative result taken as $7F
                a_ = (lev_vol.v - args[0]) & 0xFF
                lev_vol.set(0x7F if a_ & 0x80 else a_)
            elif b == 0xE8:
                st['ins'] = ins_of(args[0])
                st['adsr'] = None
            elif b == 0xE9:
                st['drum'] = args[0]
                slot_ev.append(('drum', t, args[0]))
            elif b == 0xEA:
                st['trans'] = s8(args[0])
            elif b == 0xEB:
                lev_vol.set(args[0] ^ 0x7F)
            elif b == 0xEC:
                lev_vol.fade(args[0], args[1] ^ 0x7F)
            elif b == 0xED:
                lev_pan.set(args[0] + 10)
            elif b == 0xEE:
                lev_pan.fade(args[0], args[1] + 10)
            elif b == 0xEF:
                st['echo'] = True
            elif b == 0xF0:
                st['echo'] = False
            elif b == 0xF1:
                st['tune'] = s8(args[0])
            elif b == 0xF6:
                st['pargs'] = (s8(args[0]), args[1])
            elif b == 0xF7:
                st['porta'] = True
            elif b == 0xF8:
                st['porta'] = False
            elif b == 0xF9:
                gate = (args[0] * 256) // 100 & 0xFF
            elif b == 0xFA:
                legato = True
            elif b == 0xFB:
                legato = False
            elif b in (0xF2, 0xF4):
                st['lfo'] = [0x40 if b == 0xF2 else 0x80] + args
            elif b in (0xF3, 0xF5):
                st['lfo'] = None
            if b in (0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xF2, 0xF4, 0xDC, 0xEC, 0xEE):
                other.append({'t': t, 'k': f'{b:02X}', 'v': args})
            elif b in (0xF3, 0xF5):
                other.append({'t': t, 'k': f'{b:02X}', 'v': []})
        elif b == 0xFC:
            dest = rel()
            c = rd()
            stack.append([dest, c, pc])
            pc = dest
        elif b == 0xFD:
            c = rd()
            stack.append([pc, c, None])
        elif b == 0xFE:
            top = stack[-1]
            top[1] -= 1
            if top[1] > 0:
                pc = top[0]
            else:
                stack.pop()
        elif b == 0xFF:
            dest = rel()
            if not stack and dest in visited:
                loop_tick = visited[dest]
                other.append({'t': t, 'k': 'loop', 'to_tick': loop_tick})
                break
            pc = dest
    direct_stop()
    return {'start': start, 'notes': notes, 'tempos': tempos, 'other': other, 'end_tick': t,
            'loop_tick': loop_tick, 'slot_ev': slot_ev}


def decode(ram, slot, max_ticks=24 * 4 * 400):
    base, lst, ptrs = item_tracks(ram, slot)
    # pass 1: the slot-wide settings with their ticks; pass 2: every track reads them. Within a
    # tick the driver runs track 0 first (it holds the highest track number, $0A3F counts down).
    first = [parse_track(ram, p, lst, max_ticks, Counter()) if p else None for p in ptrs]
    evs = sorted((t, i, name, v) for i, tr in enumerate(first) if tr for name, t, v in tr['slot_ev'])

    def slot_state(name, t, me):
        v = 0
        for te, i, nm, val in evs:
            if nm == name and (te < t or (te == t and i <= me)):
                v = val
        return v
    stats = Counter()
    tracks = [parse_track(ram, p, lst, max_ticks, stats, slot_state, i) if p else None
              for i, p in enumerate(ptrs)]
    return {'item_aram': base, 'slot_list': lst, 'pointers': ptrs, 'tracks': tracks,
            'stats': {f'{k:02X}': v for k, v in sorted(stats.items())}}


def write_midi(path, song):
    def vlq(n):
        b = [n & 0x7F]
        n >>= 7
        while n:
            b.append(0x80 | (n & 0x7F))
            n >>= 7
        return bytes(reversed(b))
    chunks = [[]]
    for tr in song['tracks']:
        if tr:
            for e in tr['tempos']:
                us = int(60e6 / e['v'])
                chunks[0].append((e['t'], 0, b'\xff\x51\x03' + us.to_bytes(3, 'big')))
    for ch, tr in enumerate(song['tracks']):
        evs = []
        if tr:
            last_ins = None
            for n in tr['notes']:
                c = 9 if n.get('drum') else ch % 16
                if n['ins'] != last_ins and not n.get('drum'):
                    evs.append((n['t'], 1, bytes([0xC0 | c, n['ins'] & 0x7F])))
                    last_ins = n['ins']
                k = max(0, min(127, n['key'] if not n.get('drum') else 35 + (n['ins'] % 40)))
                v = max(1, min(127, int(127 - n['vel'] - (0x7F - n['vol']))))
                evs.append((n['t'], 2, bytes([0x90 | c, k, v])))
                evs.append((n['t'] + max(1, n['gate']), 0, bytes([0x80 | c, k, 0])))
        chunks.append(evs)
    with open(path, 'wb') as f:
        f.write(b'MThd' + struct.pack('>IHHH', 6, 1, len(chunks), PPQN))
        for c in chunks:
            body, last = b'', 0
            for t, _, d in sorted(c, key=lambda x: (x[0], x[1])):
                body += vlq(t - last) + d
                last = t
            body += vlq(0) + b'\xff\x2f\x00'
            f.write(b'MTrk' + struct.pack('>I', len(body)) + body)


def main():
    a = sys.argv[1:]
    ram = open(a[0], 'rb').read()
    slot = int(a[1])
    song = decode(ram, slot)
    json.dump(song, open(a[2] + '.json', 'w'), indent=0)
    write_midi(a[2] + '.mid', song)
    print(f"item ${song['item_aram']:04X} slot list {song['slot_list']}")
    for i, tr in enumerate(song['tracks']):
        if not tr:
            continue
        ns = tr['notes']
        ins = sorted({n['ins'] for n in ns if n['ins'] is not None})
        keys = [n['key'] for n in ns if not n.get('drum')]
        print(f"track {i}: ${tr['start']:04X} notes {len(ns)} end {tr['end_tick']} loop "
              f"{tr['loop_tick']} ins {ins} keys {min(keys) if keys else '-'}-"
              f"{max(keys) if keys else '-'} drums {sum(1 for n in ns if n.get('drum'))} tempos "
              f"{[(e['t'], e['v']) for e in tr['tempos']][:4]} other "
              f"{sorted({o['k'] for o in tr['other']})}")
    print('byte stats', song['stats'])


if __name__ == '__main__':
    main()
