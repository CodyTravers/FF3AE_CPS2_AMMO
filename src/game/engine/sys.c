/* Small shared services of FF3's game code: the random numbers, the sound-effect queue, the HUD queue. Read from
 * the 65816 code; matched against Mesen2 through the routines that use them (tools/harness/ff3_check.c). */
#include "sys.h"
#include "obj.h"
#include "mem.h"

/* $C0:EC75 (called as JSL $C0:E099): the next word of the 128-word table at $C0:EC8D; $1E84 steps by 2 */
unsigned rng(void)
{
	unsigned i = r16(0x1e84) & 0x00fe;
	w16(0x1e84, r16(0x1e84) + 2);
	return cart16(0xc0ec8d + i);
}

/* $C0:AD76: queue the sound effect in $0000 (16-bit) in the 16-entry ring $1EAC ($1EAA write, $1EAB read index;
 * dropped when full) */
void sfx_push(void)
{
	unsigned a = (r8(0x1eaa) + 1) & 0x0f;
	if (a == r8(0x1eab)) return;
	w8(0x1eaa, a);
	w16(0x1eac + a * 2, r16(0x0000));
}

/* $C0:AD0F: an enemy's health for a player's HUD: whichever of o and x is the player (+04 bits 0-1) gets an entry
 * in its HUD ring (+86 base, +88 write / +89 read index, 16 entries of 8 bytes: $78, the enemy's name +01, its
 * health +58 / +5A, or 1 / 0 for a +08 bit 3 object). Writes $0000 when it swaps. */
void hud_push(unsigned o, unsigned x)
{
	unsigned p = x, e = o;
	if (!(r8(x + 0x04) & 0x03)) {
		if (!(o8(o, 0x04) & 0x03)) return;
		w16(0x0000, x);
		p = o;
		e = x;
	}
	unsigned a = (r8(p + 0x88) + 1) & 0x0f;
	if (a == r8(p + 0x89)) return;
	w8(p + 0x88, a);
	unsigned q = (a * 8 + r16(p + 0x86)) & 0xFFFF;
	if (r16(e + 0x08) & 0x0008) {
		w16(q + 2, 1);
		w16(q + 4, 0);
	} else {
		w16(q + 2, r16(e + 0x58));
		w16(q + 4, r16(e + 0x5a));
	}
	w8(q, 0x78);
	w8(q + 1, r8(e + 0x01) & 0x3f);
}

/* a 16-bit add in the 65816's decimal mode (BCD digits), with carry in and out */
static unsigned bcd_add16(unsigned a, unsigned b, unsigned *c)
{
	unsigned r = 0, k = *c;
	for (int i = 0; i < 16; i += 4) {
		unsigned d = ((a >> i) & 15) + ((b >> i) & 15) + k;
		k = d > 9;
		if (k) d -= 10;
		r |= (d & 15) << i;
	}
	*c = k;
	return r;
}
/* (the speed pass 3: when both words are BCD, every digit 0-9, the add by the carries' trick, the same result and
 * carry: tested against the digit loop for every pair of BCD words and both carries, ~2.1 x 10^8; the scores' adds at
 * hits, ~200 cycles a loop) */
static inline int bcd_ok(unsigned x) { return !(((x + 0x6666) ^ x ^ 0x6666) & 0x11110); }
static inline unsigned bcd_add16f(unsigned a, unsigned b, unsigned *c)
{
	if (!bcd_ok(a) || !bcd_ok(b)) return bcd_add16(a, b, c);
	unsigned t1 = a + 0x6666, t2 = t1 + b + *c, t5 = ~(t2 ^ t1 ^ b) & 0x11110;
	*c = (t2 >> 16) & 1;
	return (t2 - ((t5 >> 2) | (t5 >> 3))) & 0xffff;
}

/* $C0:36FC: a player's score (+18 / +1A, 8 BCD digits) plus $0000 / $0002; +91 counts the adds */
void score_add(unsigned p)
{
	unsigned c = 0;
	sf16(p, 0x18, bcd_add16f(f16(p, 0x18), r16(0x0000), &c));
	sf16(p, 0x1a, bcd_add16f(f16(p, 0x1a), r16(0x0002), &c));
	sf8(p, 0x91, f8(p, 0x91) + 1);
}

/* $C0:8E55: extra lives at the score thresholds of $C0:8E9F (8 BCD pairs: high, low word); +AF bit 7 down to 0
 * marks those given (the check stops at the first one given); a life: +15 + 1, the sound $0217 */
void score_extend(unsigned p)
{
	unsigned x = 0;
	const uint8_t *t = cart_ptr(0xc08e9f);            /* (the thresholds: one decode) */
	/* (+AF and the score read once: only an award below writes +AF, and nothing here the score; the speed pass 5) */
	unsigned got = f16(p, 0xaf), s1 = f16(p, 0x1a), s0 = f16(p, 0x18);
#if defined(__mc68000__) && !defined(SCORE_C)
	/* (the speed pass 6, the 68000 only) a high word under every threshold's, each of them at most $8000 above it:
	 * every award test below fails ((s1 - hi) & $8000), so the loop writes nothing (most calls: a hit's, the score
	 * under the least threshold); the thresholds' least and most high words found once (cart data) */
	static unsigned t_lo = 0x10000, t_hi;
	if (t_lo > 0xffff) {
		t_lo = 0xffff; t_hi = 0;
		for (unsigned k = 0; k < 8; k++) { unsigned h = p16(t + 4 * k); if (h < t_lo) t_lo = h; if (h > t_hi) t_hi = h; }
	}
	if (s1 < t_lo && t_hi - s1 <= 0x8000) return;
#endif
	for (unsigned y = 0x80; y; y >>= 1) {
		if (got & y) return;
		unsigned hi = p16(t + x);
		int award;
		if (((s1 - hi) & 0x8000)) award = 0;
		else if (s1 != hi) award = 1;
		else award = s0 >= p16(t + x + 2);
		if (award) {
			w16(p + 0x15, r16(p + 0x15) + 1);         /* INC obj+$15 with a 16-bit accumulator */
			got |= y;
			sf16(p, 0xaf, got);
			w16(0x0000, 0x0017);
			w16(0x0001, 0x0002);
			sfx_push();
		}
		x += 4;
	}
}

/* $C0:9D60: super meter (+16 of player x, 0-$28) + n */
void meter_add(unsigned x, unsigned n)
{
	unsigned v = r16(x + 0x16);
	if (!((v - 0x28) & 0x8000)) return;
	v = (v + n) & 0xFFFF;
	if (!((v - 0x28) & 0x8000)) v = 0x28;
	w16(x + 0x16, v);
}

/* $C0:9D08 / $C0:9D2E: the points an enemy (o) carries for a hit (+64, BCD) or a kill (+5E: low byte the high
 * score word's low byte...) go to the player x */
void score_hit(unsigned o, unsigned x)
{
	if (!(r8(x + 0x04) & 0x03)) return;
	unsigned a = f16(o, 0x64);
	if (!a) return;
	w16(0x0000, a);
	w16(0x0002, 0);
	score_add(x);
	score_extend(x);
	sf16(o, 0x64, 0);
}
void score_kill(unsigned o, unsigned x)
{
	if (!(r8(x + 0x04) & 0x03)) return;
	unsigned a = f16(o, 0x5e);
	if (!a) return;
	w16(0x0000, (a & 0xff) << 8);
	w16(0x0002, (a & 0xff00) >> 8);
	score_add(x);
	score_extend(x);
	sf16(o, 0x5e, 0);
}
