"""Milestone 0 census of FF3's stage backgrounds, from the cart only.

Every load script that unpacks an area map to $7E:8000 is an area: its map block is a list of 32x32-tile SNES
screens (2 KB each, entries vhopppcc cccccccc, chr base 0, the tileset the script puts at VRAM $0000). Each screen is
drawn as (palette << 4 | colour) indices (0 = transparent), then cut into CPS tiles:
  16x16 (scroll2, also sprites' size) and 32x32 (scroll3), at 1:1 (256 px per screen) and widened 3/2
  (384 px per screen, nearest neighbour: x' -> x' * 2 // 3, as FF2AE widens).
Tiles are de-duplicated with X/Y flips (CPS scroll tiles flip); fully transparent tiles are not counted.
Counts: per area, and the union over the whole game (what a graphics ROM must hold).
usage: bg_census.py [--json out.json]
"""
import json
import os
import sys

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "rom"))
import hirom, ff3_unpack, ff3_scripts, ff3_blocks  # noqa: E402
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from render_area import area_state  # noqa: E402


def tiles_8x8(vram):
    """All 1024 tiles of the chr base 0 as an array (1024, 8, 8) of colour indices."""
    v = np.frombuffer(bytes(vram[:0x8000]), dtype=np.uint8).reshape(1024, 32)
    out = np.zeros((1024, 8, 8), dtype=np.uint8)
    for y in range(8):
        for p, (lo, hi) in enumerate(((0, 1), (16, 17))):
            for k, col in enumerate((lo, hi)):
                bits = np.unpackbits(v[:, col + 2 * y][:, None], axis=1)  # MSB first = x 0
                out[:, y, :] |= (bits << (2 * p + k)).astype(np.uint8)
    return out


def screen_image(t8, entries):
    img = np.zeros((256, 256), dtype=np.uint8)
    for i, e in enumerate(entries):
        t, pal, hf, vf = e & 0x3FF, e >> 10 & 7, e >> 14 & 1, e >> 15 & 1
        px = t8[t]
        if hf: px = px[:, ::-1]
        if vf: px = px[::-1, :]
        img[i // 32 * 8:i // 32 * 8 + 8, i % 32 * 8:i % 32 * 8 + 8] = np.where(px > 0, px | (pal << 4), 0)
    return img


def cut(img, n):
    """Unique-with-flips keys of the n x n tiles of img (fully transparent ones skipped)."""
    h, w = img.shape
    keys = set()
    for y in range(0, h - h % n, n):
        for x in range(0, w - w % n, n):
            t = img[y:y + n, x:x + n]
            if not t.any():
                continue
            keys.add(min(t.tobytes(), t[:, ::-1].tobytes(), t[::-1, :].tobytes(), t[::-1, ::-1].tobytes()))
    return keys


def widen(img):
    xs = np.arange(img.shape[1] * 3 // 2) * 2 // 3
    return img[:, xs]


def areas(rom):
    """Scripts that unpack a map block to $7E:8000 after a tileset to VRAM $0000."""
    seen = set()
    for at, src, dst in sorted(ff3_blocks.m_ops(rom)):
        if dst != 0x7E8000:
            continue
        # the script start: walk back over the ops before this one (scripts start right after a 00 pad)
        o = hirom.off(at)
        start = at
        for back in range(1, 64):
            if rom[o - back] == 0x4D and hirom.cpu(o - back) not in seen:
                ops = ff3_scripts.parse(rom, hirom.cpu(o - back))
                if any(op[1] == at for op in ops):
                    start = hirom.cpu(o - back)
        if start in seen:
            continue
        seen.add(start)
        yield start


def main():
    rom = hirom.load()
    res = {"areas": []}
    glob = {k: set() for k in ("s16_1", "s16_w", "s32_1", "s32_w", "bg1_16_1", "bg1_16_w", "bg2_32_1", "bg2_32_w")}
    for script in areas(rom):
        ops = ff3_scripts.parse(rom, script)
        if not any(op[0] == "D" and op[3] == 0 for op in ops):
            continue
        vram, wram, cg = area_state(rom, script)
        t8 = tiles_8x8(vram)
        blk = bytes(wram[0x8000:0x8000 + 0x8000])
        mp = [op for op in ops if op[0] == "M" and op[3] == 0x7E8000][0]
        size = len(ff3_unpack.unpack(rom, hirom.off(mp[2]))[0])
        loc = {k: set() for k in glob}
        for k in range(size // 2048):
            ent = np.frombuffer(blk[k * 2048:(k + 1) * 2048], dtype="<u2")
            img = screen_image(t8, ent)
            w = widen(img)
            loc["s16_1"] |= cut(img, 16); loc["s16_w"] |= cut(w, 16)
            loc["s32_1"] |= cut(img, 32); loc["s32_w"] |= cut(w, 32)
            # likely split: the script loads screens 0-3 ($7E:8000-$9FFF) into the BG1 map (VRAM $4000) and
            # screens 4+ ($7E:A000-) into the BG2 map (VRAM $4800): BG1 -> scroll2 16x16, BG2 -> scroll3 32x32
            if k < 4:
                loc["bg1_16_1"] |= cut(img, 16); loc["bg1_16_w"] |= cut(w, 16)
            else:
                loc["bg2_32_1"] |= cut(img, 32); loc["bg2_32_w"] |= cut(w, 32)
        for k in glob:
            glob[k] |= loc[k]
        row = dict(script=f"{script:06x}", tileset=f"{[op for op in ops if op[0] == 'M'][0][2]:06x}",
                   map=f"{mp[2]:06x}", screens=size // 2048, **{k: len(v) for k, v in loc.items()})
        res["areas"].append(row)
        print(f"{row['script']} tiles {row['tileset']} map {row['map']} screens {row['screens']:2d}  "
              f"16x16 {row['s16_1']:5d} / widened {row['s16_w']:5d}   32x32 {row['s32_1']:4d} / widened {row['s32_w']:4d}")
    res["union"] = {k: len(v) for k, v in glob.items()}
    print("union:", res["union"])
    u = res["union"]
    print(f"bytes if all on 16x16 (128 B/tile): 1:1 {u['s16_1'] * 128 / 1e6:.2f} MB, widened {u['s16_w'] * 128 / 1e6:.2f} MB;"
          f" if all on 32x32 (512 B/tile): 1:1 {u['s32_1'] * 512 / 1e6:.2f} MB, widened {u['s32_w'] * 512 / 1e6:.2f} MB")
    print(f"likely split: scroll2 {u['bg1_16_1']} / widened {u['bg1_16_w']} tiles, scroll3 {u['bg2_32_1']} / widened "
          f"{u['bg2_32_w']} tiles = {(u['bg1_16_1'] * 128 + u['bg2_32_1'] * 512) / 1e6:.2f} MB 1:1, "
          f"{(u['bg1_16_w'] * 128 + u['bg2_32_w'] * 512) / 1e6:.2f} MB widened")
    if "--json" in sys.argv:
        json.dump(res, open(sys.argv[sys.argv.index("--json") + 1], "w"), indent=1)


if __name__ == "__main__":
    main()
