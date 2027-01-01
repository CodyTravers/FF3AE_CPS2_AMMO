# Final Fight 3 Arcade Edition: ROM builder

Final Fight 3 Arcade Edition (FF3AE) is Capcom's 1995 Super NES game Final Fight 3, ported by AMMO to a Capcom CPS-2
arcade board: the hardware of Street Fighter Alpha and Dungeons & Dragons: Shadow over Mystara. The game was rebuilt
from the ground up as a coin-op game: its logic rewritten in C for the board's 68000, attract mode to ending, up to
three players at once, and its music and sound on the board's QSound chip. It uses the ROM layout of Dungeons &
Dragons: Shadow over Mystara ("ddsom"), so it runs on MAME and HBMAME, on MiSTer (the JTCPS2 core), on Darksoft's
CPS-2 Multi and on CPS-2 B-boards. It follows Final Fight 2 Arcade Edition (FF2AE), the same work on the CPS-1.

This repository builds the game's ROM files from **your own copy of the Super NES game**.

**It contains no Capcom copyrighted material, and it can be freely distributed.** Every Capcom graphic, sound and
data byte in the output is read from the Final Fight 3 ROM you supply, on your own computer, at build time. The
repository and its Docker image hold only the game's source code, the conversion tools and a standard Linux
toolchain. Neither holds the QSound chip's own program (`dl-1425.bin`), and the build does not need it (see "The
QSound ROM").

## Quick start: make the ROMs from the image file

