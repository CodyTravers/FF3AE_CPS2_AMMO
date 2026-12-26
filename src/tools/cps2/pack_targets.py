"""Every target from one CPS-2 build: the two ddsom-layout sets that pack_ddsom.py writes (encrypted under our key,
and Phoenix: plain program) repackaged for each place the game runs.

  mame/     the encrypted set as a ROM folder (MAME 0.264 rompath) + ddsom.zip
  hbmame/   our own set ff3ae + ff3ae_entry.inc (tools/hbmame/make_entry.py; the binary carries the CRCs, so a new
            build needs tools/hbmame/build_hbmame.sh before HBMAME stops warning about wrong checksums)
  mister/   ff3ae.zip + the MRA for jtcps2 (copy the zip to games/mame, the MRA to _Arcade; tools/cps2/mister_m0.sh
            does both on the bench MiSTer)
  darksoft/ <folder>/: flash.01-.03, .05/.07/.09/.11 (4 MB each), key, NAME: the Phoenix program with MAME's
            phoenix key (20 x $FF), the layout of the open converters tested on a Darksoft CPS2 multi
  phoenix_board/  EPROM images for a Phoenix (decrypted, no key) B-board: the plain program
  bboard/   EPROM images for a stock B-board: the encrypted program, plus ff3ae.key (MAME's 20-byte key, what the
            ArcadeHacker and openkey-cps2 programmers write) and the openkey-cps2 firmware table row

The Darksoft and board layouts are checked here for what they cover: graphics in the first 16 MB (13m-19m). A set
that needs more stops with an error until that layout is established. The Z80 program: dd2.01 and dd2.02 are one
256 KB space, MAME's audiocpu region (cps2.cpp: xx.01 at 0 + 0x10000, xx.02 at 0x28000), two 27C010 sockets on the
B-board; Darksoft's flash.01 holds dd2.01 then dd2.02 from offset 0 (MBDesu cps2-utils, convertMameRomToDarksoft:
the audiocpu files concatenated in order), repeated to fill 4 MB as the one-ROM layout mirrors dd2.01 (dd2.02 empty:
dd2.01 x 32, M0's layout, unchanged).
dl-1425.bin (the QSound DSP ROM) is the user's own: copied into mame/ only when it is in the input set, never zipped.
usage: pack_targets.py <encrypted ddsom dir> <phoenix ddsom dir> <out dir> [--only t,t] [--name "FF3 AE"]
"""
import argparse
import os
import shutil
import subprocess
import sys
import zipfile
import zlib

PROG = ["dd2e.03e", "dd2e.04e", "dd2e.05e", "dd2e.06e", "dd2e.07", "dd2e.08", "dd2e.09", "dd2e.10"]
GFX_LO = ["dd2.13m", "dd2.15m", "dd2.17m", "dd2.19m"]
GFX_HI = ["dd2.14m", "dd2.16m", "dd2.18m", "dd2.20m"]
Z80 = ["dd2.01", "dd2.02"]
QS = ["dd2.11m", "dd2.12m"]
ALL = PROG + Z80 + QS + GFX_LO + GFX_HI
PHOENIX_KEY = b"\xff" * 20             # MAME phoenix.key, CRC32 2cf772b0
FLASH = 0x400000
TARGETS = ["mame", "hbmame", "mister", "darksoft", "phoenix_board", "bboard"]

# board sockets (ddsom's B-board, MAME names; 13m-20m are mask ROMs on the original board)
CHIPS = [(n, "27C4096 (512 KB, 16-bit)", "68000 program") for n in PROG] + [
    ("dd2.01", "27C010 (128 KB)", "Z80 program"), ("dd2.02", "27C010 (128 KB)", "Z80 program, banks (second half)"),
    ("dd2.11m", "16 Mbit mask ROM / 27C160 (2 MB)", "QSound samples"),
    ("dd2.12m", "16 Mbit mask ROM / 27C160 (2 MB)", "QSound samples"),
] + [(n, "32 Mbit mask ROM / 27C322 (4 MB)", "graphics") for n in GFX_LO] + [
    (n, "16 Mbit mask ROM / 27C160 (2 MB)", "graphics (blank: may be left out)") for n in GFX_HI]

