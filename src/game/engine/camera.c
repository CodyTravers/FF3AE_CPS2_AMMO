/* The camera (FF3 $C0:AD96): a task per camera object ($0D80: x, its +04 is $0D84; $0D98: the second axis), each
 * frame the routines its mode bytes pick: +00 (table $C0:ADC9, 1-based), +01 ($C0:ADE3, 1-based), +02 ($C0:ADF1).
 * Fields from the object: +03 locks (bit 0 no backing, bit 1 no advancing), +04 position, +06 a copy, +08 / +0A
 * the limits, +10, +12 the last step. Read from the 65816 code (captures/re/cam2.txt), matched slice by slice
 * against Mesen2 recordings (tools/harness/ff3_check.c). */
#include "camera.h"
#include "obj.h"
#include "p3.h"
#include "stage.h"

static inline int cmp_minus(unsigned a, unsigned m) { return ((a - m) & 0x8000) != 0; }

/* $C0:B04D: the players' x ($0000: one player's, or the two's average; a player held by an enemy... the 65816
 * code tests player 1's +0C for both); 0 when there is none to follow */
#if ARCADE_3P
/* (arcade) with P3 in: the average of the players present (x: those not held, as the 65816's test) */
static int players_avg3(unsigned f, int held_test)
{
	static const uint16_t slot[3] = { 0x0500, 0x0600, P3 };
	unsigned sum = 0, n = 0;
	for (int k = 0; k < 3; k++) {
		unsigned p = slot[k];
		if (!(r16e(p) & 0x0001)) continue;          /* (every address even: native words) */
		if (held_test && (r16e(p + 0x0c) & 0x0002)) continue;
		unsigned v = r16e(p + f);
		if (held_test && (v & 0x8000)) v = 0;
		sum += v; n++;
	}
	/* (n is 1-3: no division, no 32-bit multiply: a third as (sum / 4) x $5556 >> 14, a 16 x 16 product; within a
	 * few units of 1/16 px) */
	unsigned avg = n == 3 ? (unsigned)(((uint32_t)(uint16_t)(sum >> 2) * (uint16_t)0x5556u) >> 14)
		: n == 2 ? sum >> 1 : sum;
	w16(0x0000, avg & 0xFFFF);
	return n != 0;
}
#endif
static int players_x(void)
{
#if ARCADE_3P
	if (p3_on()) return players_avg3(0x34, 1);
#endif
	w16(0x0000, 0);
	if ((r16(0x0500) & 0x0001) && !(r16(0x050c) & 0x0002)) {
		unsigned v = r16(0x0534);
		if (v & 0x8000) v = 0;
		w16(0x0000, v);
		if ((r16(0x0600) & 0x0001) && !(r16(0x050c) & 0x0002)) {
			unsigned v2 = r16(0x0634);
			if (v2 & 0x8000) v2 = 0;
			w16(0x0000, ((v2 + r16(0x0000)) & 0xFFFF) >> 1);
		}
		return 1;
	}
	if ((r16(0x0600) & 0x0001) && !(r16(0x050c) & 0x0002) && !(r16(0x0634) & 0x8000)) {
		w16(0x0000, r16(0x0634));
		return 1;
	}
	return 0;
}

/* +00 = 1 ($AE60): follow the players across: the camera's left edge $800 behind them, $24 a frame at most */
static void follow_x(unsigned c)
{
	w16(c + 0x12, 0);
	if (!players_x()) return;
	unsigned v = (r16(0x0000) - 0x0800 - r16(c + 0x04)) & 0xFFFF;
	w16(0x0000, v);
	unsigned a;
	if (v & 0x8000) {
		if (r8(c + 0x03) & 0x01) return;
		a = cmp_minus(v, 0xffdc) ? 0xffdc : v;
		w16(c + 0x12, a);
		a = (a + r16(c + 0x04)) & 0xFFFF;
		if (cmp_minus(a, r16(c + 0x08))) { w16(c + 0x12, 0); a = r16(c + 0x08); }
	} else {
		if (r8(c + 0x03) & 0x02) return;
		a = cmp_minus(v, 0x0024) ? v : 0x0024;
		w16(c + 0x12, a);
		a = (a + r16(c + 0x04)) & 0xFFFF;
		if (!cmp_minus(a, r16(c + 0x0a))) { w16(c + 0x12, 0); a = r16(c + 0x0a); }
	}
	w16(c + 0x04, a);
}

