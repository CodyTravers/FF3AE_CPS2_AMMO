/* The stage's events ($C0:D02F, a task): the GO arrow when the camera is free to move on, the round's title
 * ($0426 = n: "ROUND n", blinked twice) and the round clear ($0424 = n: the clear jingle and its text for 60 steps
 * of 4 frames). The stage sequence (seq.c, commands $19 / $11) starts the last two and waits for this task to
 * clear $0426 / $0424.
 * The texts go to the BG3 queue at $1300 ($1E4A / $1E53 = $1300 when there is one; the main loop sends it to VRAM
 * and clears them) except the round title, which the SNES writes straight to VRAM after waiting for the vertical
 * blank inside its slice: here that wait is the end of the slice (the platform draws the title from $0426 /
 * $0449). */
#include "p3.h"
#include "event.h"
#include "mem.h"
#include "stage.h"
#include "sys.h"

static int queue_busy(void) { return (r16(0x1e4a) | r16(0x1e53) | r16(0x0fc0)) != 0; }

/* $C0:D126: the arrow (or its blank) into the queue: a 4 x 3 block at VRAM y, its 12 tiles from $C0:D1D1 + x */
static void arrow(unsigned vram, unsigned x)
{
	w16(0x1e4a, 0x1300);
	w8(0x1e4c, 0);
	w16(0x1300, 4);
	w16(0x1302, 3);
	w16(0x1304, vram);
	for (unsigned k = 0; k < 12; k++) w16(0x1306 + 2 * k, cart16(0xc0d1d1 + x + 2 * k) | 0x2000);
	w16(0x131e, 0);
}

/* $C0:D39C: "ROUND CLEAR" with the round's number into the queue, its colour by $0425 bit 0 (blinking) */
static void clear_text(void)
{
	w16(0x0000, r8(0x0425) & 1 ? 0x2c00 : 0x3c00);
	unsigned c = r16(0x0000);
	w16(0x1e4a, 0x1300);
	w8(0x1e4c, 0);
	unsigned y = 0x1300;
	w16(y, 8); w16(y + 2, 2); w16(y + 4, 0x5d87); y += 6;
	for (unsigned k = 0; k < 8; k++, y += 2) w16(y, (c | 0xc0) + k);
	for (unsigned k = 0; k < 8; k++, y += 2) w16(y, (c | 0xc0) + 16 + k);
	w16(y, 2); w16(y + 2, 2); w16(y + 4, 0x5d8f); y += 6;
	unsigned n = (cart8(0xc03eeb + r8(0x0424)) | c) & 0xFFFF;
	w16(y, n); w16(y + 2, n + 1); w16(y + 4, n + 0x10); w16(y + 6, n + 0x11); y += 8;
	w16(y, 8); w16(y + 2, 2); w16(y + 4, 0x5d91); y += 6;
	for (unsigned k = 0; k < 8; k++, y += 2) w16(y, (c | 0xc8) + k);
	for (unsigned k = 0; k < 8; k++, y += 2) w16(y, (c | 0xc8) + 16 + k);
	w16(y, 0);
}

/* the scene list's place (the 65816's X; across a frame wait it is in $0490) */
static unsigned scene_x;
/* byte 1 of a scene command: 0 always, 1 / 2 only while that player is in */
static int scene_player(unsigned x)
{
	unsigned c = cart8(0xc0d9c5 + x);
	if (!c) return 1;
	return (r8(c == 1 ? 0x0500 : 0x0600) & 0x01) != 0;
}

/* $C0:3718: n (0-9,999) as 4 BCD digits ($9999 above) */
static unsigned bcd4(unsigned n)
{
	n &= 0xFFFF;
	if (!n) return 0;
	if (n >= 0x270f) return 0x9999;
	unsigned r = 0;
	for (; (int16_t)(n - 1000) >= 0; n -= 1000) r += 0x1000;
	for (; (int16_t)(n - 100) >= 0; n -= 100) r += 0x0100;
	for (; (int16_t)(n - 10) >= 0; n -= 10) r += 0x0010;
	return r + n;
}
/* a 2 x 2 digit tile at VRAM v: t, t + 1 above, t + $10, t + $11 below */
static void digit_put(unsigned v, unsigned t)
{
	vram_put(v, t); vram_put(v + 1, t + 1);
	vram_put(v + 0x20, t + 0x10); vram_put(v + 0x21, t + 0x11);
}
/* $C0:D7D3 / $D942: a player's bonus (lives x 5, $0492 / $0494, or $0496 / $0498) x 100 into the score */
static void bonus_to_score(unsigned p, unsigned n)
{
	unsigned v = bcd4(n);
	w16(0x0002, v >> 8);
	w16(0x0000, (v & 0xff) << 8);
	score_add(p);
	score_extend(p);
	snd_command(0x0a, 0x1d);
}
/* $C0:D836 / $D8D1: the life bonuses: each player in: lives (+1C) - the start's ($1F32 / $1F34; one less for the
 * one who ended the stage, $0453, in $D836), x 5; out: $FF */
