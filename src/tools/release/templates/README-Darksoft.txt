Darksoft CPS-2 Multi: NOT TESTED ON THE BOARD (we have no CPS-2 hardware).

@DSF@/ is the game in the layout open CPS-1-to-CPS-2 converters write for the Darksoft CPS-2
Multi: flash.01 (the sound program), flash.02 (the 68000 program, unencrypted), flash.03 (the
QSound samples), flash.05 / .07 / .09 / .11 (the graphics), key (the zero key, 20 bytes of FF:
the program is unencrypted, as Darksoft describes for keyless games) and NAME (the menu's name).
Each file is 4 MB, padded with FF. Copy the folder into the games folder of the Multi's microSD
card (FAT32) beside the other game folders. Darksoft's users report that adding a folder to a card
that already has games can misbehave; if so, format the card and copy every folder at once.

The Multi runs on a battery-less ("suicided") B-board set up as Darksoft's installation
instructions say (jumpers, PAL G or F + cable); such a board runs unencrypted programs, which is
why this folder carries the unencrypted program and the zero key (20 bytes of FF). A Multi with
the key-writing firmware (kits sold from October 2017, with its 4 wires fitted) writes that zero
key into the B-board when it loads the game, so the same folder works there too. Use a branded
microSD card and copy the files from Windows; on a Mac, run dot_clean on the card (it removes the
hidden ._ files) and eject it for Windows. A yellow or purple screen after loading means the board
needs a proper reset (Darksoft's instructions: EXC5).

Checked in emulation only: the files rebuilt from this folder run in MAME. If you try it on a
Multi, please tell us how it went, good or bad (BUG_REPORT.txt).
