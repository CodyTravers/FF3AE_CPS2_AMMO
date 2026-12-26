#!/usr/bin/env python3
"""FF3's song on QSound: builds, from the cart, the sample image for the QSound ROM and the song data
the Z80 player (tools/sound/z80/qsplay.c) reads, and links them with the player into the Z80 ROM.

From the cart only (rom/ff3.sfc): the ARAM of the song's set (ff3_snd.build_aram), the song decoded
by ff3_seq.decode, the instruments' BRR samples and records. No capture is read.

Samples: each instrument's BRR sample decoded (a looped one with two loop passes, the last one kept
as the loop body, so its filter history is the steady one), upsampled by U (1, 2 or 4: so the
median playback step of the song's notes is at least 0.75 source samples per QSound output sample;
QSound does not interpolate, so slow steps would alias) with the S-DSP-like 4-tap Gaussian
interpolation (the loop wraps), normalized to 8-bit signed full scale (the gain lost goes into the
note volume). One-shots get 32 zero samples after the end and loop on them (QSound wraps
end -> end - loop length; loop length 0 would run on past the end).

Pitch: the driver's pitch value s (semitones: key + instrument offset / 256 + tune / 100 + $C9 / 256)
gives the DSP step P = $4000 * 2^((s - 168) / 12) (in 1/4096 samples per 32 kHz output sample); the
QSound rate (4.12 fixed point per 24,038 Hz output sample) = P * 32000 / 24038.46 * U (U times the samples).

Volume: per note, attenuation = (127 - track volume) + velocity (as $1213, the slot volume 0), the
amplitude VOL_TAB[att] / 127 from the driver's table, times the sample's gain and the mix scale
MIX; as a byte 0-255. Envelope: the instrument's ADSR (or the track's $DD override) modelled as the
S-DSP runs it (FF2AE snes_dsp.envelope), sampled every 4 ms (the Z80's 250 Hz frame) into a table
the player steps through; key-off releases in 2 frames (the S-DSP's release takes 8 ms).

Portamento ($F6/$F7): the note glides from key + offset (or from the previous note's pitch) over
65536 / P(v) steps of 10 ms, v = ($70 - speed) + $46 / 256 ($156A: the step is the distance times
P(v) / 65536 of it per 10 ms); the player glides the rate linearly in 4 ms frames.

Fades ($EC, ff3_seq.Level: over 6 t ticks, a step per tick): a note's start takes the level then; while a
fade changes it during the note, the note's wait is cut there and OP_VOL / OP_HOLD steps follow (the gate
counts on: the player's own ops, no new one).

With fx (the game's player qsgame.c; M0's qsplay.c has none of these):
- LFO ($F2 vibrato / $F4 tremolo, ff3_seq's LFO): OP_LFO mode, delay steps (word), depth step (8.8, word),
  phase step (word), depth: the driver's own values for its 10 ms steps, from its pitch routine
  (ff3_seq.drv_pitch); OP_LFOOFF. The player runs it in 10 ms steps too, restarts it at each key-on and reads
  the half-sine from the table qs_game.py puts in the fixed ROM.
- Echo ($EF / $F0, $E3 / $E5, $E7): QSound has one mono echo: a delay line (register $D9: its end, $554 +
  length), its feedback ($93, /16384) and a send per channel ($BA + c, /16384, after the channel's volume);
  its output goes to the left dry and the right filtered (Q1) path. OP_ECHO feedback, end (word each) at the
  song's $E7; OP_ESEND e (send e * 64) per note: 0 for a note without echo, else 256 times the note's echo
  over its dry sound on the SNES, both sides summed (echo_send: the driver's EVOL left / right, $1213:
  VOL_TAB[PAN_TAB[...] + $7F - echo volume], against MVOL, weighted by the voice's own pan), times
  ECHO_GAIN (measured on MAME's LLE).
  The length: the SNES's EDL * 16 ms (64 ms for EDL 4, 32 ms for set 1's EDL 2) is over what QSound holds
  (ECHO_MAX samples, 28.4 ms: the line ends at the DSP's last RAM word) and is cut to it; the feedback keeps the SNES's gain per pass (EFB / 128;
  ECHO_FB 'decay' keeps the decay time instead, |EFB / 128| ** (length / SNES length): a stronger comb, measured
  worse). Not carried: the echo's
  pan (QSound's echo is mono, out on the left dry and the right Q1 path), the FIR (every song uses set 0,
  flat), the driver's 320 ms wait after $E7.
The C9 notes' exact velocity curve is not carried.

Song data (Z80 $1000; the player's header comment has the byte code), the QSound image and a map:
usage: qs_song.py <set> <sound number> <player .ihx> <out dir> [--mix 1.4]
"""
import argparse
import math
import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ff3_snd as fs  # noqa: E402
import ff3_seq as sq  # noqa: E402