You need an Intel or AMD PC with Windows 10/11 or Linux, Docker (on Windows: [Docker Desktop](https://www.docker.com/products/docker-desktop/), started), and your own **Final Fight 3 (USA)** Super NES ROM.

1. Make a folder named `ff3ae`, and inside it a folder named `in`. Put your ROM in `in` and name it `ff3.sfc`.
2. Put the builder's image file, `ff3ae-builder.tar.gz` (from this repository's Releases page, <https://github.com/CodyTravers/FF3AE_CPS2_AMMO/releases>), in the
   `ff3ae` folder.
3. Open a terminal in the `ff3ae` folder (Windows: PowerShell) and load the builder. You only do this once:

   ```
   docker load -i ff3ae-builder.tar.gz
   ```

4. Make the ROMs.

   Windows (PowerShell):

   ```
   mkdir out
   docker run --rm -v "${PWD}\in:/in:ro" -v "${PWD}\out:/out" ff3ae-builder
   ```

   Linux:

   ```
   mkdir -p out
   docker run --rm --user "$(id -u):$(id -g)" -v "$PWD/in:/in:ro" -v "$PWD/out:/out" ff3ae-builder
   ```

   It takes about 10 to 15 minutes. The last line should read `RESULT: every file matches the official build`.
5. The ROMs are in `out`, one folder per system: `MAME`, `HBMAME`, `MiSTer`, `Darksoft` and `Boards`. See "What comes
   out" for where each one goes. MAME, HBMAME and MiSTer also need your own `qsound.zip` (see "The QSound ROM").
   HBMAME needs a build that has the `ff3ae` game added: standard HBMAME does not include it, and the files to add
   it are in `out/HBMAME/source` (see "HBMAME needs the ff3ae entry").

Podman, Fedora and other SELinux systems, and building the image yourself instead of loading the file, are covered in
"Steps" below.

## About this port

Final Fight 3 Arcade Edition brings Capcom's Super NES Final Fight 3 to the CPS-2. The game's logic was rewritten in
C for the CPS-2's 68000, step by step against the Super NES game, and its graphics, music and sound were converted
from the cartridge to the CPS-2's formats.

It is a close port: Guy, Haggar, Lucia and Dean, the stages, the two routes, the bosses, the cutscenes and the
endings are the Super NES game's. Around it is an arcade shell, FF2AE's: the power-on notice, the title, the demo,
the score table, coins and credits, the character select, continues, GAME OVER, the initials entry and the service
menu.

Where the CPS-2 differs from the Super NES:

- **Screen.** 384 × 224 pixels against the Super NES's 256 × 224; the art was adapted to the wider screen.
- **Players.** Up to three at once (the Super NES allows two), and computer partners for a one-player game, as the
  Super NES's AUTO 2P PLAY (the service menu's CPU PARTNERS).
- **Sound.** The Super NES plays 8 sampled voices; the CPS-2's QSound plays 16. Every song and effect was converted
  from the cartridge's own samples and sequences.

## Legal note

FF3AE is a free fan project. It is not official, and it is not licensed, endorsed or supported by Capcom. Capcom owns
Final Fight 3, the Final Fight trademark and every one of the game's assets: its graphics, music, sound and data.

No ROMs and no Capcom data are included here, and none will be provided. Please do not ask for them. To use this
builder you must own the Super NES game and supply your own, legally obtained dump of it.

The game shows this text at power-on:

```
DISCLAIMER
THIS WORK IS NEITHER OFFICIAL NOR LICENSED BY CAPCOM.
THIS IS A FREE FAN GAME.
AMMO DOES NOT HOLD ANY COPYRIGHT OVER THE ASSETS AND THE FINAL FIGHT TRADEMARK, AS THESE ARE ALL PROPERTIES OF CAPCOM.
```

## Requirements

- An x86-64 PC (Intel or AMD) running Windows 10 or 11 or Linux. ARM computers (Apple Silicon Macs, ARM Windows
  laptops) are not supported.
- Windows: [Docker Desktop](https://www.docker.com/products/docker-desktop/) with its WSL 2 back end.
  Linux: Docker Engine or Podman.
- About 4 GB of free memory and 2 GB of free disk space.
- **Final Fight 3 (USA) for the Super NES**, unmodified, as a file named `ff3.sfc`:

  | | |
  | --- | --- |
  | Size | 3,145,728 bytes (3 MB, HiROM) |
  | CRC32 | `a916e708` |
  | SHA-1 | `09d542fbb06dcafec26602bdc626bcdaf56b23cb` |
  | SHA-256 | `f9dac709b2c2859f828103a0dd980716817e2bde3b9d7e2fdea36e9bb9bed7f2` |

  A copy with a 512-byte copier header (3,146,240 bytes) is accepted too: the header is dropped. Rename your file to
  `ff3.sfc` if it has another name. Other regions, revisions, patched ROMs and bad dumps are refused.
- **To play on MAME, HBMAME or MiSTer:** your own MAME `qsound.zip` (see "The QSound ROM"). The builder itself needs
  only the Super NES ROM.

## Steps

### 1. Prepare a folder

Make a working folder with an `in` folder inside it, and put your ROM there:

```
ff3ae/
  in/
    ff3.sfc          your Final Fight 3 (USA) ROM
```

Nothing else in `in` is read.

### 2. Get the builder image (once)

Build the image from this repository's `Dockerfile` (the newest source), or load the ready-made image file (version
1.0). At the same version both give the same tools and the same output.

**Build it from the Dockerfile (the main way).** Clone or download this repository, open a terminal in its folder,
and run:

```
docker build -t ff3ae-builder .
```

(Podman: `podman build -t ff3ae-builder .`.) This downloads Ubuntu 24.04 and its packages, at the fixed versions the
`Dockerfile` pins, and takes a few minutes.

**Or load the image file (a convenience download).** Download `ff3ae-builder.tar.gz` from this repository's Releases
page, <https://github.com/CodyTravers/FF3AE_CPS2_AMMO/releases>, into the working folder. The version 1.0 file's SHA-256
is `03298c1c34ee2dfc96240640d4a2d6f0a974beb44a8eee43e6e32fbb432af976`. It builds version 1.0: the source here is newer
(the Super NES's own continue screen, two or three players on one character in different colours, and fixes), so its
files differ from this repository's `expected_hashes.txt`; they match the list in the `v1.0` tag. Then:

- Windows (PowerShell, in the working folder): `docker load -i ff3ae-builder.tar.gz`
- Linux, Docker: `docker load -i ff3ae-builder.tar.gz`
- Linux, Podman: `podman load -i ff3ae-builder.tar.gz`

### 3. Run it

Open a terminal in the working folder (the one that holds `in`).

**Windows** (PowerShell, Docker Desktop running):

```
mkdir out
docker run --rm -v "${PWD}\in:/in:ro" -v "${PWD}\out:/out" ff3ae-builder
```

**Linux, Docker:**

```
mkdir -p out
docker run --rm --user "$(id -u):$(id -g)" -v "$PWD/in:/in:ro" -v "$PWD/out:/out" ff3ae-builder
```

**Linux, Podman** (rootless; the `:Z` labels are needed on SELinux systems such as Fedora and are harmless elsewhere):

```
mkdir -p out
podman run --rm -v "$PWD/in:/in:ro,Z" -v "$PWD/out:/out:Z" ff3ae-builder
```

On a Linux system with SELinux enforcing (Fedora, RHEL and similar), Docker needs the same labels: add `,Z` to the
`in` volume and `:Z` to the `out` volume as in the Podman line, or the builder cannot read your ROM (it then stops
with exit code 2, as for a refused ROM).

A loaded image file is named `docker.io/library/ff3ae-builder:latest`; if your Podman does not find `ff3ae-builder`
by that short name, give the full name instead.

The builder needs no network connection (you can add `--network=none`). A build takes about 10 to 15 minutes. It
prints each step, and its last line says whether the result matches the official build (see "Exit codes").

## What comes out

Everything is written to `out/`:

| Path | For |
| --- | --- |
| `MAME/roms/ddsom.zip` | MAME 0.264 or later: the game as the `ddsom` set |
| `HBMAME/roms/ff3ae.zip` | HBMAME with the `ff3ae` driver entry: the game as its own set `ff3ae` |
| `HBMAME/source/` | the `ff3ae` driver entry (`ff3ae_entry.inc`) and the files that build an HBMAME with it |
| `MiSTer/_Arcade/Final Fight 3 Arcade Edition (CPS-2).mra` | MiSTer: the MRA, for the JTCPS2 core |
| `MiSTer/games/mame/ff3ae.zip` | MiSTer: the ROM zip the MRA loads |
| `Darksoft/ff3ae/`, `Darksoft/README-Darksoft.txt` | Darksoft CPS-2 Multi: the game folder and how to install it |
| `Boards/Phoenix/` | EPROM images for a Phoenix (keyless) CPS-2 B-board: the unencrypted program; `CHIPS.txt` lists each socket |
| `Boards/B-board/` | EPROM images for a keyed CPS-2 B-board, with the key to program into it (`ff3ae.key`, `openkey_row.txt`; `CHIPS.txt` says how) |
| `SHA256SUMS.txt` | the SHA-256 of every file above |

These are the same files, byte for byte, as the ROM folders of FF3AE's release pack.

- **MAME:** keep `ddsom.zip` in a ROM folder of its own, never over a real Dungeons & Dragons: Shadow over Mystara
  set, put your `qsound.zip` beside it, and start `mame ddsom -rompath <that folder>`. MAME reports wrong checksums
  for the game files, because they are not Dungeons & Dragons'; that is expected, and the game runs. MAME keeps the
  game's settings and high scores in `nvram/ddsom` (the board's EEPROM).
- **HBMAME:** copy `ff3ae.zip` and your `qsound.zip` into HBMAME's `roms` folder. Your HBMAME must have the `ff3ae`
  driver entry (below).
- **MiSTer:** copy the `MiSTer` folder's contents to the root of the SD card (`/media/fat`), make sure `games/mame`
  holds your `qsound.zip`, cold-boot the MiSTer, and load the game from the arcade list. The JTCPS2 core is not
  included; it comes with MiSTer's own updates.
- **Darksoft CPS-2 Multi:** copy `ff3ae/` into the `games` folder of the Multi's microSD card; read
  `README-Darksoft.txt` first. Not yet tested on a Multi.
- **Real boards:** burn the files of `Boards/Phoenix` (a Phoenix or battery-less B-board) or `Boards/B-board` (a keyed
  board: program the key first) as `CHIPS.txt` lists them. Not yet tested on a board.

The game starts as a 2-player cabinet. For 3 players, set PLAYERS to 3 in the service menu's DIP SWITCH screen (the
test switch, F2 in MAME and HBMAME, during the attract). A CPS-2 board has no DIP switches: the settings live in the
board's EEPROM. The service menu's CPU PARTNERS setting gives a one-player game computer partners (factory setting:
up to two).

