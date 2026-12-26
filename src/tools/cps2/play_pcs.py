"""play's frame start (where its idle loop leaves) and the idle loop's entry (the first read of vbl), as 'start,idle'
in hex: mame_play.lua's FRAME_BP and trace_frames.py take them.
usage: python3 -I play_pcs.py <game.elf>"""
import re
import subprocess
import sys

elf = sys.argv[1]
nm = subprocess.run(["m68k-linux-gnu-nm", elf], capture_output=True, text=True).stdout
play = next(int(l.split()[0], 16) for l in nm.splitlines() if re.search(r" play(\.lto_priv\.\d+)?$", l))
d = subprocess.run(["m68k-linux-gnu-objdump", "-d", elf, f"--start-address={play:#x}", f"--stop-address={play + 0x200:#x}"],
                   capture_output=True, text=True).stdout.splitlines()
ins = [l for l in d if re.match(r"\s+[0-9a-f]+:\t", l)]
for i, l in enumerate(ins):
    if "<vbl" in l and "movel" in l:
        idle = int(l.split(":")[0], 16)
        for m in ins[i + 1:i + 4]:
            g = re.search(r"\tbne[sw]?\s+([0-9a-f]+)", m)
            if g:
                print(f"{int(g.group(1), 16):x},{idle:x}")
                sys.exit(0)
sys.exit("play's idle loop not found")
