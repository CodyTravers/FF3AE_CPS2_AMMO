Final Fight 3 Arcade Edition: @LABEL@
Build id: @LABEL@, @DATE@, game commit @COMMIT@ (pack: @NAME@; pack tools commit @PACKCOMMIT@)
Author: AMMO

@ABOUT@: Capcom's 1995 Super NES Final Fight 3, rebuilt from the ground up to run on a CPS-2 arcade board, the hardware of Street Fighter Alpha and Dungeons & Dragons: Shadow over Mystara. @ASK@.

It follows Final Fight 2 Arcade Edition (FF2AE, on the CPS-1): a coin-op game from attract mode to the ending, up to three players at once, its own music and sound on the board's QSound chip.

The game shows this text at power-on:

    DISCLAIMER
    THIS WORK IS NEITHER OFFICIAL NOR LICENSED BY CAPCOM.
    THIS IS A FREE FAN GAME.
    AMMO DOES NOT HOLD ANY COPYRIGHT OVER THE ASSETS AND THE FINAL FIGHT TRADEMARK, AS THESE ARE ALL PROPERTIES OF CAPCOM.

ABOUT THIS PORT
---------------
Final Fight 3 Arcade Edition (FF3AE) brings Capcom's Super NES Final Fight 3 to the CPS-2. The
game's logic was rewritten in C for the CPS-2's 68000, step by step against the Super NES game,
and its graphics, music and sound were converted from the cartridge to the CPS-2's formats.

It is a close port: Guy, Haggar, Lucia and Dean, the stages, the two routes, the bosses, the
cutscenes and the endings are the Super NES game's. Around it is an arcade shell, FF2AE's: the
power-on notice, the title, the demo, the score table, coins and credits, the character select,
continues, GAME OVER, the initials entry and the service menu.

Where the CPS-2 differs from the Super NES:
- Screen: 384 x 224 pixels against the Super NES's 256 x 224; the art was adapted to the wider
  screen.
- Players: up to three at once (the Super NES allows two).
- Sound: the Super NES plays 8 sampled voices; the CPS-2's QSound plays 16. Every song and
  effect was converted from the cartridge's own samples and sequences.

WHAT IS IN THE PACK
-------------------
The game uses the ROM layout of Dungeons & Dragons: Shadow over Mystara ("ddsom"), a CPS-2 game
with four player inputs. Its program is encrypted under FF3AE's own CPS-2 key (the Phoenix and
Darksoft files: unencrypted).

  README.txt       this file
  LICENSE.txt      the licence of FF3AE's own code (GNU GPL, version 2 or later)
@3P{@
  THIRD_PARTY_NOTICES.txt  the licence of each third-party part this pack holds (emulator,
                   core, library) and where its source code is
  THIRD-PARTY.txt  where each emulator, core or library in this pack comes from, with checksums
@}3P@
@NO3P{@
  THIRD_PARTY_NOTICES.txt  what in this pack is not AMMO's
@}NO3P@
  BUG_REPORT.txt   a bug report template
  TESTING.txt      a test checklist
  CHECKSUMS.txt    MD5 of every file in the pack
  MAME/roms/ddsom.zip          the game for MAME (0.264 tested), as the set "ddsom"
  HBMAME/roms/@HBSET@.zip      the game for HBMAME, as its own set "@HBSET@"; HBMAME/source:
                   the driver entry and build files an HBMAME needs to list it
@MAME,MAC,HB{@
  Linux/, Windows/, macOS/     emulators ready to run (see THIRD-PARTY.txt)
@}MAME,MAC,HB@
@CORE{@
  MiSTer/          the MRA, the ROM zip and the JTCPS2 core this game was tested with
@}CORE@
@NOCORE{@
  MiSTer/          the MRA and the ROM zip for the JTCPS2 core
@}NOCORE@
  Darksoft/@DSF@/  the game folder for Darksoft's CPS-2 Multi (not tested on the board)
  Boards/Phoenix   EPROM images for a Phoenix (keyless) CPS-2 B-board (not tested on a board)
  Boards/B-board   EPROM images and the key for a keyed CPS-2 B-board (not tested on a board)

THE QSOUND ROM (dl-1425.bin) IS NOT IN THE PACK
-----------------------------------------------
Every CPS-2 game needs the QSound chip's own program, dl-1425.bin. It is not part of this game:
it is in MAME's "qsound" set (qsound.zip), which every CPS-2 user of MAME, HBMAME or MiSTer
already has. This pack does not include it. Put your own qsound.zip beside the game's zip:
  MAME / HBMAME:  in the same roms folder as ddsom.zip / @HBSET@.zip
  MiSTer:         in games/mame (most MiSTer arcade setups have it there already)
A real board or the Darksoft Multi needs nothing: the chip holds it.