/* +00 = 2 ($AEBD): follow half the players' x offset, $12 a frame at most (rightward; leftward only up to the
 * lock: its move was not reached in the recordings) */
static void follow_x2(unsigned c)
{
	if (!players_x()) return;
	unsigned v = ((r16(0x0000) >> 1) - 0x0400 - r16(c + 0x04)) & 0xFFFF;
	w16(0x0000, v);
	if (!v) return;
	if (v & 0x8000) {
		if (r8(c + 0x03) & 0x01) return;
		not_ported(0xc0aedd);
	}
	if (r8(c + 0x03) & 0x02) return;
	if (!cmp_minus(r16(c + 0x04), r16(c + 0x0a))) return;
	if (cmp_minus(0x0012, v)) w16(0x0000, 0x0012);
	w16(c + 0x04, (r16(0x0000) + r16(c + 0x04)) & 0xFFFF);
}

/* +00 = 9 ($AF11): follow three quarters of the players' x offset, $1B a frame at most */
static void follow_x34(unsigned c)
{
	if (!players_x()) return;
	unsigned v = ((r16(0x0000) - 0x0800) & 0xFFFF) >> 2;
	w16(0x1e86, v);
	v = (v * 3 - r16(c + 0x04)) & 0xFFFF;
	w16(0x0000, v);
	if (!v) return;
	if (v & 0x8000) {
		if (r8(c + 0x03) & 0x01) return;
		if (!cmp_minus(r16(c + 0x08), r16(c + 0x04))) return;
		if (!cmp_minus(0xffe5, v)) w16(0x0000, 0xffe5);
	} else {
		if (r8(c + 0x03) & 0x02) return;
		if (!cmp_minus(r16(c + 0x04), r16(c + 0x0a))) { w16(c + 0x04, r16(c + 0x0a)); return; }
		if (cmp_minus(0x001b, v)) w16(0x0000, 0x001b);
	}
	w16(c + 0x04, r16(0x0000) + r16(c + 0x04));
}

/* +00 = 10 ($AF74): follow a quarter of the players' x offset, 9 a frame at most */
static void follow_x4(unsigned c)
{
	if (!players_x()) return;
	unsigned v = ((r16(0x0000) >> 2) - 0x0200 - r16(c + 0x04)) & 0xFFFF;
	w16(0x0000, v);
	if (!v) return;
	if (v & 0x8000) {
		if (r8(c + 0x03) & 0x01) return;
		if (!cmp_minus(r16(c + 0x08), r16(c + 0x04))) return;
		if (!cmp_minus(0xfff7, v)) w16(0x0000, 0xfff7);
	} else {
		if (r8(c + 0x03) & 0x02) return;
		if (!cmp_minus(r16(c + 0x04), r16(c + 0x0a))) { w16(c + 0x04, r16(c + 0x0a)); return; }
		if (cmp_minus(0x0009, v)) w16(0x0000, 0x0009);
	}
	w16(c + 0x04, r16(0x0000) + r16(c + 0x04));
}

/* $C0:B15F: the players' depth ($0000: one player's, or the two's average); 0 when none */
static int players_y(void)
{
#if ARCADE_3P
	if (p3_on()) return players_avg3(0x36, 0);
#endif
	w16(0x0000, 0);
	if (r16(0x0500) & 0x0001) {
		w16(0x0000, r16(0x0536));
		if (r16(0x0600) & 0x0001) w16(0x0000, ((r16(0x0636) + r16(0x0000)) & 0xFFFF) >> 1);
		return 1;
	}
	if (r16(0x0600) & 0x0001) { w16(0x0000, r16(0x0636)); return 1; }
	return 0;
}

/* +01 = 1 ($B0AB): follow the players' depth with +10 ($A80 above them), $18 a frame at most, within +0C / +0E
 * (+03 bits 2 / 3 lock either way) */
