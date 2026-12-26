#!/usr/bin/env python3
"""Compares a render with the SNES reference (both WAV): aligns them by the loudness envelope (10 ms hops), then
reports levels (peak, RMS), the envelope correlation, and the chroma (12 pitch classes, 200 ms frames) correlation over
the compared span, so pitch and timing errors show without listening. Measurement only.

usage: compare.py <ref.wav> <render.wav> [seconds to compare, default 30] [max offset s, default 5]
"""
import sys
import wave

import numpy as np


def load(path):
    w = wave.open(path)
    x = np.frombuffer(w.readframes(w.getnframes()), np.int16).reshape(-1, w.getnchannels()).astype(float) / 32768
    return x, w.getframerate()


def env(m, r, hop_s=0.01):
    hop = int(r * hop_s)
    n = len(m) // hop
    return np.log10(np.sqrt((m[:n * hop].reshape(n, hop) ** 2).mean(1)) + 1e-5)


def chroma(m, r, start, secs, frame_s=0.2):
    hop = int(r * frame_s)
    out = []
    for i in range(int(secs / frame_s)):
        seg = m[int(start * r) + i * hop:int(start * r) + (i + 1) * hop]
        if len(seg) < hop:
            break
        sp = np.abs(np.fft.rfft(seg * np.hanning(len(seg))))
        f = np.fft.rfftfreq(len(seg), 1 / r)
        ok = (f > 50) & (f < 4000)
        pc = np.round(12 * np.log2(f[ok] / 440)).astype(int) % 12
        c = np.bincount(pc, sp[ok] ** 2, 12)
        out.append(c / (c.sum() + 1e-12))
    return np.array(out)


def main():
    a, ra = load(sys.argv[1])
    b, rb = load(sys.argv[2])
    secs = float(sys.argv[3]) if len(sys.argv) > 3 else 30
    maxoff = float(sys.argv[4]) if len(sys.argv) > 4 else 5
    ma, mb = a.mean(1), b.mean(1)
    ea, eb = env(ma, ra), env(mb, rb)
    seg = ea[:int(secs * 100)]
    best = max((np.corrcoef(eb[o:o + len(seg)], seg)[0, 1], o) for o in range(int(maxoff * 100))
               if o + len(seg) <= len(eb))
    off = best[1] / 100
    for name, x, m in (('ref', a, ma), ('render', b, mb)):
        print(f'{name}: peak {20 * np.log10(np.abs(x).max() + 1e-9):.1f} dBFS, RMS '
              f'{20 * np.log10(np.sqrt((x ** 2).mean()) + 1e-9):.1f} dBFS, '
              f'{len(x) / (ra if name == "ref" else rb):.1f} s')
    ca = chroma(ma, ra, 0, secs)
    cb = chroma(mb, rb, off, secs)
    n = min(len(ca), len(cb))
    cc = np.nanmean([np.corrcoef(ca[i], cb[i])[0, 1] for i in range(n)])
    # chroma correlation at a one-semitone shift, as a baseline for "wrong key"
    cs = np.nanmean([np.corrcoef(ca[i], np.roll(cb[i], 1))[0, 1] for i in range(n)])
    print(f'render starts {off:.2f} s after the reference; envelope correlation {best[0]:.3f}; chroma '
          f'correlation {cc:.3f} (shifted a semitone: {cs:.3f}) over {secs:.0f} s')


if __name__ == '__main__':
    main()
