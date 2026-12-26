#!/usr/bin/env python3
"""FF3's stage 1 song for the CPS-1 sound board (YM2151 FM + OKI MSM6295), a quick automatic arrangement for the
Milestone 0 comparison with the QSound version. Everything comes from the cart (rom/ff3.sfc): the song decoded by
tools/sound/ff3_seq.py, the drum phrases rendered from FF3's own BRR samples. FF2AE's arranger, driver and patch palette
do the rest (copied here: arrange.py, rompack.py, patches*.py, oki.py, z80/).

- Pitch: FF3's driver tunes every tonal instrument so that its key is the MIDI note (each looped sample's period at
  key 60 is a C4 period: instruments 0-4 and 6 measure 60.00), so FM plays key = MIDI.
- FM (FF2AE's hand patches, the chosen "A" palette): instrument 1 (the lead, tracks 0 and 6) lead_brass, 0 (the
  rhythm part, track 3) guitar_dist, 2 (bass, track 4) bass_punch, 3 (track 1) lead_saw, 4 (the slow-attack part on
  track 2) strings; a spare channel plays the lead's echo a 1/16 later, as FF2AE's arrangements.
- OKI: the drum instruments (5-9: every one FF3 plays as a drum note, $CA-$D9, plus the one-shot 5) as phrases, one
  per instrument and key, each rendered as the S-DSP plays it (decode, pitch step, 4-tap Gaussian, ADSR, key-off at
  the median gate, 8 ms release), band-limited and resampled to 7575.76 Hz, ADPCM; the level lost to normalising goes
  back as OKI attenuation (3 dB steps). Track 5 (the kit) on OKI 0, the drum notes of tracks 2, 1 and 0 on OKI 1-3.
- Levels: each note's level is FF3's (track volume, velocity: VOL_TAB of the driver), as FF2AE's 'follow' rule; the
  whole mix then about 3-4 dB up (--fm-shift -5, --oki-shift -1) toward FF2AE's measured CPS-1 game level.
- Tempo: FF2AE's driver adds the tempo to an 8.8 accumulator every 15.966 ms: tempo = ticks/s * 256 * 0.015966.
Not carried: portamento, vibrato, echo (as on QSound), FF3's ADSR on FM (the patches have their own envelopes).

usage: ff3_cps1.py <out dir> [--set 4] [--sound 1]
       writes <out>/song.json, arrangement.mid (via arrange.build), kit (rcm_18.11c, rcm_19.12c, kit.json, WAVs)
"""
import argparse
import json
import math
import os
import sys
import types
from collections import Counter

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(1, os.path.join(HERE, '..'))
import arrange as ar  # noqa: E402
import ff3_seq as sq  # noqa: E402
import ff3_snd as fs  # noqa: E402
import oki  # noqa: E402
from patches import P  # noqa: E402
from qs_song import envelope  # noqa: E402

DRUM_INS = {5, 6, 7, 8, 9}
FM_PATCH = {1: 'lead_brass', 0: 'guitar_dist', 2: 'bass_punch', 3: 'lead_saw', 4: 'strings'}
ROLE_ATT = {'lead_brass': 0, 'guitar_dist': 6, 'bass_punch': 3, 'lead_saw': 4, 'strings': 6}
OKI_TRACKS = [5, 2, 1, 0]
UPDATE_S = 64 * (1024 - 131) / 3579545     # FF2AE driver: YM2151 timer A period
INIT = [(0x18, 0xCD), (0x19, 0x80 | 0x0C), (0x19, 0x00), (0x1B, 0x02)]   # FF2AE A's LFO