static void life_bonus(int ender)
{
	for (int k = 0; k < 2; k++) {
		unsigned p = k ? 0x0600 : 0x0500, at = k ? 0x0494 : 0x0492, at5 = k ? 0x0498 : 0x0496;
		if (r8(p) & 0x01) {
			unsigned a = (r8(p + 0x1c) - r8(k ? 0x1f34 : 0x1f32)) & 0xff;
			if (ender && r16(0x0453) == p) a = (a - 1) & 0xff;
			w8(at, a); w8(at + 1, 0);
			w8(0x1e86, a);
			w8(at5, (a * 5) & 0xff); w8(at5 + 1, 0);
		} else {
			w8(at, 0xff); w8(at + 1, 0xff); w8(at5, 0xff); w8(at5 + 1, 0xff);
		}
	}
}
/* $C0:D650: a number in 2 x 2 digit tiles (bytes 2-3 VRAM, 4 the tiles' high byte, 5-6 the word's address, 7 the
 * digits, 8 zeros after); 0: one "0" */
static void scene_number(unsigned x)
{
	unsigned base = cart16(0xc0d9c6 + x), hi = cart8(0xc0d9c8 + x), at = cart16(0xc0d9c9 + x);
	unsigned n = cart8(0xc0d9cb + x), m = cart8(0xc0d9cc + x), cnt;
	if (!r16(at)) {
		unsigned s = (n + m) & 0xff;
		if (!s) return;
		w16(0x0004, (s - 1) * 2 + base - 2);
		cnt = 1;
	} else {
		w16(0x0000, n);
		if (!n) return;
		w16(0x0002, (n - 1) * 2 + base);
		w16(0x0004, r16(0x0002));
		if (r16(at) & 0x8000) return;
		unsigned y = r16(at) & 0xff;
		for (;;) {
			unsigned d = y % 10;
			y /= 10;
			digit_put(r16(0x0002), (hi << 8 | cart8(0xc03eeb + d) | 0x2000) & 0xFFFF);
			if (!y) break;
			w16(0x0002, r16(0x0002) - 2);
			w16(0x0000, r16(0x0000) - 1);
			if (!r16(0x0000)) break;
		}
		if (!m) return;
		cnt = m;
	}
	w16(0x0000, cnt);                                   /* $D710: zeros after */
	do {
		digit_put(r16(0x0004) + 2, (hi << 8 | cart8(0xc03eeb) | 0x2000) & 0xFFFF);
		w16(0x0004, r16(0x0004) + 2);
		w16(0x0000, r16(0x0000) - 1);
	} while (r16(0x0000));
}

