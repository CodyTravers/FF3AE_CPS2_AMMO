/* The game logic in FF3's main loop ($C0:1239) outside the tasks: the RNG's churn on input, the enemy the AI
 * looks at this frame, the stage clock, the sound effects' queue. Read from the 65816 code (captures/re/
 * c0_set2.txt), matched call by call against Mesen2 recordings (captures/ml; tools/harness/ff3_check.c). */
#include "p3.h"
#include "frame.h"
#include "obj.h"
#include "stage.h"
#include "sys.h"

/* $C0:14AA: the RNG steps once more while a pad is held (or the stage's flags $0404 bit 4 / $0405 bit 2) */
void rng_churn(void)
{
	if (r8(0x1e5a) | r8(0x1e5b) | r8(0x1e5c) | r8(0x1e5d) || (r8(0x0404) & 0x10) || (r8(0x0405) & 0x04)) rng();
}

/* $C0:1572: once two enemies' AI have run ($0462), the next enemy slot after $0461 that is an active enemy
 * (+00 bits 0 and 2) goes to $0460 (0 none); $0462 = 0 */
void ai_turn(void)
{
	unsigned x = 0;
	if (!(((r8(0x0462) - 2) & 0x80))) {
		unsigned a = r8(0x0461);
		for (unsigned y = 0; y < 6; y++) {
			if (a == 0x0a) a = 4;
			a = (a + 1) & 0xff;
			if ((r8(a << 8) & 0x05) == 0x05) { x = a << 8; break; }
		}
	}
	w16(0x0460, x);
	w8(0x0462, 0);
}

/* $C0:1623: the stage clock: $0404 counts the frames of a second (up to $044F; 0 waits for the HUD to show the
 * time, $C0:34DE), $0405 the seconds; at 0 the time is up (both players' +51 = $FF, or with $041B bit 6 the
 * stage's own end: $0DB0 <- $0450) */
void stage_clock(void)
{
	if (r8(0x041b) & 0x82) return;
	if (((r8(0x0500) | r8(0x0600)) & 0x08) | r8(0x0424) | r8(0x0426) | r8(0x041f)) return;
	if (p3_on() && (r8(P3) & 0x08)) return;
	if (!r8(0x0405) || !r8(0x0404)) return;
	w8(0x0404, r8(0x0404) + 1);
	if (r8(0x0404) != r8(0x044f)) return;
	w8(0x0404, 0);
	w8(0x0405, r8(0x0405) - 1);
	if (r8(0x0405)) return;
	if (r8(0x041b) & 0x40) {
		set8(0x041b, 0x80);
		w8(0x0db0, r8(0x0450)); w8(0x0db1, r8(0x0451)); w8(0x0db2, r8(0x0452));
	} else {
		w8(0x0551, 0xff);
		w8(0x0651, 0xff);
		if (p3_game()) w8(P3 + 0x51, 0xff);      /* (arcade: P3's time is up too) */
	}
}

/* $C0:277E: the next sound effect in the ring $1EAC (read index $1EAB) to the sound driver (paused: none) */
void sfx_consume(void)
{
	if (r8(0x0400) & 0x01) return;
	unsigned a = r8(0x1eab);
	if (a == r8(0x1eaa)) return;
	a = (a + 1) & 0x0f;
	w8(0x1eab, a);
	unsigned v = r16(0x1eac + a * 2);
	w16(0x0000, v);
	unsigned t = ((v - 3) & 0xff) * 2;
	w8(0x0001, cart8(0xc027cd + t) + r8(0x0001));
	snd_command(cart8(0xc027cc + t) ? 0x0b : 0x0a, r16(0x0000));
}

/* $C0:245B: the BG copies the area's sequence asks for (game/engine/seq.c ops 08 / 09 / 0A), a step a frame
 * while no other VRAM upload is going ($0FC0 = 0). $0DBA is the mode (1-7, $C0:2487 table); stage 1 uses 6 (a zero
 * fill of $0DB8 bytes at VRAM $0DB6, $C0:263B) and 7 ($40 bytes a frame from $0DB3 ($0DB5 bank) to VRAM $0DB6,
 * $C0:2670); with no mode running, the queue $0DC8 + $0DC6 (7-byte entries up to $0DC4: bytes left, source,
 * VRAM word; $200 bytes a frame, $C0:26C6). The VRAM writes are the platform's: it hears of each finished copy
 * through bg_copy_done (kind 6 / 7, 8 the queue; the VRAM word the copy's registers hold then).
 * Timing: on the SNES $0FC0 is the frame's other DMA ($C0:747F's chunks); the CPS-2 build has none, so a copy there
 * takes 27 frames where the SNES takes ~40-55 (the sequence's waits end sooner). */
__attribute__((weak)) void bg_copy_done(unsigned kind, unsigned vram)
{
	(void)kind;
	(void)vram;
}

void bg_copy_step(void)
{
	if (r16(0x0fc0)) return;
	unsigned mode = r8(0x0dba);
	if (mode) {
		switch (mode) {
		case 6:
			w8(0x0000, 0);
			w8(0x0001, 0);
			w8(0x0dba, 0);
			bg_copy_done(6, r16(0x0db6));
			return;
		case 7:
			w16(0x0db3, r16(0x0db3) + 0x40);
			w16(0x0db6, r16(0x0db6) + 0x20);
			w16(0x0db8, r16(0x0db8) - 0x40);
			if (!r16(0x0db8)) {
				w8(0x0dba, 0);
				bg_copy_done(7, r16(0x0db6));
			}
			return;
		default: {
			static const uint16_t at[5] = { 0x2495, 0x24c7, 0x2519, 0x2587, 0x258f };
			not_ported(mode <= 5 ? 0xc00000 | at[mode - 1] : 0xc02475);
		}
		}
	}
	unsigned x = r16(0x0dc6);
	if (x == r16(0x0dc4)) return;
	unsigned e = 0x0dc8 + x;
	unsigned left = r16(e), n;
	if (!((left - 0x200) & 0x8000)) {
		w16(e, left - 0x200);
		n = 0x200;
	} else {
		n = left;
		w16(e, 0);
	}
	w16(0x0000, n);
	if (r16(e)) {                                  /* not the last piece: the source (24-bit) and the target on */
		unsigned lo = r8(e + 2) + (n & 0xff);
		w8(e + 2, lo);
		unsigned mid = r8(e + 3) + (n >> 8) + (lo >> 8);
		w8(e + 3, mid);
		w8(e + 4, r8(e + 4) + (mid >> 8));
		w16(e + 5, r16(e + 5) + (n >> 1));
	} else {
		w16(0x0dc6, x + 7);
		bg_copy_done(8, r16(e + 5));
	}
}