static void follow_y(unsigned c)
{
	if (!players_y()) return;
	unsigned v = (r16(0x0000) - 0x0a80 - r16(c + 0x10)) & 0xFFFF;
	w16(0x0000, v);
	if (!v) return;
	unsigned a;
	if (v & 0x8000) {
		if (r8(c + 0x03) & 0x04) return;
		a = cmp_minus(v, 0xffe8) ? 0xffe8 : v;
		a = (a + r16(c + 0x10)) & 0xFFFF;
		if (cmp_minus(a, r16(c + 0x0c))) a = r16(c + 0x0c);
	} else {
		if (r8(c + 0x03) & 0x08) return;
		a = cmp_minus(v, 0x0018) ? v : 0x0018;
		a = (a + r16(c + 0x10)) & 0xFFFF;
		if (!cmp_minus(a, r16(c + 0x0e))) a = r16(c + 0x0e);
	}
	w16(c + 0x10, a);
}

/* +01 = 2 ($B100): follow half the players' depth ($540 above), 8 a frame at most, within +0C / +0E */
static void follow_y2(unsigned c)
{
	if (!players_y()) return;
	unsigned v = ((r16(0x0000) >> 1) - 0x0540 - r16(c + 0x10)) & 0xFFFF;
	w16(0x0000, v);
	if (!v) return;
	unsigned a;
	if (v & 0x8000) {
		if (r8(c + 0x03) & 0x04) return;
		if (r16(c + 0x10) == r16(c + 0x0c)) return;
		if (cmp_minus(r16(c + 0x10), r16(c + 0x0c))) { w16(c + 0x10, r16(c + 0x0c)); return; }
		a = cmp_minus(v, 0xfff8) ? 0xfff8 : v;
	} else {
		if (r8(c + 0x03) & 0x08) return;
		if (!cmp_minus(r16(c + 0x10), r16(c + 0x0e))) { w16(c + 0x10, r16(c + 0x0e)); return; }
		a = cmp_minus(v, 0x0008) ? v : 0x0008;
	}
	w16(c + 0x10, a + r16(c + 0x10));
}
/* +01 = 6 ($B324): drop by $20 a frame; once $0DBE = 1, rise back ($0D99 = 0 when +14 reaches 0) */
static void drop_y(unsigned c)
{
	unsigned a = 0xffe0;
	if (r16(0x0dbe) == 0x0001) {
		a = (r16(c + 0x14) + 1) & 0xFFFF;
		if (!(a & 0x8000)) { w8(0x0d99, 0); a = 0; }
	}
	w16(c + 0x14, a);
	w16(c + 0x10, a + r16(c + 0x10));
}

/* +00 = 3 ($ADFF): an auto-scroll that gathers speed: +12 up to $100, the position + (+12 >> 2) + $0D92 */
static void auto_scroll(unsigned c)
{
	unsigned v = r16(c + 0x12);
	if (cmp_minus(v, 0x0100)) { v = (v + 1) & 0xFFFF; w16(c + 0x12, v); }
	w16(c + 0x04, ((v >> 2) + r16(0x0d92) + r16(c + 0x04)) & 0xFFFF);
}

/* +00 = 4 ($AE17): +12 eases toward 0 by 1 a frame, the position + a quarter of it */
static void ease_x(unsigned c)
{
	unsigned v = r16(c + 0x12);
	if (!v) return;
	unsigned a;
	if (!(v & 0x8000)) { v = (v - 1) & 0xFFFF; a = v >> 2; }
	else { v = (v + 1) & 0xFFFF; a = (v >> 2) | 0xc000; }
	w16(c + 0x12, v);
	w16(c + 0x04, (a + r16(c + 0x04)) & 0xFFFF);
}
/* +00 = 11 ($AFCF): the scripted pan (unless $0DBE or $041F): +10 bit 4 toggled each frame; the position down to
 * $300 by 2 ($044B with it), then $0D84 up to $A80 by 2, then the position down to 0 */
static void scripted_pan(unsigned c)
{
	if (r8(0x0dbe)) return;
	w8(c + 0x10, r8(c + 0x10) ^ 0x10);
	if (r16(0x041f)) return;
	if (!cmp_minus(r16(c + 0x04), 0x0300) || (!cmp_minus(r16(0x0d84), 0x0a80) && r16(c + 0x04))) {
		w16(c + 0x04, r16(c + 0x04) - 2);
		w16(0x044b, r16(0x044b) + 2);
	} else if (cmp_minus(r16(0x0d84), 0x0a80))
		w16(0x0d84, r16(0x0d84) + 2);
}