def render_note(ram, ins, key, gate_s, fs_out=32000, tail_s=0.6):
    """One key-on of instrument ins as the S-DSP plays it (dry, mono, 32 kHz)."""
    pcm, li = fs.brr_decode(ram, ins['sample'], ins['loop'], passes=8)
    src = np.asarray(pcm, float)
    step = fs.dsp_pitch(key + ins['pitch'] / 256 + fs.TUNE_BASE / 256) / 4096
    n = int((gate_s + tail_s) * fs_out)
    pos = np.arange(n) * step
    if li is None:
        n = min(n, int((len(src) - 2) / step))
        pos = pos[:n]
        ext = np.concatenate([[0.0], src, np.zeros(4)])
    else:
        body = src[li:]
        need = int(pos[-1]) + 4
        reps = max(0, (need - len(src)) // len(body) + 2)
        ext = np.concatenate([[0.0], src, np.tile(body, reps), np.zeros(4)])
    idx = pos.astype(int)
    frac = pos - idx
    y, ws = np.zeros(n), np.zeros(n)
    for d in (-1, 0, 1, 2):
        w = np.exp(-((d - frac) ** 2) / (2 * 0.63 * 0.63))
        y += w * ext[idx + 1 + d]
        ws += w
    y /= ws
    env = envelope(ins['adsr1'], ins['adsr2'], ins['gain'], n)
    g = int(gate_s * fs_out)
    if g < n:                       # key-off: the S-DSP's release, -8 per sample from the level reached
        lvl = env[g]
        env[g:] = np.maximum(0, lvl - 8 * np.arange(n - g))
    return y * env / 2048 / 32768


def ff2_song(ram, song, vol_tab, tempo):
    """FF3's decode as FF2AE's capsnes_seq JSON (the parts arrange.py reads)."""
    tracks = []
    for ti, tr in enumerate(song['tracks']):
        if not tr:
            tracks.append(None)
            continue
        ev = []
        if ti == 0:
            ev.append({'t': 0, 'k': 'tempo', 'v': tempo})
        prog, amp = None, None
        notes = tr['notes']
        for i, n in enumerate(notes):
            if n['ins'] != prog:
                ev.append({'t': n['t'], 'k': 'prog', 'v': n['ins']})
                prog = n['ins']
            att = min(127, (0x7F - int(round(n['vol']))) + n['vel'])
            a = vol_tab[att] / 127
            if a != amp:
                ev.append({'t': n['t'], 'k': 'vol', 'v': att, 'amp': a})
                amp = a
            prev = notes[i - 1] if i else None
            slur = bool(prev and prev['legato'] and prev['t'] + prev['dur'] == n['t']
                        and not prev.get('drum') and not n.get('drum'))
            nxt = notes[i + 1] if i + 1 < len(notes) else None
            gate = n['dur'] if (n['legato'] and nxt and nxt['t'] == n['t'] + n['dur']) else max(1, n['gate'])
            ev.append({'t': n['t'], 'k': 'note', 'key': n['key'], 'len': n['dur'], 'gate': gate, 'slur': slur,
                       'drum': bool(n.get('drum')) or n['ins'] in DRUM_INS})
        tracks.append({'events': ev, 'loop_tick': tr['loop_tick'], 'end_tick': tr['end_tick']})
    return {'tracks': tracks}


def build_kit(ram, song, tempo_tps, out):
    """OKI phrases from FF3's drum instruments: one per (instrument, key) the song plays as a drum."""
    uses = {}
    for tr in song['tracks']:
        for n in (tr['notes'] if tr else []):
            if n['ins'] in DRUM_INS:
                uses.setdefault((n['ins'], n['key']), []).append(n['gate'])
    names, datas, meta = [], [], {}
    for (i, k), gates in sorted(uses.items()):
        gate_s = sorted(gates)[len(gates) // 2] / tempo_tps
        ins = fs.instrument(ram, i)
        y = render_note(ram, ins, k, gate_s)
        z = oki.to_oki_rate(y, 32000)
        z = oki.trim_tail(z) if np.abs(z).max() > 0 else z
        pk = float(np.abs(z).max()) or 1.0
        d = oki.encode(z / pk * 0.95)
        name = f'ins{i}_k{k}'
        names.append(name)
        datas.append(d)
        att = max(0, round(20 * math.log10(0.95 / pk) / 3))
        meta[name] = {'ins': i, 'key': k, 'gate_s': round(gate_s, 3), 'secs': round(len(z) / oki.RATE, 3),
                      'att': att, 'notes': len(gates)}
        oki.write_wav(os.path.join(out, name + '.wav'), oki.decode(d))
    rom, used = oki.build_rom(datas)
    open(os.path.join(out, 'rcm_18.11c'), 'wb').write(rom[:0x20000])
    open(os.path.join(out, 'rcm_19.12c'), 'wb').write(rom[0x20000:])
    kit = {n: j + 1 for j, n in enumerate(names)}
    json.dump(kit, open(os.path.join(out, 'kit.json'), 'w'), indent=0)
    json.dump(meta, open(os.path.join(out, 'kit_meta.json'), 'w'), indent=0)
    return kit, meta, used


def arrangement(fsong, kit, meta, oki_shift, fm_shift=0):
    """FF2AE arrange.py's arrangement namespace for this song."""
    chans, hw = [], 0
    pitched = {}
    for v, tr in enumerate(fsong['tracks']):
        if not tr:
            continue
        progs = Counter()
        prog = None
        for e in tr['events']:
            if e['k'] == 'prog':
                prog = e['v']
            elif e['k'] == 'note' and not e['drum']:
                progs[prog] += 1
        if progs:
            pitched[v] = progs
    keep = lambda n: n['prog'] not in DRUM_INS   # noqa: E731
    order = sorted(pitched, key=lambda v: (0 if 2 in pitched[v] else 1, v))    # the bass first
    lead = max(pitched, key=lambda v: pitched[v].get(1, 0))
    for v in order:
        main = pitched[v].most_common(1)[0][0]
        pn = {p: FM_PATCH[p] for p in pitched[v]}
        chans.append({'type': 'fm', 'hw': hw, 'src': v, 'patch': pn, 'att': max(0, ROLE_ATT[FM_PATCH[main]] + fm_shift),
                      'keep': keep})
        hw += 1
    if hw < 8:
        base = next(c for c in chans if c['src'] == lead)
        chans.append(dict(base, hw=hw, att=base['att'] + 14, delay=6, kf=10, echo=True))

    def dmap(n):
        if n['prog'] not in DRUM_INS:
            return None
        name = f"ins{n['prog']}_k{n['key']}"
        return (name, max(0, meta[name]['att'] + oki_shift)) if name in kit else None
    for k, v in enumerate(OKI_TRACKS):
        chans.append({'type': 'oki', 'hw': k, 'src': [v], 'map': dmap})
    patches = {n: P[n] for n in sorted(set(FM_PATCH.values()))}
    return types.SimpleNamespace(PATCHES=patches, CHANNELS=chans, PITCH={}, INIT=INIT, VOLUME='follow')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('out')
    ap.add_argument('--set', type=int, default=fs.STAGE1_SET)
    ap.add_argument('--sound', type=int, default=1)
    ap.add_argument('--oki-shift', type=int, default=-1, help='added to every OKI attenuation (3 dB steps)')
    ap.add_argument('--fm-shift', type=int, default=-5, help='added to every FM base attenuation (0.75 dB steps)')
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    ram, _ = fs.build_aram(fs.Rom(), a.set)
    song = sq.decode(ram, a.sound)
    tempo_ff3 = next(e['v'] for tr in song['tracks'] if tr for e in tr['tempos'])
    tps = tempo_ff3 * 0.4
    tempo = round(tps * 256 * UPDATE_S)
    kit, meta, used = build_kit(ram, song, tps, a.out)
    fsong = ff2_song(ram, song, ram[fs.VOL_TAB:fs.VOL_TAB + 128], tempo)
    arr = arrangement(fsong, kit, meta, a.oki_shift, a.fm_shift)
    res = ar.build(fsong, arr, kit, None)
    ar.write_midi(res, os.path.join(a.out, 'arrangement.mid'))
    json.dump(ar.song_record(res), open(os.path.join(a.out, 'song.json'), 'w'))
    tot = sum(len(d) for _, _, d in res['chans'])
    print(f"kit {len(kit)} phrases {used} bytes; tempo {tempo} (FF3 {tempo_ff3}); loop {res['loop_t']} end "
          f"{res['end_t']}; {len(res['chans'])} channels, {tot} stream bytes")
    for c in arr.CHANNELS:
        print(' ', c['type'], c['hw'], 'src', c['src'], c.get('patch', ''), 'att', c.get('att', ''),
              'echo' if c.get('echo') else '')


if __name__ == '__main__':
    main()