PLAYING ON MAME
---------------
MAME 0.264 is the version this game was tested on.
1. Copy your qsound.zip into MAME/roms (beside this pack's ddsom.zip).
2. Run:  mame ddsom -rompath "<this pack>/MAME/roms"
@MAME,MAC{@
   (or start a MAME folder's "Play FF3AE" launcher).
@}MAME,MAC@
MAME warns that ddsom has wrong checksums (and lists the files): it expects Capcom's Dungeons &
Dragons ROMs, and these are this game's. Expected; press a key or OK to go on.

Do not copy this pack's ddsom.zip into another MAME's roms folder: it would replace the real
Dungeons & Dragons: Shadow over Mystara set. Keep it in its own folder and name that folder
with -rompath, as above.

MAME keeps the game's settings and high scores in its nvram folder (the CPS-2
board's EEPROM). Deleting nvram/ddsom gives back the factory settings.

HBMAME: the set "@HBSET@" is listed only by an HBMAME built with this game's driver entry
(HBMAME/source: build_hbmame.sh adds it to HBMAME's source and builds it).
@HB{@
This pack's Linux/HBMAME or Windows/HBMAME is one, built for this pack's files.
@}HB@
Copy your qsound.zip into its roms folder too. HBMAME's @HBSET@.zip and the MiSTer's
@SET@.zip are different files (each holds the game under the names its emulator wants): keep
each in its own place.

PLAYING ON MISTER
-----------------
Copy the MiSTer folder's contents to the SD card's root (/media/fat):
  _Arcade/@MRA@ and games/mame/@SET@.zip,
and make sure games/mame holds your qsound.zip. The MRA runs Jotego's JTCPS2 core.
@CORE{@
_Arcade/cores/jtcps2.rbf in this pack is the build the game was tested with (THIRD-PARTY.txt
names it): copying it replaces the jtcps2.rbf in your _Arcade/cores, which other CPS-2 games use
too. Leave it out to keep the core your MiSTer's updater installed.
@}CORE@
@NOCORE{@
It is jtcps2.rbf in _Arcade/cores, as installed by the MiSTer's updater.
@}NOCORE@
Cold-boot the MiSTer after copying a new ROM zip, then load the game from the arcade list.

DARKSOFT CPS-2 MULTI AND REAL BOARDS: NOT TESTED
------------------------------------------------
We have no CPS-2 hardware. The Darksoft folder and the two board folders are built from the same
files as the MAME set and checked in emulation only: the files rebuilt from the Darksoft folder
(the unencrypted program, as on the Phoenix board) run in MAME. Nobody has run them on a board
yet. If you do, please tell us how it went, good or bad.
  Darksoft: see Darksoft/README-Darksoft.txt.
  Phoenix B-board (no key, or a dead battery): Boards/Phoenix, CHIPS.txt lists each socket.
  Keyed B-board: Boards/B-board, with the key to program into the board (CHIPS.txt says how).

CONTROLS
--------
Three buttons:  1 Attack   2 Jump   3 Super
Dash: tap Left or Right twice.

MAME and HBMAME default keys (change them in the emulator's menu, Tab -> Input Settings):

              Player 1          Player 2               Player 3
  Move        Arrow keys        R F D G                I K J L
                                (up down left right)   (up down left right)
  Attack      Left Ctrl         A                      Right Ctrl
  Jump        Left Alt          S                      Right Shift
  Super       Space             Q                      Enter
  Coin        5                 6                      7
  Start       1                 2                      3

  Service coin 9. Test switch F2. Reset F3. Pause P. Menu Tab. Screenshot F12.
  Video Shift+F12 (start / stop). Quit Esc. Game pads: the first three pads are players 1-3.
  The set has a fourth player's inputs (Dungeons & Dragons is a 4-player game); the game uses
  three.

MiSTer: map the pad's buttons in MiSTer (Attack, Jump, Super, Start, Coin); player 3 is the third
pad. The core also takes MAME's keys on a keyboard.

1, 2 OR 3 PLAYERS
-----------------
The factory setting is a 2-player cabinet. For 3 players set PLAYERS to 3 in the service menu's
DIP SWITCH screen (below); the setting is kept by the board (MAME: its nvram folder). A player can
join a game already running with a credit and Start.

Two or three players (CPU partners too) may pick the same fighter: the second and third wear
different colours, red, blue or green.

CONTINUES AND THE ENDINGS
-------------------------
Every player starts with 5 lives, as on the Super NES. What happens when they are gone depends on
how many people are playing:
  One player, alone or with CPU partners: the Super NES game's own continue screen. CONTINUE?
    counts from 10 down to 0; Start with a credit, or with free play, opens PLAYER SELECT, where
    the fighter may be changed, and the player drops back in where they fell.
  Two or three players: no screen. CONTINUE? counts in that player's own box at the top while the
    others play on; Start with a credit continues from there. The game is over when every count
    has run out.
If the last life goes as an area ends, whoever continues starts the next area. CPU partners
continue by themselves, at no credit.

The ending: your fighter and the route you took (the ship or the bus) pick its pages, as on the
Super NES. How long it is depends on the continues used in the whole game, all players added
together:

  none          the full ending: your fighter's page, the route's epilogue, END, and the
                congratulations
  one           your fighter's page and the congratulations
  two or more   the congratulations

SETTINGS (THE DIP SHEET)
------------------------
A CPS-2 board has no DIP switches: the settings live in the board's EEPROM. Change them in the
service menu: press the test switch (F2 in MAME) in the attract and choose 6 DIP SWITCH. Player
1 up / down picks a setting, buttons 1 and 2 change it, Start leaves; the settings are saved when
you leave.

  COIN A                    1 coin 1 credit* (4 coins 1 credit ... 1 coin 6 credits)
  COIN B                    1 coin 1 credit*
  2 CREDITS TO START        OFF*, ON (a start costs 2 credits, a continue 1)
  FREE PLAY                 OFF*, ON
  PLAYERS                   2*, 3
  DEMO SOUNDS               ON*, OFF
  ALLOW CONTINUE            YES*, NO (NO: no player may continue; CPU partners still do)
  (* factory setting)

FF2AE's other settings (lives, difficulty, extra life, infinite time, players hit each other,
freeze) are not offered: FF3AE keeps the Super NES game's own rules for them.

Service menu (FF2AE's): 1 INPUT, 2 OUTPUT, 3 SOUND & VOICE, 4 COLOR BAR, 5 DOT CROSS HATCH,
6 DIP SWITCH, 7 MEMORY CHECK, 8 CPU PARTNERS, 9 EXIT. Player 1 up / down chooses, button 1 selects.
  CPU PARTNERS  OFF, P2, P2+P3*: computer partners (the Super NES's AUTO 2P PLAY) for a player 1
                game: the most a player may choose. A single player's Start opens a menu on the
                title, 1 PLAYER / 1P + CPU / 1P + 2 CPU; player 1 then picks the partners' cards on
                the select (COM), at no credit. They show CPU in their HUD box, continue by
                themselves (dropping in like a join), and their scores never enter the table; a
                coin and that player's Start takes one over (an in-game select, 5 lives, score 0);
                the game ends when no human continues. OFF: no menu. PARTNER LEVEL WEAK, NORMAL*,
                STRONG.
  OUTPUT        the coin counters and COIN LOCK 1P / 2P / 3P (a locked slot takes no coins)
  SOUND & VOICE codes 01-15 play the music, codes 21-65 the sounds: the Super NES option
                menu's own sound test lists (a few codes are empty there too)

KNOWN ISSUES
------------
- MAME (ddsom) reports wrong checksums: expected (see PLAYING ON MAME).
- The Darksoft, Phoenix and B-board files are untested on hardware; the key's watchdog check is
  run by no emulator, so a keyed B-board is its first test.
- The attract shows the title, the demo and the score table; the Super NES's story intro is not
  in it.

BUG REPORTS
-----------
Found something wrong? Fill in BUG_REPORT.txt, one report per bug, and send it through the issue
tracker at @REPO@. What helps most:
  - screenshots: F12 in MAME / HBMAME (saved in snap/);
  - videos: Shift+F12 starts and stops a recording (snap/);
  - input recordings: start MAME with  -record <name>.inp,
    play until the bug happens, quit with Esc; the recording is in inp/. Send it with the build
    id above: we play it back on the same build to see the bug ourselves;
  - for a crash or freeze: the last screen, and what you pressed just before.

SOURCE CODE
-----------
FF3AE's complete source code, and the tools that build these ROM files from your own copy of the
Super NES game, are at @REPO@. The repository holds no Capcom data.

LICENCE AND CREDITS
-------------------
Final Fight 3 Arcade Edition: ported to the CPS-2 by AMMO, 2026 (the title screen's CPS2 PORT BY
AMMO 2026). Final Fight 3 is Capcom's: its game, characters, graphics, music and sound.

FF3AE's own code (the game program, the conversion and build tools, the HBMAME driver entry, the
launchers and the MRA) is by AMMO, and is free software under the GNU General Public License,
version 2 or (at your option) any later version (SPDX: GPL-2.0-or-later). See LICENSE.txt.

The game's ROM files in this pack (MAME/roms/ddsom.zip, HBMAME/roms/@HBSET@.zip,
MiSTer/games/mame/@SET@.zip, the Darksoft and Boards folders) hold Capcom's graphics, music, sound
and data from Final Fight 3, converted. Those bytes are Capcom's. They are not AMMO's, AMMO does
not license them, and the licence above covers only AMMO's code. Final Fight 3 and the Final
Fight trademark are the property of Capcom. This work is neither official nor licensed by Capcom.

@3P{@
The emulators, the MiSTer core and the libraries this pack holds are their authors' work under
their own licences: see THIRD_PARTY_NOTICES.txt.
@}3P@