MRA = """<misterromdescription>
    <name>{title}</name>
    <setname>ff3ae</setname>
    <year>2026</year>
    <manufacturer>AMMO</manufacturer>
    <players>3</players>
    <rbf>jtcps2</rbf>
    <joystick>8</joystick>
    <rom index="0" zip="ff3ae.zip|qsound.zip" md5="None" address="0x30000000">
        <part>
            00 10 00 11 00 21 00 81
            FF FF FF FF FF FF FF FF
            32 FF 00 02 04 06 26 28
            2A 2C 2E 00 00 30 02 04
            08 30 FF FF FF FF FF FF
            FF 00 FF FF </part>
        <part name="ddsom.key"/>
        <part name="dd2e.03e"/> <part name="dd2e.04e"/> <part name="dd2e.05e"/> <part name="dd2e.06e"/>
        <part name="dd2e.07"/> <part name="dd2e.08"/> <part name="dd2e.09"/> <part name="dd2e.10"/>
        <part name="dd2.01"/>
        <part name="dd2.02"/>
        <interleave output="16"><part name="dd2.11m" map="12"/></interleave>
        <interleave output="16"><part name="dd2.12m" map="12"/></interleave>
        <interleave output="64">
            <part name="dd2.13m" map="00000021"/>
            <part name="dd2.15m" map="00002100"/>
            <part name="dd2.17m" map="00210000"/>
            <part name="dd2.19m" map="21000000"/>
        </interleave>
        <interleave output="64">
            <part name="dd2.14m" map="00000021"/>
            <part name="dd2.16m" map="00002100"/>
            <part name="dd2.18m" map="00210000"/>
            <part name="dd2.20m" map="21000000"/>
        </interleave>
        <part name="dl-1425.bin" crc="d6cf5ef5" length="0x2000"/>
    </rom>
    <rom index="1"><part>00 FF</part></rom>
    <nvram index="2" size="128"/>
    <buttons names="Attack,Jump,Super,-,-,-,Start,Coin,Core credits,Test,Service" default="A,B,X,Start,Select,L2,R2,L3" count="3"/>
</misterromdescription>
"""
MISTER_ZIP_ORDER = ["ddsom.key"] + PROG + Z80 + QS + ["dd2.13m", "dd2.15m", "dd2.17m", "dd2.19m"] + GFX_HI


def rd(d, n):
    return open(os.path.join(d, n), "rb").read()


def crc(b):
    return "%08x" % (zlib.crc32(b) & 0xFFFFFFFF)


def wr(d, n, b):
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, n), "wb").write(b)


def fresh(d):
    if os.path.isdir(d):
        shutil.rmtree(d)
    os.makedirs(d)


def zip_files(path, src, names):
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        for n in names:
            zi = zipfile.ZipInfo(n, (1980, 1, 1, 0, 0, 0))
            zi.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(zi, rd(src, n))


def check_board_layout(d):
    """what the Darksoft / board layouts below are known to cover"""
    for n in GFX_HI:
        if set(rd(d, n)) != {0xFF}:
            sys.exit(f"{n} is not blank: graphics over 16 MB; the Darksoft flash numbering for that is not established")


def mame(enc, out):
    o = os.path.join(out, "mame", "ddsom"); fresh(o)
    for n in ALL + ["ddsom.key"]:
        wr(o, n, rd(enc, n))
    if os.path.exists(os.path.join(enc, "dl-1425.bin")):
        wr(o, "dl-1425.bin", rd(enc, "dl-1425.bin"))     # the user's DSP ROM, local runs only
    zip_files(os.path.join(out, "mame", "ddsom.zip"), o, ALL + ["ddsom.key"])


def hbmame(enc, out):
    o = os.path.join(out, "hbmame"); fresh(o)
    subprocess.run([sys.executable, "-I", os.path.join(os.path.dirname(__file__), "..", "hbmame", "make_entry.py"),
                    enc, o], check=True)


def mister(enc, out, title):
    o = os.path.join(out, "mister"); fresh(o)
    zip_files(os.path.join(o, "ff3ae.zip"), enc, MISTER_ZIP_ORDER)
    wr(o, title + ".mra", MRA.format(title=title).encode())


def darksoft(pho, out, name, region):
    check_board_layout(pho)
    if len(name) > 14 or len(region) != 1:
        sys.exit("Darksoft NAME: at most 14 characters and a one-letter region")
    folder = "".join(c for c in name.lower() if c.isalnum())
    o = os.path.join(out, "darksoft", folder); fresh(o)
    z80 = rd(pho, "dd2.01") + (rd(pho, "dd2.02") if any(rd(pho, "dd2.02")) else b"")   # (dd2.02 empty: dd2.01 alone)
    files = {"flash.01": z80 + b"\xff" * (FLASH - len(z80)),   # padded with $FF (Darksoft's own description, DarkMrSoft)
             "flash.02": b"".join(rd(pho, n) for n in PROG),
             "flash.03": rd(pho, "dd2.11m") + rd(pho, "dd2.12m")}
    for k, n in zip(("05", "07", "09", "11"), GFX_LO):
        files["flash." + k] = rd(pho, n)
    for n, b in files.items():
        assert len(b) == FLASH, (n, len(b))
        wr(o, n, b)
    assert crc(PHOENIX_KEY) == "2cf772b0"
    wr(o, "key", PHOENIX_KEY)
    wr(o, "NAME", (name.ljust(14) + "=" + region).encode("ascii"))
    return o


