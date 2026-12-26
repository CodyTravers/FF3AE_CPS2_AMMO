#!/usr/bin/env python3
"""The SNES original of a FF3 song, from the cart alone: an .spc file (SNES-SPC700 Sound File Data
v0.30) holding the ARAM rebuilt by ff3_snd.build_aram, started inside the driver's own init with the
65816's play command waiting on port 0. Any SPC player renders it (ffmpeg's libgme demuxer:
`ffmpeg -f libgme -sample_rate 32000 -i <spc> -t 90 out.wav`: at 44.1 kHz libgme's resampler runs about 0.25%
fast); it is the music alone, without sound effects.

The driver's init ($0700) writes $F1 = $30 at $071F, which clears the input ports, so the file starts
at $072B (after it): SP $3F as $0703 sets it, $F1 = $03 (timers 0 and 1 on, as $0728 writes), timer 0
target $50 (10 ms), page 0 and pages 1-6 zero (as $0704-$071D clear them; build_aram leaves them
zero). The main loop then reads port 0 = the sound command (1 = item slot 1 on sound slot 0, what
the 65816 sends after a stage load: $CC:032A).

--tracks 0,5 keeps only those tracks of the song (the others' pointers set to $8000, "no track"), to compare
single tracks with a render.

usage: spc_ref.py <set> <command> <out.spc> [--tracks i,j]
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ff3_snd as fs  # noqa: E402

START_PC = 0x072B


def make_spc(ram, command):
    ram = bytearray(ram)
    ram[0xF1] = 0x03
    ram[0xF2] = 0
    ram[0xF4:0xF8] = bytes([command, 0, 0, 0])   # CPU -> SPC ports as the player reads them
    ram[0xFA] = 0x50
    ram[0xFB] = 0
    ram[0xFC] = 0
    hdr = bytearray(0x100)
    hdr[0:33] = b'SNES-SPC700 Sound File Data v0.30'
    hdr[33:35] = b'\x1a\x1a'
    hdr[35] = 27          # no ID666 tag
    hdr[36] = 30
    hdr[0x25:0x27] = START_PC.to_bytes(2, 'little')
    hdr[0x27] = 0         # A
    hdr[0x28] = 0x3F      # X
    hdr[0x29] = 0         # Y
    hdr[0x2A] = 0x02      # PSW (Z)
    hdr[0x2B] = 0x3F      # SP
    dsp = bytearray(128)
    dsp[0x6C] = 0xE0      # FLG as after reset (mute, echo writes off); the driver's init sets it again
    return bytes(hdr) + bytes(ram) + bytes(dsp) + bytes(64) + bytes(ram[0xFFC0:0x10000])


def keep_tracks(ram, sound, keep, stub_at):
    """Only the tracks in keep play. Settings live per sound slot (tempo $DF, drum base $E9, slot transpose
    $DE) or are the driver's (the echo: $E7, $E3, $E5) and the song sets them from one track (track 0 here) at
    tick 0, so a dropped track that makes them is pointed at a stub that makes the same settings and ends ($00);
    the others get $8000 ("no track")."""
    import ff3_seq as sq
    song = sq.decode(ram, sound)
    ram = bytearray(ram)
    a = ram[fs.ITEMTAB_ARAM + 2 * (sound - 1)] | ram[fs.ITEMTAB_ARAM + 2 * (sound - 1) + 1] << 8
    while ram[a] != 0xFF:
        a += 1
    for i, tr in enumerate(song['tracks']):
        if not tr or i in keep:
            continue
        stub = bytearray()
        for name, t, v in tr['slot_ev']:
            if t == 0:
                stub += bytes([{'drum': 0xE9, 'strans': 0xDE}[name], v & 0xFF])
        for e in tr['tempos']:
            if e['t'] == 0:
                stub += bytes([0xDF] + ([e['v'] >> 8] if e['v'] > 0xFF else []) + [e['v'] & 0xFF])
        for o in tr['other']:      # the echo's set-up and levels (driver globals) at tick 0
            if o['t'] == 0 and o['k'] in ('E3', 'E5', 'E7'):
                stub += bytes([int(o['k'], 16)] + list(o['v']))
        w = a + 2 + 2 * i
        if stub:
            stub.append(0x00)
            ram[stub_at:stub_at + len(stub)] = stub
            struct.pack_into('<H', ram, w, (stub_at - (w + 2)) & 0xFFFF)
            stub_at += len(stub)
        else:
            ram[w:w + 2] = b'\x00\x80'
    return bytes(ram)


def main():
    setn, cmd, out = int(sys.argv[1]), int(sys.argv[2], 0), sys.argv[3]
    ram, info = fs.build_aram(fs.Rom(), setn)
    if '--tracks' in sys.argv:
        keep = {int(x) for x in sys.argv[sys.argv.index('--tracks') + 1].split(',')}
        ram = keep_tracks(ram, cmd & 0x1F, keep, info['end'])
    open(out, 'wb').write(make_spc(ram, cmd))
    print(f'{out}: set {setn}, command ${cmd:02X}, PC ${START_PC:04X}')


if __name__ == '__main__':
    main()