/* $C0:AD96: one slice of a camera task */
uint32_t camera_task(uint32_t resume)
{
	(void)resume;
	unsigned c = task_obj();
	unsigned m = r8(c);
	if (m) {
		switch (m) {
		case 1: follow_x(c); break;
		case 2: follow_x2(c); break;
		case 3: auto_scroll(c); break;
		case 4: ease_x(c); break;
		case 5: w16(c + 0x12, 0x0020); w16(c + 0x04, r16(c + 0x04) + 0x0020); break;   /* $AE36 */
		case 6: w16(c + 0x12, 0x0080); w16(c + 0x04, r16(c + 0x04) + 0x0080); break;   /* $AE43 */
		case 7: w16(c + 0x12, 0x0100); w16(c + 0x04, r16(c + 0x04) - 0x0100); break;   /* $AE50 */
		case 8: break;                                                                  /* $AE5F */
		case 9: follow_x34(c); break;
		case 10: follow_x4(c); break;
		case 11: scripted_pan(c); break;
		case 12:                                  /* $B019: $0D84 up to $2000 by $10 */
			w16(0x0d84, cmp_minus(r16(0x0d84), 0x2000) ? r16(0x0d84) + 0x0010 : 0x2000);
			break;
		case 13:                                  /* $B033: $0D9C up to $800 by 4 */
			w16(0x0d9c, cmp_minus(r16(0x0d9c), 0x0800) ? r16(0x0d9c) + 0x0004 : 0x0800);
			break;
		default: not_ported(cart16(0xc0adc9 + (m - 1) * 2) | 0xc00000);
		}
	}
	m = r8(c + 1);
	if (m) {
		switch (m) {
		case 1: follow_y(c); break;
		case 2: follow_y2(c); break;
		case 3: break;                                /* $AE5F */
		case 4:                                       /* $B199: $040E down to $300 by $80 */
			if (!cmp_minus(r16(0x040e), 0x0300) && r16(0x040e) != 0x0300) w16(0x040e, r16(0x040e) - 0x0080);
			break;
		case 5:                                       /* $B1B0: $040E up to $1000 by $40 */
			if (cmp_minus(r16(0x040e), 0x1000)) w16(0x040e, r16(0x040e) + 0x0040);
			break;
		case 6: drop_y(c); break;
		case 7: {                                     /* $B34A: $040E down, faster the higher (2 / 4 / 8 / $10); at
		                                               * each $200 a sound command (the step's pitch) */
			unsigned v = r16(0x040e);
			v -= !cmp_minus(v, 0x1400) ? 0x10 : !cmp_minus(v, 0x1200) ? 8 : !cmp_minus(v, 0x1100) ? 4 : 2;
			v &= 0xFFFF;
			w16(0x040e, v);
			if (!(v & 0x01ff))
				snd_command(v & 0x0200 ? 0x0b : 0x0a, ((((v >> 8) & 0x0e) - 0x0e) & 0xff) << 8 | 0x0002);
			break;
		}
		default: not_ported(cart16(0xc0ade3 + (m - 1) * 2) | 0xc00000);
		}
	}
	m = r8(c + 2);
	switch (m) {
	case 0: w16(c + 0x06, r16(c + 0x10)); break;     /* $B25B */
	case 5: case 6: {                                 /* $B200 / $B237: a bob between 0 and -$80 by 2 */
		unsigned v = r16(c + 0x10);
		if (!v) w16(c + 0x14, 0xfffe);
		else if (v == 0xff80) w16(c + 0x14, 0x0002);
		v = (v + r16(c + 0x14)) & 0xFFFF;
		w16(c + 0x10, v);
		w16(c + 0x06, v);
		if (m == 6) w16(0x0da8, v);                   /* $B237: $0DA8 the same */
		else {                                        /* $B200: $0DA8 - half the step (signed) */
			unsigned h = ((0x10000 - r16(c + 0x14)) & 0xFFFF) >> 1;
			if (h & 0x4000) h |= 0x8000;
			w16(0x0da8, (r16(0x0da8) + h) & 0xFFFF);
		}
		break;
	}
	case 4:                                           /* $B1C7: +10 + a table word by $0D9C bits 8-11 */
		w16(c + 0x06, (cart16(0xc0b1dc + ((r16(0x0d9c) & 0x0f00) >> 7)) + r16(c + 0x10)) & 0xFFFF);
		break;
	default: not_ported(cart16(0xc0adf1 + m * 2) | 0xc00000);
	}
	return 0xc0adc7;
}