QS_RATE = 60e6 / 2 / 1248
BLOB = 0x1000
FRAME_S = 1 / 250.0
PERIOD = [0, 2048, 1536, 1280, 1024, 768, 640, 512, 384, 320, 256, 192, 160, 128, 96, 80, 64, 48,
          40, 32, 24, 20, 16, 12, 10, 8, 6, 5, 4, 3, 2, 1]
OP_INS, OP_HOLD, OP_PAN, OP_SLUR, OP_PORTA, OP_VOL, OP_DEF, OP_NOTEX = range(0xE0, 0xE8)
OP_LFO, OP_LFOOFF, OP_ESEND, OP_ECHO = range(0xE8, 0xEC)     # fx only (qsgame.c)
ECHO_BASE = 0x554      # register $D9 = ECHO_BASE + the delay length (MAME qsoundhle.cpp DELAY_BASE_OFFSET)
ECHO_MAX = 683         # the line runs from DSP RAM $554; the DSP16A has 2 K words ($7FF): $554 + 683 = $7FF. Longer
                       # lines (MAME's HLE clamps at 1,024; its LLE plays them) end past the RAM, and jtcps2 (MiSTer)
                       # played set 1's 769-sample line as a loud noise that never decayed (the CAPCOM screen, 859c8b7)
ECHO_FB = 'pass'       # 'pass': the SNES's gain per pass kept; 'decay': its decay time (a stronger comb)
ECHO_GAIN = 0.75       # the sends' scale, measured on MAME's LLE: the echo then adds the power the SNES's echo adds
                       # (8 songs: the SPC renders with the driver's EVOL forced to 0 against the plain ones, MAME's
                       # with the sends at 0 against these; within 0.2 dB but stage 1's, 1.4 against 1.2 dB)
OP_LOOP, OP_END = 0xFE, 0xFF
NOTE_MAX = 0xE0


def semis(ins, key, tune):
    return key + ins['pitch'] / 256 + tune / 100 + fs.TUNE_BASE / 256


def qs_rate(s, u):
    p = min(0x3FFF, fs.dsp_pitch(s))
    return max(1, min(0xFFFF, int(round(p * 32000 / QS_RATE * u))))


def envelope(a1, a2, gain, n):
    """11-bit S-DSP envelope for n samples at 32 kHz from key-on, no key-off (FF2AE
    tools/m5/snes_dsp.envelope, adapted)."""
    env, out = 0, np.zeros(n)
    use_adsr = bool(a1 & 0x80)
    ar, dr = a1 & 15, (a1 >> 4) & 7
    sl, sr = a2 >> 5, a2 & 31
    phase = 'attack' if use_adsr else 'gain'
    for i in range(n):
        if phase == 'attack':
            rate = ar * 2 + 1
            if PERIOD[rate] and i % PERIOD[rate] == 0:
                env += 1024 if rate == 31 else 32
            if env >= 0x7E0:
                env = min(env, 0x7FF)
                phase = 'decay'
        elif phase == 'decay':
            rate = dr * 2 + 16
            if i % PERIOD[rate] == 0:
                env -= ((env - 1) >> 8) + 1
            if (env >> 8) == sl:
                phase = 'sustain'
        elif phase == 'sustain':
            if sr and i % PERIOD[sr] == 0:
                env -= ((env - 1) >> 8) + 1
        else:
            g = gain
            if g & 0x80:
                rate = g & 31
                if PERIOD[rate] and i % PERIOD[rate] == 0:
                    m = (g >> 5) & 3
                    env += (-32, -(((env - 1) >> 8) + 1), 32, 32 if env < 0x600 else 8)[m]
            else:
                env = (g & 0x7F) << 4
        env = max(0, min(0x7FF, env))
        out[i] = env
    return out