## The QSound ROM (dl-1425.bin)

Every CPS-2 game needs the QSound chip's own program, `dl-1425.bin`. It is Capcom's and not part of this game: it is in
MAME's `qsound` set (`qsound.zip`), which every CPS-2 user of MAME, HBMAME or MiSTer already has.

- **The builder does not need it.** No step of the build reads it, and nothing the builder writes contains it: the
  builder checks every output file, and every file inside each zip, for it by name and by CRC32 (`d6cf5ef5`). Do not
  put `qsound.zip` in `in`; it is not used.
- **To play, add your own `qsound.zip`:** MAME and HBMAME, in the same `roms` folder as the game's zip; MiSTer, in
  `games/mame` (the MRA reads `ff3ae.zip|qsound.zip`). A real board or a Darksoft Multi needs nothing: the chip holds
  it.

## HBMAME needs the ff3ae entry

Standard HBMAME does not list the game. `out/HBMAME/source` holds what an HBMAME needs to list it:

- `ff3ae_entry.inc`, the driver entry: the set `ff3ae` with every file's CRC32 and SHA-1, made from these very files.
  It is appended to HBMAME's `src/hbmame/drivers/cps2mis.cpp`, and `ff3ae` is added after `ddsom` in
  `src/hbmame/hbmame.lst`;
