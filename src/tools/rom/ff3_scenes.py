"""FF3's cutscene scripts (the shell, bank $EC: game/shell/shell.c): the block unpacked to $7F:CE00 from $EF:2330,
a table of each scene's start (scene n: the word at 2 n + 1, from the block's start), then opcodes (lengths from
the handlers $EC:5D21 / $EC:5DB2). Lists each scene's opcodes.
usage: python3 -I ff3_scenes.py <cart> [scene ...]   (CONGRATS=1: the congratulations' block $EF:35AB)"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hirom  # noqa: E402
import ff3_unpack  # noqa: E402

LEN = {0x00: 1, 0x01: 1, 0x02: 2, 0x03: 1, 0x04: 1, 0x05: 3, 0x80: 1, 0x81: 1, 0x82: 2, 0x83: 6, 0x84: 6, 0x85: 5, 0x86: 2, 0x88: 6, 0x89: 12,
       0x8A: 4, 0x8B: 1, 0x8C: 3, 0x8D: 6, 0x8E: 9, 0x8F: 7, 0x90: 1, 0x92: 7, 0x93: 12, 0x94: 4, 0x95: 3, 0x96: 6, 0x97: 3, 0x98: 2, 0x99: 1, 0x9A: 1, 0x9B: 6}
NAME = {0x00: "end", 0x01: "end", 0x02: "loop", 0x03: "loop end", 0x04: "nop", 0x05: "wait", 0x80: "screen off", 0x81: "screen on", 0x82: "bg mode",
        0x83: "scroll", 0x84: "window", 0x85: "colour window", 0x86: "main layers", 0x88: "text", 0x89: "scroll move",
        0x8A: "fade", 0x8B: "picture screen", 0x8C: "load picture", 0x8D: "place picture", 0x8E: "copy map", 0x8F: "sprite anim",
        0x90: "sprites off", 0x92: "sprite anim 92", 0x93: "fx 93", 0x94: "flash", 0x95: "sound", 0x96: "mirror", 0x97: "fx 97", 0x98: "sprite off", 0x9B: "place keep pal", 0x99: "blend fade", 0x9A: "fx 9a"}


CONGRATS = 0xEF35AB                                  # the second script block: the congratulations' pages ($B004-$B007,
                                                     # step $3E of the shell), scenes 4-7 of its table


def script(rom, src=0xEF2330):
    d, _ = ff3_unpack.unpack(rom, hirom.off(src))
    return bytes(d)


def scene_ops(b, n):
    start = b[2 * n + 1] | b[2 * n + 2] << 8
    x, out = start, []
    while x < len(b):
        op = b[x]
        if op not in LEN:
            out.append((x, op, b[x:x + 1], "?"))
            break
        out.append((x, op, b[x:x + LEN[op]], NAME[op]))
        if op in (0x00, 0x01):
            break
        x += LEN[op]
    return out


def main(cart, scenes):
    rom = hirom.load(cart)
    b = script(rom, CONGRATS if os.environ.get("CONGRATS") else 0xEF2330)
    for n in scenes:
        print(f"scene {n}:")
        for x, op, raw, name in scene_ops(b, n):
            print(f"  {x:04x} {name:15s} {raw.hex(' ')}")


if __name__ == "__main__":
    main(sys.argv[1], [int(a, 0) for a in sys.argv[2:]] or [2])