def env_table(a1, a2, gain, max_s=3.0):
    """The envelope every 4 ms (bytes 0-255), cut after it stops changing (the player holds the
    last entry)."""
    n = int(max_s * 32000)
    e = envelope(a1, a2, gain, n)
    step = int(32000 * FRAME_S)
    t = [int(round(v / 2047 * 255)) for v in e[::step]]
    while len(t) > 1 and t[-1] == t[-2]:
        t.pop()
    if len(t) > 1 and t[0] == 0:   # a frame at 0 at key-on: start from the next step
        t = t[1:]
    return t[:255]


def upsample(pcm, li, u):
    """4-tap Gaussian interpolation (sigma 0.63, as FF2AE's S-DSP model) to u times the rate; a
    looped sample wraps into its loop body."""
    x = np.asarray(pcm, float)
    if u == 1:
        return x
    n = len(x)
    if li is None:
        ext = np.concatenate([[0.0], x, np.zeros(4)])
    else:
        body = x[li:]
        ext = np.concatenate([[0.0], x, np.tile(body, 1 + 4 // max(1, len(body)))[:4]])
    pos = np.arange(n * u) / u
    idx = np.floor(pos).astype(int)
    frac = pos - idx
    y, ws = np.zeros(len(pos)), np.zeros(len(pos))
    for d in (-1, 0, 1, 2):
        w = np.exp(-((d - frac) ** 2) / (2 * 0.63 * 0.63))
        y += w * ext[idx + 1 + d]
        ws += w
    return y / ws


def lfo_params(ram, lfo):
    """The driver's LFO set-up ($11AE), in its own 10 ms steps (the player runs the LFO at that rate): (mode,
    delay steps, depth step 8.8, phase step, depth)."""
    mode, a, b, c, d = lfo
    dly = sq.drv_pitch(ram, (a + 0x4F) & 0xFF, 0xBA)          # 10 ms steps in the delay state
    p = sq.drv_pitch(ram, (0x70 - b) & 0xFF, 0x46)
    ramp = ((p >> 8) * d + (((p & 0xFF) * d) >> 8)) & 0xFFFF    # $11D5: the 16-bit product's bits 8-23
    rate = sq.drv_pitch(ram, (0x70 - c) & 0xFF, 0x46)
    # the first output comes at the (dly + 3)th step after the key-on (state 1, then dly + 1 in state 2); the
    # player's first is at its (delay + 1)th
    return (mode, min(0xFFFF, dly + 2), max(1, ramp), max(1, rate), d)


def echo_cfg(edl, efb):
    """QSound's echo registers ($93 feedback, $D9 end) for the SNES's EDL and EFB."""
    edl = min(4, edl)                                          # $1154: the driver caps EDL at 4
    if not edl:
        return 0, ECHO_BASE + 6
    snes_s = edl * 512 / 32000
    n = min(ECHO_MAX, int(round(snes_s * QS_RATE)))
    g = (efb - 256 if efb >= 128 else efb) / 128
    if ECHO_FB == 'decay':
        g = math.copysign(abs(g) ** (n / QS_RATE / snes_s), g)
    return int(round(g * 16384)) & 0xFFFF, ECHO_BASE + n


def echo_send(ram, e3, e5, pan=10):
    """The send byte (send = byte * 64, /16384) for the driver's echo volume e3 and pan e5 ($1213 / $12B2, the
    master at full) and a voice at pan position pan: the SNES's echo is stereo (each side's echo takes that side
    of the voice), QSound's is mono, so the send is the voice's echo over its dry sound summed over both sides."""
    vol_tab, pan_tab = ram[fs.VOL_TAB:fs.VOL_TAB + 128], ram[fs.PAN_TAB:fs.PAN_TAB + 21]

    def sides(a, p):
        if p & 0x80:
            return vol_tab[min(0x7F, a)], vol_tab[min(0x7F, a)]
        return vol_tab[min(0x7F, pan_tab[20 - p] + a)], vol_tab[min(0x7F, pan_tab[p] + a)]
    att = (e3 ^ 0x7F) & 0xFF
    el, er = sides(0x7F if att & 0x80 else att, (e5 + 10) & 0xFF)
    vl, vr = sides(0, max(0, min(20, int(round(pan)))))
    if not vl + vr:
        return 0
    return min(255, int(round(256 * ECHO_GAIN * (vl * el + vr * er) / ((vl + vr) * vol_tab[0]))))


def build(setn, sound, mix, keep=None, base=BLOB, qimg=None, cache=None, ram=None, fx=False):
    """The item's data for the player at Z80 address `base`; its samples appended to `qimg` (a shared image:
    `cache` reuses a sample already placed, keyed by its data) or a new one. fx: the game player's ops (LFO,
    echo)."""
    if ram is None:
        ram, info = fs.build_aram(fs.Rom(), setn)
    song = sq.decode(ram, sound)
    vol_tab = ram[fs.VOL_TAB:fs.VOL_TAB + 128]
    tracks = [tr for tr in song['tracks'] if tr]
    # a note before the track's first instrument ($E8): the driver's voice has none yet (seen once, at volume 0:
    # set 6's song, track 2); dropped
    for tr in tracks:
        tr['notes'] = [n for n in tr['notes'] if n['ins'] is not None]
    tempo = next((e['v'] for tr in tracks for e in tr['tempos']), 120)

    # instrument variants: (instrument, ADSR override)
    variants = {}
    for tr in tracks:
        for n in tr['notes']:
            k = (n['ins'], tuple(n['adsr']) if n['adsr'] else None)
            variants.setdefault(k, []).append(n)
    vinfo = {}
    if qimg is None:
        qimg = bytearray()
    if cache is None:
        cache = {}
    for k, notes in sorted(variants.items(), key=lambda kv: (kv[0][0], kv[0][1] or ())):
        ins = fs.instrument(ram, k[0])
        pcm, li = fs.brr_decode(ram, ins['sample'], ins['loop'])
        looped = li is not None
        steps = sorted(fs.dsp_pitch(semis(ins, n['key'], n['tune'])) * 32000 / QS_RATE / 4096
                       for n in notes)
        med = steps[len(steps) // 2]
        u = 1 if med >= 0.75 else 2 if med >= 0.375 else 4
        # a sample must fit one 32 KB half (below): a long one is upsampled less (set $25's song: a 13,728-sample
        # instrument at U 4 would be 54,912 bytes)
        while u > 1 and len(pcm) * u + 32 > 0x8000:
            u //= 2
        if len(pcm) + 32 > 0x8000:
            raise SystemExit(f'instrument {k[0]}: {len(pcm)} samples, over a 32 KB half')
        y = upsample(pcm, li, u)
        peak = max(1.0, float(np.abs(y).max()))
        s8 = np.clip(np.round(y / peak * 127), -128, 127).astype(np.int8)
        if looped:
            data, loop_len = s8.tobytes(), len(s8) - li * u
        else:
            data, loop_len = s8.tobytes() + bytes(32), 16
        # QSound's address and end are signed 16-bit (MAME qsoundhle.h: int16 m_addr, m_end_addr; the loop test
        # is a signed compare), so a sample must sit inside one 32K half of a bank, its end register included
        if (data, loop_len) in cache:
            bank, start = cache[(data, loop_len)]
        else:
            half = len(qimg) >> 15
            if (len(qimg) + len(data)) >> 15 != half:
                qimg += bytes(((half + 1) << 15) - len(qimg))
            bank = len(qimg) >> 16
            start = len(qimg) & 0xFFFF
            qimg += data
            cache[(data, loop_len)] = (bank, start)
        a1, a2 = (k[1] if k[1] else (ins['adsr1'], ins['adsr2']))
        vinfo[k] = {'idx': len(vinfo), 'ins': ins, 'u': u, 'gain': peak / 32768, 'bank': bank,
                    'start': start, 'end': start + len(data), 'loop_len': loop_len,
                    'env': env_table(a1, a2, ins['gain']), 'looped': looped, 'len': len(s8),
                    'notes': len(notes), 'med_step': med}

    rates = []
    rate_ix = {}

    def rix(r):
        if r not in rate_ix:
            rate_ix[r] = len(rates)
            rates.append(r)
        return rate_ix[r]

    # the echo's settings (the driver's globals): $E3 / $E5 levels and $E7 set-ups from any track, by tick
    ev_e3 = sorted((o['t'], o['v'][0]) for tr in tracks for o in tr['other'] if o['k'] == 'E3')
    ev_e5 = sorted((o['t'], o['v'][0]) for tr in tracks for o in tr['other'] if o['k'] == 'E5')
    ev_e7 = sorted((o['t'], ti, tuple(o['v'])) for ti, tr in enumerate(tracks) for o in tr['other']
                   if o['k'] == 'E7')

    def at(evs_, t, dflt):
        v = dflt
        for te, x in evs_:
            if te <= t:
                v = x
        return v

    def vbyte(vol, vel, vi):
        att = min(127, (0x7F - vol) + vel)
        return max(0, min(255, int(round(255 * mix * vol_tab[att] / 127 * vi['gain']))))

    streams = []
    for ti, tr in enumerate(tracks):
        notes = tr['notes'] if keep is None or ti in keep else []
        evs = []      # (t, prio, op bytes or ('note', ...))
        prev = None
        for i, n in enumerate(notes):
            k = (n['ins'], tuple(n['adsr']) if n['adsr'] else None)
            vi = vinfo[k]
            s = semis(vi['ins'], n['key'], n['tune'])
            r = qs_rate(s, vi['u'])
            nxt = notes[i + 1] if i + 1 < len(notes) else None
            # gate: 0 = no key-off (a legato note running straight into the next: a slur)
            contiguous = nxt is not None and nxt['t'] == n['t'] + n['dur']
            gate = 0 if (n['legato'] and contiguous) else n['gate']
            slur = (prev is not None and prev['legato'] and prev['t'] + prev['dur'] == n['t'])
            v = vbyte(n['vol'], n['vel'], vi)
            steps = [(k, vbyte(x, n['vel'], vi)) for k, x in n.get('vol_steps', [])]
            pan = int(round(n['pan'] * 32 / 20))
            porta = None
            if n['porta']:
                off, speed = n['porta']
                if off:
                    s0 = semis(vi['ins'], n['key'] + off, n['tune'])
                elif prev is not None:      # the key glides; the instrument offset is added after
                    s0 = semis(vi['ins'], prev['key'], n['tune'])
                else:
                    s0 = None
                if s0 is not None and abs(s0 - s) > 1e-6:
                    pv_ = fs.dsp_pitch(((0x70 - speed) & 0xFF) + 0x46 / 256)
                    frames = int(round(65536 / pv_ * 0.010 / FRAME_S))
                    if frames > 0:
                        porta = (qs_rate(s0, vi['u']), min(255, frames))
            e = {'t': n['t'], 'ins': vi['idx'], 'rate': r, 'gate': gate, 'slur': slur, 'vol': v,
                 'pan': max(0, min(32, pan)), 'porta': porta, 'steps': steps, 'echocfg': None}
            if fx:
                e['lfo'] = lfo_params(ram, n['lfo']) if n.get('lfo') else None
                e['esend'] = echo_send(ram, at(ev_e3, n['t'], 0), at(ev_e5, n['t'], 0), n['pan']) if n['echo'] else 0
            evs.append(e)
            prev = n
        streams.append({'evs': evs, 'end': tr['end_tick'], 'loop': tr['loop_tick']})
    # each $E7 goes with the first note at or after it: its own track's, else any track's
    for te, ti, args in ev_e7 if fx else []:
        own = [e for e in streams[ti]['evs'] if e['t'] >= te]
        anyt = sorted((e for st_ in streams for e in st_['evs'] if e['t'] >= te), key=lambda e: e['t'])
        tgt = own[0] if own else (anyt[0] if anyt else None)
        if tgt is not None:
            tgt['echocfg'] = echo_cfg(args[0], args[1])

    # encode. The loop point may fall inside a rest (or before the first note): the wait that spans it is split
    # there, the loop marker between the two parts. A loop with an empty body (at the track's end) ends the track.
    out = bytearray()
    starts, loops = [], []
    hdr_len = 10 + 4 * len(streams)
    for st in streams:
        code = bytearray()
        cur = {'ins': None, 'pan': None, 'vol': None, 'def': None, 'lfo': None, 'esend': None}
        loop_at = None
        evs = st['evs']
        lp = st['loop'] if st['loop'] is not None and st['loop'] < st['end'] and st['evs'] else None

        def hold(n):
            while n > 0:
                code.extend((OP_HOLD, min(255, n)))
                n -= min(255, n)

        def mark():
            nonlocal loop_at
            loop_at = len(code)
            for k in cur:
                cur[k] = None
        first = evs[0]['t'] if evs else 0
        if lp is not None and lp < first:
            hold(lp)
            mark()
            hold(first - lp)
        else:
            hold(first)
        for i, e in enumerate(evs):
            if lp is not None and loop_at is None and e['t'] == lp:
                mark()
            if e['ins'] != cur['ins']:
                code += bytes([OP_INS, e['ins']])
                cur['ins'] = e['ins']
            if e['pan'] != cur['pan']:
                code += bytes([OP_PAN, e['pan']])
                cur['pan'] = e['pan']
            if e['vol'] != cur['vol']:
                code += bytes([OP_VOL, e['vol']])
                cur['vol'] = e['vol']
            if fx:
                if e['echocfg']:
                    code += bytes([OP_ECHO]) + struct.pack('<HH', *e['echocfg'])
                if e['esend'] != cur['esend']:
                    code += bytes([OP_ESEND, e['esend']])
                    cur['esend'] = e['esend']
                if e['lfo'] != cur['lfo']:
                    if e['lfo']:
                        m, dl, rp, rt, d = e['lfo']
                        code += bytes([OP_LFO, m]) + struct.pack('<HHH', dl, rp, rt) + bytes([d])
                    else:
                        code.append(OP_LFOOFF)
                    cur['lfo'] = e['lfo']
            nt = evs[i + 1]['t'] if i + 1 < len(evs) else st['end']
            wait = nt - e['t']
            # the wait is cut where a fade steps the volume while the note sounds, and at a loop point inside it
            bps = [(k, 1, x) for k, x in e['steps'] if 0 < k < wait]
            if lp is not None and loop_at is None and e['t'] < lp < nt:
                bps.append((lp - e['t'], 0, None))
            bps.sort(key=lambda b: (b[0], b[1]))
            w0 = min(bps[0][0] if bps else wait, 255)
            if (w0, e['gate']) != cur['def']:
                code += bytes([OP_DEF, w0, e['gate']])
                cur['def'] = (w0, e['gate'])
            if e['slur']:
                code.append(OP_SLUR)
            if e['porta']:
                code += bytes([OP_PORTA]) + struct.pack('<H', e['porta'][0]) + bytes([e['porta'][1]])
            ri = rix(e['rate'])
            if ri < NOTE_MAX:
                code.append(ri)
            else:
                code += bytes([OP_NOTEX]) + struct.pack('<H', e['rate'])
            pos = w0
            for k, kind, x in bps:
                hold(k - pos)
                pos = max(pos, k)
                if kind == 0:
                    mark()
                elif x != cur['vol']:
                    code += bytes([OP_VOL, x])
                    cur['vol'] = x
            hold(wait - pos)
        if lp is not None and loop_at is None:
            raise SystemExit('loop point not placed')
        code.append(OP_LOOP if loop_at is not None else OP_END)
        starts.append(len(out))
        loops.append(loop_at)
        out += code
    nrates = min(len(rates), NOTE_MAX)
    ins_off = hdr_len + len(out)
    ins_tab = bytearray()
    env_blob = bytearray()
    vlist = sorted(vinfo.values(), key=lambda v: v['idx'])
    env_off0 = ins_off + 10 * len(vlist)
    for v in vlist:
        env_addr = base + env_off0 + len(env_blob)
        env_blob += bytes([len(v['env'])]) + bytes(v['env'])
        ins_tab += struct.pack('<HHHHH', 0x8000 | v['bank'], v['start'], v['loop_len'], v['end'],
                               env_addr)
    rates_off = env_off0 + len(env_blob)
    blob = bytearray(b'QS') + bytes([len(streams), 0]) + struct.pack('<HHH', tempo, base + ins_off,
                                                                    base + rates_off)
    for s_ in starts:
        blob += struct.pack('<H', base + hdr_len + s_)
    for i, l_ in enumerate(loops):
        blob += struct.pack('<H', 0 if l_ is None else base + hdr_len + starts[i] + l_)
    blob += out + ins_tab + env_blob
    for r in rates[:nrates]:
        blob += struct.pack('<H', r)
    return blob, bytes(qimg), {'vinfo': vinfo, 'rates': len(rates), 'tempo': tempo,
                               'streams': [len(s['evs']) for s in streams], 'song': song}


def ihx_to_bin(path, size=0x8000):
    img = bytearray(b'\xff' * size)
    hi = 0
    for line in open(path):
        line = line.strip()
        if not line.startswith(':'):
            continue
        b = bytes.fromhex(line[1:])
        n, a, typ = b[0], b[1] << 8 | b[2], b[3]
        if typ == 0:
            addr = (hi << 16) | a
            img[addr:addr + n] = b[4:4 + n]
        elif typ == 4:
            hi = b[4] << 8 | b[5]
    return img


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('set', type=int)
    ap.add_argument('sound', type=int)
    ap.add_argument('ihx')
    ap.add_argument('out')
    ap.add_argument('--mix', type=float, default=1.4)
    ap.add_argument('--tracks', help='keep only these tracks (comma list; the others end at once), for checks')
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    keep = None if not a.tracks else {int(x) for x in a.tracks.split(',')}
    blob, qimg, info = build(a.set, a.sound, a.mix, keep)
    z80 = ihx_to_bin(a.ihx)
    code_end = max(i for i in range(BLOB) if z80[i] != 0xFF) + 1
    if code_end > BLOB:
        raise SystemExit('player code reaches the song data')
    if BLOB + len(blob) > 0x8000:
        raise SystemExit(f'song data {len(blob)} bytes: over the fixed ROM')
    z80[BLOB:BLOB + len(blob)] = blob
    open(os.path.join(a.out, 'z80.bin'), 'wb').write(z80)
    open(os.path.join(a.out, 'qsound.bin'), 'wb').write(qimg)
    with open(os.path.join(a.out, 'map.txt'), 'w') as f:
        f.write(f"player code $0000-${code_end:04X}; song data ${BLOB:04X}-${BLOB + len(blob):04X} "
                f"({len(blob)} bytes); tempo {info['tempo']}; {info['rates']} rates; events per "
                f"track {info['streams']}; QSound image {len(qimg)} bytes\n")
        for k, v in sorted(info['vinfo'].items(), key=lambda kv: kv[1]['idx']):
            f.write(f"var {v['idx']}: ins {k[0]} adsr {k[1]} {'loop' if v['looped'] else 'one-shot'} "
                    f"U {v['u']} median step {v['med_step']:.2f} bank {v['bank']} start ${v['start']:04X} "
                    f"end ${v['end']:04X} loop len {v['loop_len']} gain {v['gain']:.3f} env "
                    f"{len(v['env'])} frames notes {v['notes']}\n")
    print(open(os.path.join(a.out, 'map.txt')).read())


if __name__ == '__main__':
    main()