uint32_t event_task(uint32_t resume)
{
	switch (resume) {
	case 0xc0d02f: goto idle;
	case 0xc0d03b: goto look;
	case 0xc0d0ad: goto count;
	case 0xc0d0c3: goto arrow_on;
	case 0xc0d0f7: goto arrow_off;
	case 0xc0d119: goto arrow_clear;
	case 0xc0d1cc: goto count;
	case 0xc0d2ea: goto title_on;
	case 0xc0d31f: goto title_off;
	case 0xc0d394: return 0xc0d398;
	case 0xc0d398: return 0xc0d39c;
	case 0xc0d39c: goto clear_draw;
	case 0xc0d49a: goto clear_step;
	case 0xc0d5cf: goto sc_wait;
	default: not_ported(resume);
	}
idle:
	w8(0x0421, 0);
	w8(0x0425, 0);
	return 0xc0d03b;
look:
	if (r8(0x0426)) goto title;
	if (r8(0x0424)) goto clear;
	if (r8(0x0448)) {                                   /* $D49D: the scene list $0448 */
		scene_x = cart16(0xc0d9c4 + (((r8(0x0448) - 1) * 2) & 0xFFFF));
		goto sc_next;
	}
	if (r8(0x0e37)) goto idle;                          /* a wave on */
	if ((r8(0x0500) | r8(0x0600)) & 0x08) goto idle;   /* the players scripted */
	if (p3_on() && (r8(P3) & 0x08)) goto idle;
	{
		unsigned m = r8(0x0d83);                        /* the camera's locks: the arrow's direction */
		if (m == 0x0f) goto idle;
		if (m == 0x0e) w16(0x0422, 0x000c);         /* $D08F */
		else if (m == 0x0d) w16(0x0422, 0x0008);
		else if (m == 0x0b) w16(0x0422, 0x0004);    /* $D085 */
		else if (m == 0x07) w16(0x0422, 0x0000);    /* $D080 */
		else goto idle;
	}
count:
	w8(0x0421, r8(0x0421) + 1);
	if (r8(0x0421) < 2) return 0xc0d03b;
	if (r8(0x0421) == 0x02) goto arrow_on;
	if (r8(0x0421) == 0x20) goto arrow_off;
	if (r8(0x0421) == 0x40) goto arrow_clear;
	return 0xc0d0ad;
arrow_clear:
	if (queue_busy()) return 0xc0d119;
	arrow(cart16(0xc0d1d1 + r16(0x0422)), 0x88);
	return 0xc0d1cc;
arrow_on:
	if (queue_busy()) return 0xc0d0c3;
	snd_command(0x0a, 0x1d);
	arrow(cart16(0xc0d1d1 + r16(0x0422)), 0x10);
	return 0xc0d1cc;
arrow_off:
	snd_command(0x0a, 0x1d);
	if (queue_busy()) return 0xc0d0f7;
	{
		unsigned x = r16(0x0422);
		arrow(cart16(0xc0d1d1 + x), cart16(0xc0d1d3 + x));
	}
	return 0xc0d1cc;

title:                                                  /* $C0:D271: the round's title, twice */
	if (r8(0x1f06)) { w8(0x0426, 0); goto idle; }     /* $D276: $1F06 set (the last stage): no title */
	w8(0x0449, 0);
title_show:
	w8(0x1ffe, 0);                                      /* $C0:E09F: the vertical blank's flag */
	w8(0x044a, 0);                                      /* (the title to VRAM after a vertical blank) */
	return 0xc0d2ea;
title_on:
	if (r8(0x044a) < 0x3c) { w8(0x044a, r8(0x044a) + 1); return 0xc0d2ea; }
	w8(0x1ffe, 0);
	w8(0x044a, 0);                                      /* (the title cleared after a vertical blank) */
	return 0xc0d31f;
title_off:
	if (r8(0x044a) < 0x14) { w8(0x044a, r8(0x044a) + 1); return 0xc0d31f; }
	w8(0x0449, r8(0x0449) + 1);
	if (r8(0x0449) < 2) goto title_show;
	w8(0x0426, 0);
	goto idle;

clear:                                                  /* $C0:D340: the round clear */
	snd_command(0x01, 0x2f);
clear_step:
	w8(0x0425, r8(0x0425) + 1);
	if (r8(0x0425) < 0x3c) return 0xc0d394;             /* three yields, then the text */
	w8(0x0424, 0);
	if (r16(0x1e4a) | r16(0x1e53)) not_ported(0xc0d362);
	w16(0x1e53, 0x1300);                                /* the text cleared */
	w8(0x1e55, 0);
	w16(0x1300, 0x12); w16(0x1302, 2); w16(0x1304, 0x5d87); w16(0x1306, 0);
	goto idle;
/* $C0:D4AA: the scene list's commands ($C0:D9C4 + x: the command, its bytes). The SNES waits for the vertical
 * blank inside the slice ($C0:E000: $1FFE cleared) before it writes VRAM; the frame waits (command 3) yield. */
sc_next:
	for (;;) {
		unsigned x = scene_x, k = cart8(0xc0d9c4 + x);
		switch (k) {
		case 0:                                         /* $D4BB: the list's end */
			w16(0x0448, 0);
			goto idle;
		case 1:                                         /* $D4DF: a copy from the cart to VRAM */
			w8(0x1ffe, 0);
			goto sc_copy;
		case 2:                                         /* $D53A: a block of tiles (byte 1: 1 / 2 only with that player) */
			if (!scene_player(x)) { scene_x = x + 8; continue; }
			w8(0x1ffe, 0);
			goto sc_tiles;
		case 3:                                         /* $D5BB: wait n frames */
			w16(0x0449, cart16(0xc0d9c5 + x));
			w16(0x0490, x);
			goto sc_wait;
		case 4:                                         /* $D5DF: a block cleared */
			w8(0x1ffe, 0);
			goto sc_clear;
		case 5:                                         /* $D62B: a number (byte 1: 1 / 2 only with that player) */
			if (scene_player(x)) {
				w8(0x1ffe, 0);
				hdma_strip_ptr();
				scene_number(x);
			}
			scene_x = x + 9;
			continue;
		case 9:                                         /* $D7D3: the ender's bonus ($0492 / $0494) */
			if (!(r16(0x0492) & 0x8000)) { bonus_to_score(0x0500, r16(0x0492)); w16(0x0492, 0); }
			if (!(r16(0x0494) & 0x8000)) { bonus_to_score(0x0600, r16(0x0494)); w16(0x0494, 0); }
			scene_x = x + 1;
			continue;
		case 10:                                        /* $D836 */
			life_bonus(1);
			scene_x = x + 1;
			continue;
		case 11:                                        /* $D942: the life bonuses ($0496 / $0498) */
			if (!(r16(0x0496) & 0x8000)) { bonus_to_score(0x0500, r16(0x0496)); w16(0x0492, 0); w16(0x0496, 0); }
			if (!(r16(0x0498) & 0x8000)) { bonus_to_score(0x0600, r16(0x0498)); w16(0x0494, 0); w16(0x0498, 0); }
			scene_x = x + 1;
			continue;
		case 12:                                        /* $D9AB: the music */
			snd_command(0x01, cart8(0xc0d9c5 + x));
			scene_x = x + 2;
			continue;
		case 13:                                        /* $D8D1 */
			life_bonus(0);
			scene_x = x + 1;
			continue;
		case 6:                                         /* $D762: nothing */
			scene_x = x + 8;
			continue;
		case 7:                                         /* $D76C: a byte into work RAM */
			w8(cart16(0xc0d9c5 + x), cart8(0xc0d9c7 + x));
			scene_x = x + 4;
			continue;
		case 8: {                                       /* $D786: the bonus for the player who ended the stage ($0453) */
			w16(0x1e86, r8(0x0405));
			unsigned y = r8(0x0405) * 5;
			if (r16(0x0453) == 0x0500) { w16(0x0492, y); w16(0x0494, 0xffff); w16(0x0496, 1); }
			else if (r16(0x0453) == 0x0600) { w16(0x0492, 0xffff); w16(0x0494, y); w16(0x0496, 2); }
			else { w16(0x0492, 0); w16(0x0494, 0); w16(0x0496, 0); }
			scene_x = x + 1;
			continue;
		}
		default:
			not_ported(cart16(0xc0d4c1 + (k - 1) * 2) | 0xc00000);
		}
	}
sc_wait:
	scene_x = r16(0x0490);
	w16(0x0449, r16(0x0449) - 1);
	if (r16(0x0449) & 0x8000) { scene_x = r16(0x0490) + 3; goto sc_next; }
	return 0xc0d5cf;
sc_copy: {                                              /* $D4E4: bytes 1-3 the source, 4-5 the size, 6-7 VRAM */
	unsigned x = scene_x;
	vram_copy(cart16(0xc0d9c5 + x) | (unsigned long)cart8(0xc0d9c7 + x) << 16, cart16(0xc0d9ca + x),
		cart16(0xc0d9c8 + x));
	hdma_strip_ptr();
	scene_x = x + 8;
	goto sc_next;
}
sc_tiles: {                                             /* $D55F: two rows of n tiles (bytes 2-3 VRAM, 4-6 the first) */
	unsigned x = scene_x;
	hdma_strip_ptr();
	unsigned v = cart16(0xc0d9c6 + x), n = cart8(0xc0d9cb + x);
	unsigned t = ((cart8(0xc0d9ca + x) << 8) | cart16(0xc0d9c8 + x) | 0x2000) & 0xFFFF;
	for (unsigned i = 0; i < n; i++) vram_put(v + i, (t + i) & 0xFFFF);
	for (unsigned i = 0; i < n; i++) vram_put(v + 0x20 + i, (t + 0x10 + i) & 0xFFFF);
	scene_x = x + 8;
	goto sc_next;
}
sc_clear: {                                             /* $D5E4: two rows of n blank tiles (bytes 1-2 VRAM, 3 n) */
	unsigned x = scene_x;
	hdma_strip_ptr();
	unsigned v = cart16(0xc0d9c5 + x), n = cart8(0xc0d9c7 + x);
	for (unsigned i = 0; i < n; i++) vram_put(v + i, 0);
	for (unsigned i = 0; i < n; i++) vram_put(v + 0x20 + i, 0);
	scene_x = x + 4;
	goto sc_next;
}
clear_draw:
	if (r16(0x1e4a) | r16(0x1e53)) not_ported(0xc0d3a6);
	clear_text();
	return 0xc0d49a;
}