def from_darksoft(ds, out):
    """the Darksoft folder back into a ddsom MAME set (with the phoenix key): the check that the layout holds"""
    fresh(out)
    p = rd(ds, "flash.02")
    for i, n in enumerate(PROG):
        wr(out, n, p[i * 0x80000:(i + 1) * 0x80000])
    f1 = rd(ds, "flash.01")
    wr(out, "dd2.01", f1[:0x20000])   # $FF padding in the second 128 KB: the one-ROM layout (dd2.02 empty)
    wr(out, "dd2.02", bytes(0x20000) if f1[0x20000:0x40000] == b"\xff" * 0x20000 else f1[0x20000:0x40000])
    q = rd(ds, "flash.03"); wr(out, "dd2.11m", q[:0x200000]); wr(out, "dd2.12m", q[0x200000:])
    for k, n in zip(("05", "07", "09", "11"), GFX_LO):
        wr(out, n, rd(ds, "flash." + k))
    for n in GFX_HI:
        wr(out, n, b"\xff" * 0x200000)
    wr(out, "ddsom.key", rd(ds, "key"))


def board(src, out, sub, keyed):
    check_board_layout(src)
    o = os.path.join(out, sub); fresh(o)
    lines = ["socket (MAME name)  chip                               contents                              CRC32"]
    for n, chip, what in CHIPS:
        b = rd(src, n)
        wr(o, n, b)
        lines.append(f"{n:<19} {chip:<34} {what:<37} {crc(b)}")
    notes = ["", "Byte order: each file is the chip as MAME holds its dump (burn it as is, like any MAME set).",
             "Graphics and QSound sockets take mask ROMs on the original board: 27C322 / 27C160 EPROMs need adapters",
             "or a flash ROM board. The board must have ddsom's ROM layout (or a multi that maps it)."]
    if keyed:
        k = rd(src, "ddsom.key")
        wr(o, "ff3ae.key", k)
        cfg = k[0:6]
        row = ("{ 0x05,       { %s },  { %s },  { %s } }, // ff3ae.key (config row 0x05 = %s)" %
               (", ".join("0x%02x" % x for x in k[6:12]), ", ".join("0x%02x" % x for x in k[12:16]),
                ", ".join("0x%02x" % x for x in k[16:20]), cfg.hex()))
        assert cfg == bytes([0x0F, 0x00, 0x02, 0x40, 0x00, 0x08]), "key config not in openkey-cps2's table at row 0x05"
        wr(o, "openkey_row.txt", (row + "\n").encode())
        notes += ["", "Key: program ff3ae.key (MAME's 20-byte .key format) into the B-board with a CPS2 key programmer",
                  "(ArcadeHacker CPS2 key writer, or openkey-cps2: openkey_row.txt is its game_data row, in place of one",
                  "jumper slot). The encrypted program runs only once that key is in the board. The key's watchdog",
                  "(move.l #$46463341,d0) is not checked by MAME, HBMAME or jtcps2: a real B-board is its first test."]
    else:
        notes += ["", "No key: a Phoenix board (dead or no security battery) runs the plain program."]
    wr(o, "CHIPS.txt", ("\n".join(lines + notes) + "\n").encode())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("encrypted"); ap.add_argument("phoenix"); ap.add_argument("out")
    ap.add_argument("--only", default=",".join(TARGETS))
    ap.add_argument("--name", default="FF3 AE", help="Darksoft NAME title (14 characters at most)")
    ap.add_argument("--region", default="W")
    ap.add_argument("--title", default="Final Fight 3 Arcade Edition (CPS-2)", help="the MRA's name and file name")
    a = ap.parse_args()
    only = a.only.split(",")
    for t in only:
        if t not in TARGETS:
            sys.exit(f"unknown target {t} ({', '.join(TARGETS)})")
    for n in ALL:
        if rd(a.encrypted, n) != rd(a.phoenix, n) and n not in PROG:
            sys.exit(f"{n} differs between the encrypted and Phoenix sets: not one build")
    if "mame" in only: mame(a.encrypted, a.out)
    if "hbmame" in only: hbmame(a.encrypted, a.out)
    if "mister" in only: mister(a.encrypted, a.out, a.title)
    if "darksoft" in only:
        ds = darksoft(a.phoenix, a.out, a.name, a.region)
        chk = os.path.join(a.out, "darksoft_check", "ddsom")
        from_darksoft(ds, chk)
        for n in ALL:
            assert rd(chk, n) == rd(a.phoenix, n), f"Darksoft round trip: {n} differs"
    if "phoenix_board" in only: board(a.phoenix, a.out, "phoenix_board", keyed=False)
    if "bboard" in only: board(a.encrypted, a.out, "bboard", keyed=True)
    for t in only:
        print(f"{t:<14} {os.path.join(a.out, t)}")


if __name__ == "__main__":
    main()