- `ff3ae.lua` and `ff3ae.flt`, a small build target with only the CPS-2 driver;
- `sdl_ttf_stub.h`, the SDL2_ttf declarations MAME's font code needs when only the runtime library is installed;
- `build_hbmame.sh`, which does all of the above to HBMAME's source at commit `1b3a45e64457` (0.289.6x; a
  `git archive` of it named `hbmame-1b3a45e6.tar.gz`, beside the files in a folder mounted at `/w`) and builds
  `hbmameff3ae` (Linux, SDL) on Ubuntu 24.04 with HBMAME's build dependencies.

Because the entry carries the files' checksums, an HBMAME built for one build of the game reports wrong checksums for
another; with the official build's entry it matches these files exactly.

## Exit codes and the ROM check

The first step checks your ROM: its size, its internal header (HiROM, region, checksum), then its CRC32, SHA-1 and
SHA-256. If anything differs, the builder prints `ROM REFUSED:` with the reason, writes nothing, and stops.

| Exit code | Meaning |
| --- | --- |
| 0 | built, and every output file matches the official build |
| 2 | ROM refused (wrong file, wrong region or revision, modified or bad dump, or no `ff3.sfc` in `in/`) |
| 3 | built, but some files differ from the official build (they are listed) |
| any other | the build failed (the last lines of the failing step's log are printed) |

On Linux the exit code is in `$?` after the run; in PowerShell it is in `$LASTEXITCODE`.

## Checking the output

`expected_hashes.txt` in this repository holds the SHA-256 of every file of the official build. At the end of every run
the builder writes `out/SHA256SUMS.txt` and compares it with that list. It prints `RESULT: every file matches the
official build` (exit 0), or lists each file that differs (exit 3).

To check the files yourself on Linux:

```
grep -v '^#' expected_hashes.txt | (cd out && sha256sum -c -)
```

On Windows, `Get-FileHash -Algorithm SHA256 <file>` in PowerShell prints one file's SHA-256, to compare with the list.

## Licence

SPDX-License-Identifier: GPL-2.0-or-later

The code in this repository (the game's source in `src/game`, the tools in `src/tools` and the builder's own scripts)
is by AMMO and is free software: you can redistribute it and/or modify it under the terms of the GNU General Public
License as published by the Free Software Foundation, either version 2 of the License, or (at your option) any later
version. It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied
warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See `LICENSE` for the full text. A few files are
other people's work under their own licences (the CPS-2 cipher port, `src/tools/cps2/cps2crypt.py`, is BSD-3-Clause,
from MAME): see `THIRD_PARTY_NOTICES.md`.

The licence covers AMMO's code only. Final Fight 3 and all of its graphics, music, sound and data belong to Capcom.
They are not part of this repository, they are not covered by this or any other licence here, and the ROM files you
build hold Capcom's data from your own copy of the game: they are for your own use. The Docker image's operating
system and tools come under their own licences: see `THIRD_PARTY_NOTICES.md`, which also says where to get their
source code.

## Credits

- Final Fight 3 Arcade Edition: AMMO.
- Final Fight 3: Capcom.
- MAME and HBMAME (Robbbert), the reference for how the CPS-2 works and the emulators the game was tested on; MAME's
  CPS-2 decryption (Paul Leaman, Andreas Naive, Nicola Salmoria, Charles MacDonald), ported for the build's
  encryption; JTCPS2 by Jotego for MiSTer; Darksoft's CPS-2 Multi.
- The tools in the Docker image: Ubuntu 24.04, GCC and GNU binutils (the 68000 program), SDCC (the Z80 sound
  program), Python with NumPy and Pillow (the conversion tools), and GNU awk.

## For maintainers

`src/` is a copy of the main FF3AE repository's `game/` and `tools/` folders at the commit named in
`src/SOURCE_COMMIT`, less the development-only scripts the build never runs. After `src/` is updated,
`expected_hashes.txt` is remade from a reference run of `build.sh` outside the image
(`FF3AE_SRC=src FF3AE_IN=<in> FF3AE_OUT=<out> ./build.sh`; then its `SHA256SUMS.txt`), and `make_dist.sh` exports the
built image as `dist/ff3ae-builder.tar.gz`. `tools/scan_capcom_bytes.py --ref <ff3.sfc> <paths>` is the check that no
Capcom data is in the repository or the image: it compares every file against your own ROM, given on its command line
(`--image` for an image's root).
