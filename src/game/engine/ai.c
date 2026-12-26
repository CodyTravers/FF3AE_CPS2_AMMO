/* The enemies' AI (FF3 $C0:51FC, jump table $C0:5218 by +9F): each frame it writes the enemy's virtual joypad
 * (+24 / +25) for the character logic task ($C0:4E7E), which then moves the enemy as it moves a player. Ten modes:
 * 0 start (its attack script), 1 choose a target (the nearest player, $C0:5679), 2 approach, 3 attack (the AI
 * script at [+E4], $C0:5E7F), 4 hang back, 5 hit / held, 6 wait for the animation, 7 held by a player, 8 pushed
 * to the screen's edge, 9 wander. The AI data hangs off [+ED]. Read from the 65816 code
 * (captures/re/player.txt), matched slice by slice against Mesen2 recordings (tools/harness/ff3_check.c). */
#include "p3.h"
#include "chr.h"
#include "ai.h"
#include "collide.h"
#include "obj.h"
#include "sys.h"

static inline int cmp_minus(unsigned a, unsigned m) { return ((a - m) & 0x8000) != 0; }
static inline int cmp_minus8(unsigned a, unsigned m) { return ((a - m) & 0x80) != 0; }
static inline int neg16(unsigned v) { return (v & 0x8000) != 0; }
static inline unsigned abs16(unsigned v) { return neg16(v) ? (0x10000u - v) & 0xFFFF : v & 0xFFFF; }
static inline int left(unsigned o) { return (o8(o, O_FLAGS) & 0x80) != 0; }

/* the bytes / words at [+F6] + i, [+E4] + i */
static inline __attribute__((always_inline)) unsigned f6b(unsigned o, unsigned i) { return long8((o24(o, 0xf6) + i) & 0xFFFFFF); }
static inline __attribute__((always_inline)) unsigned f6w(unsigned o, unsigned i) { return long16((o24(o, 0xf6) + i) & 0xFFFFFF); }
/* (the speed pass 3) [+F6]'s first F6N bytes as one pointer when they are cart data in one bank, else 0; F6B / F6W
 * read them as f6b / f6w do (past F6N, or with no pointer: f6b / f6w): a table's reads with one decode */
#define F6N 0x400u
static inline __attribute__((always_inline)) unsigned F6B(const uint8_t *q, unsigned o, unsigned i) { return q && i < F6N ? q[i] : f6b(o, i); }
static inline __attribute__((always_inline)) unsigned F6W(const uint8_t *q, unsigned o, unsigned i) { return q && i < F6N - 1 ? p16(q + i) : f6w(o, i); }
/* +F6 (a scratch pointer here) <- the 3 bytes at [+ED] + y; returns [+F6] as F6B's pointer */
static const uint8_t *load_f6(unsigned o, unsigned y)
{
	uint32_t p = (o24(o, 0xed) + y) & 0xFFFFFF;
	uint32_t v;
	if (p >> 16 >= 0xC0 && (p & 0xFFFF) <= 0xFFFD) {   /* cart data within one bank: one decode */
		const uint8_t *q = cart_ptr(p);
		so8(o, 0xf6, q[0]);
		so8(o, 0xf7, q[1]);
		so8(o, 0xf8, q[2]);
		v = q[0] | q[1] << 8 | (uint32_t)q[2] << 16;
	} else {
		so8(o, 0xf6, long8(p));
		so8(o, 0xf7, long8(p + 1));
		so8(o, 0xf8, long8(p + 2));
		v = o24(o, 0xf6);
	}
	return cart_run(v, F6N);
}
static inline __attribute__((always_inline)) unsigned e4b(unsigned o, unsigned i) { return long8((o24(o, 0xe4) + i) & 0xFFFFFF); }
static inline __attribute__((always_inline)) unsigned e4w(unsigned o, unsigned i) { return long16((o24(o, 0xe4) + i) & 0xFFFFFF); }
/* (the speed pass 3) an AI op's bytes 0-7 at [+E4] as one pointer when they are cart data in one bank (else 0: e4b /
 * e4w), decoded once an op: its operands read through it */
#define E4N 8u
static inline __attribute__((always_inline)) const uint8_t *e4p(unsigned o) { return cart_run(o24(o, 0xe4), E4N); }
static inline __attribute__((always_inline)) unsigned E4B(const uint8_t *q, unsigned o, unsigned i) { return q && i < E4N ? q[i] : e4b(o, i); }
static inline __attribute__((always_inline)) unsigned E4W(const uint8_t *q, unsigned o, unsigned i) { return q && i < E4N - 1 ? p16(q + i) : e4w(o, i); }
/* the slot's three or four player slots to consider ($C0:5728, 8 bytes by slot) */
static unsigned players_of(unsigned o, unsigned k)
{
#if ARCADE_3P
	if (o == P3) o = 0x0500;                       /* (arcade) P3 looks at the enemies as P1 does */
	else if (k == 2 && o >= 0x0700 && o <= 0x0a00 && p3_on()) return P3;   /* an enemy's free third choice */
#endif
	return p16(cart_ptr(0xc05728) + ((o - 0x0500) >> 8) * 8 + k * 2);   /* (one decode) */
}
static void clear_ab(unsigned o) { so8(o, 0xab, 0); so8(o, 0xac, 0); }
static void clear_f3(unsigned o) { so8(o, 0xf3, 0); so8(o, 0xf4, 0); so8(o, 0xf5, 0); }

/* $C0:5758: how far is player x ((dy / 4) + dx), or $7FFF (x 0, gone, held, or off screen) */
static unsigned dist_to(unsigned o, unsigned *x)
{
	if (!*x || !(r8(*x) & 0x01) || (r8(*x + 0x07) & 0x11)) { *x = 0; return 0x7fff; }
	if (r8(*x + 0x20) | r8(*x + 0x21)) return 0x7fff;
	unsigned c = r16(0x0d84);
	if (!cmp_minus(c, r16(*x + O_X))) return 0x7fff;
	if (cmp_minus((c + 0x1000) & 0xFFFF, r16(*x + O_X))) return 0x7fff;
	unsigned dx = abs16(r16(*x + O_X) - o16(o, O_X));
	w16(0x0000, dx);
	unsigned dy = abs16(r16(*x + O_Y) - o16(o, O_Y));
	return ((dy >> 2) + dx) & 0xFFFF;
}

/* $C0:5679: the target (+A5): the nearest of the slot's players ($0002/$0004/$0006/$000E, distances in
 * $0008/$000A/$000C/$0010) */
static void choose_target(unsigned o)
{
	static const uint8_t px[4] = { 0x02, 0x04, 0x06, 0x0e }, pd[4] = { 0x08, 0x0a, 0x0c, 0x10 };
	for (int k = 0; k < 4; k++) w16(px[k], players_of(o, k));
	for (int k = 0; k < 4; k++) {
		unsigned x = r16(px[k]);
		unsigned d = dist_to(o, &x);
		w16(px[k], x);
		w16(pd[k], d);
	}
	if (!(r16(0x0002) | r16(0x0004) | r16(0x0006) | r16(0x000e))) { so16(o, 0xa5, 0); return; }
	if (!cmp_minus(r16(0x0008), r16(0x000a)) && r16(0x0008) != r16(0x000a)) { w16(0x0008, r16(0x000a)); w16(0x0002, r16(0x0004)); }
	if (!cmp_minus(r16(0x0008), r16(0x000c)) && r16(0x0008) != r16(0x000c)) { w16(0x0008, r16(0x000c)); w16(0x0002, r16(0x0006)); }
	if (!cmp_minus(r16(0x0008), r16(0x0010)) && r16(0x0008) != r16(0x0010)) so16(o, 0xa5, r16(0x000e));
	else so16(o, 0xa5, r16(0x0002));
}

/* $C0:57BB: with a partner (+9B), which quarters of the screen the two are in ($C0:5818), else $FFFF */
static unsigned partner_side(unsigned o)
{
	unsigned x = o16(o, 0x9b);
	if (!x) return 0xffff;
	unsigned y = 0;
	if (!cmp_minus((o16(o, O_X) - r16(0x0d84)) & 0xFFFF, 0x0800)) y = 8;
	if (!cmp_minus((o16(o, O_Y) - r16(0x0d90)) & 0xFFFF, 0x0b20)) y |= 4;
	w16(0x0002, y);
	if (!cmp_minus((r16(x + O_X) - r16(0x0d84)) & 0xFFFF, 0x0800)) y |= 2;
	if (!cmp_minus((r16(x + O_Y) - r16(0x0d90)) & 0xFFFF, 0x0b20)) y |= 1;
	return cart8(0xc05818 + y);
}

/* $C0:5DF5: how long to hold the next decision (+A1) */
static void hold_time(unsigned o)
{
	const uint8_t *q = load_f6(o, 6);
	w8(0x0000, o8(o, 0x9d) >> 2);
	w8(0x0001, 0);
	unsigned y = ((rng() & 7) + 0x29 + r16(0x0000)) & 0xFFFF;
	so8(o, 0xa1, F6B(q, o, y));
}

/* $C0:5828: a wander direction (+A3) by the stage's scroll state ($0D83) and a random pick; +A1 a time */
static void wander_dir(unsigned o)
{
	unsigned a = r8(0x0d83) & 0x0f, x;
	int two;
	if (a == 0x0e) { x = 0; two = 1; }
	else if (a == 0x0d) { x = 4; two = 1; }
	else if (a == 0x0b) { x = 0; two = 0; }
	else if (a == 0x07) { x = 2; two = 0; }
	else { x = (r8(o16(o, 0x9b)) & 0x80) ? 0 : 4; two = 1; }
	if (two) { if (rng() & 1) x += 2; }
	else { if (rng() & 1) x += 4; }
	so16(o, 0xa3, cart16(0xc05883 + x));
	so8(o, 0xa1, (rng() & 0x3f) | 0x40);
}

/* $C0:58ED: a direction away from the partner ($C0:5912) */
static void partner_dir(unsigned o, unsigned x, unsigned y)
{
	x = (x - 1) & 0xFFFF;
	w16(0x0000, x);
	unsigned i = ((((y + r16(0x0002)) << 1) + r16(0x0000)) << 1) & 0xFFFF;
	so16(o, 0xa3, cart16(0xc05912 + i));
	so8(o, 0xa1, (rng() & 0x1f) | 0x20);
}

/* $C0:5952: the approach side (+A2: 1-8 around the target, $FF in place, 0 none) from the target's box
 * ([+ED]+6: half width / height) */
static void approach_side(unsigned o)
{
	const uint8_t *q = load_f6(o, 6);
	if (!F6B(q, o, 0)) { so8(o, 0xa2, 0); return; }
	unsigned x = o16(o, 0xa5);
	w16(0x0002, r16(x + O_X) + F6W(q, o, 1));
	w16(0x0004, r16(x + O_X) - F6W(q, o, 1));
	w16(0x0006, r16(x + O_Y) + F6W(q, o, 3));
	w16(0x0008, r16(x + O_Y) - F6W(q, o, 3));
	unsigned y = 6;
	if (cmp_minus(o16(o, O_Y), r16(0x0006))) { y = 3; if (cmp_minus(o16(o, O_Y), r16(0x0008))) y = 0; }
	if (!cmp_minus(o16(o, O_X), r16(0x0004))) { y++; if (!cmp_minus(o16(o, O_X), r16(0x0002))) y++; }
	unsigned a = cart8(0xc059e9 + y);
	so8(o, 0xa2, a);
	if (!a) { so8(o, 0xa2, 0xff); return; }
	w8(0x0000, a - 1);
	unsigned d = (rng() & 1) ? 0xff : 0;
	so8(o, 0xa2, ((d + r8(0x0000)) & 7) + 1);
	hold_time(o);
}

/* $C0:59F2: step toward the target ($C0:5883 by side) */
static void toward_target(unsigned o)
{
	unsigned x = o16(o, 0xa5), y = 0;
	if (!cmp_minus(o16(o, O_X), r16(x + O_X))) y = 4;
	if (!cmp_minus(o16(o, O_Y), r16(x + O_Y))) y |= 2;
	so16(o, 0xa3, cart16(0xc05883 + y));
	hold_time(o);
}

/* $C0:5A1C: held: pick an escape script ([+ED]+9) into [+E4] */
static void held_script(unsigned o)
{
	const uint8_t *q = load_f6(o, 9);
	w8(0x0000, 2);
	if (F6B(q, o, 0) != o8(o, O_ANIM)) w8(0x0000, 0x82);
	w8(0x0001, 0);
	unsigned v = (((o16(o, 0x9d) & 0x001c) << 2) + r16(0x0000)) & 0xFFFF;
	w16(0x0000, v);
	unsigned y = ((rng() & 0x000f) + v) & 0xFFFF;
	unsigned t = (F6B(q, o, y) - 1) & 0xFFFF;
	w16(0x1e86, t);
	y = (t * 3 + 0x0102) & 0xFFFF;
	so8(o, 0xe4, F6B(q, o, y));
	so8(o, 0xe5, F6B(q, o, y + 1));
	so8(o, 0xe6, F6B(q, o, y + 2));
	clear_ab(o);
}

/* $C0:5B1F: is player x in front of o, within $0002 across and $0004-$0006 in depth? */
static int in_reach(unsigned o, unsigned x)
{
	if (!(r8(x) & 0x01)) return 0;
	unsigned t;
	if (!left(o)) {
		t = (o16(o, O_X) - 0x0080) & 0xFFFF;
		if (!cmp_minus(t, r16(x + O_X))) return 0;
		t = (t + 0x0080 + r16(0x0002)) & 0xFFFF;
		if (cmp_minus(t, r16(x + O_X))) return 0;
	} else {
		t = (o16(o, O_X) + 0x0080) & 0xFFFF;
		if (cmp_minus(t, r16(x + O_X))) return 0;
		t = (t - 0x0080 - r16(0x0002)) & 0xFFFF;
		if (!cmp_minus(t, r16(x + O_X))) return 0;
	}
	unsigned v = r16(x + O_Y);
	if (!cmp_minus(v, r16(0x0004))) return 0;
	if (cmp_minus(v, r16(0x0006))) return 0;
	return 1;
}

/* $C0:5A87: a player within attack reach ([+ED]+6: +$25 reach, +$27 depth)? Then +F6 <- [+ED]+$0C; 1 */
static int player_in_reach(unsigned o)
{
	const uint8_t *q = load_f6(o, 6);
	if (!F6B(q, o, 0)) return 0;
	w16(0x0002, F6W(q, o, 0x25));
	w16(0x0004, o16(o, O_Y) + F6W(q, o, 0x27));
	w16(0x0006, o16(o, O_Y) - F6W(q, o, 0x27));
	w16(0x0008, players_of(o, 0));
	w16(0x000a, players_of(o, 1));
	w16(0x000c, players_of(o, 2));
	for (unsigned k = 0x08; k <= 0x0c; k += 2) {
		unsigned x = r16(k);
		if (x && in_reach(o, x)) { load_f6(o, 0x0c); return 1; }
	}
	return 0;
}

/* $C0:5B79: face the target (with $80 of slack) unless +08 bit 5 */
static void face_target(unsigned o)
{
	if (o8(o, 0x08) & 0x20) return;
	unsigned x = o16(o, 0xa5);
	if (!x) return;
	unsigned d = (o16(o, O_X) - r16(x + O_X)) & 0xFFFF;
	if (neg16(d)) { if (cmp_minus(d, 0xff80)) clr8(o + O_FLAGS, 0x80); }
	else if (!cmp_minus(d, 0x0080)) set8(o + O_FLAGS, 0x80);
}

/* the pad's left / right bits cleared at the screen's edges (a random margin), and the run button (+2C) added
 * when walking the way the enemy faces */
static void pad_limits(unsigned o)
{
	unsigned r = rng() & 0x00ff;
	w16(0x0000, r);
	if (!cmp_minus((r + r16(0x0d84) + 0x0100) & 0xFFFF, o16(o, O_X))) so16(o, 0x24, o16(o, 0x24) & 0xfdff);
	else if (cmp_minus((r16(0x0d84) + 0x0e00 + r16(0x0000)) & 0xFFFF, o16(o, O_X))) so16(o, 0x24, o16(o, 0x24) & 0xfeff);
}
static void pad_run(unsigned o)
{
	if (!left(o) ? (o8(o, 0x25) & 0x02) : (o8(o, 0x25) & 0x01)) {
		so8(o, 0x24, o8(o, 0x24) | o8(o, 0x2c));
		so8(o, 0x25, o8(o, 0x25) | o8(o, 0x2d));
	}
}

/* $C0:5BA8: walk the way chosen (+A3) */
static void walk(unsigned o)
{
	so16(o, 0x24, o16(o, 0xa3));
	pad_limits(o);
	if (o16(o, 0xa5)) pad_run(o);
}

/* $C0:5C0A: approach the side chosen (+A2) of the target while +A1 lasts; 0 when done or blocked */
static int approach(unsigned o)
{
	unsigned a = o8(o, 0xa1);
	if (!a) return 0;
	so8(o, 0xa1, a - 1);
	if (a - 1 == 0) return 0;
	const uint8_t *q = load_f6(o, 6);
	unsigned y = (((o8(o, 0xa2) - 1) * 4 + 5) & 0xff);
	unsigned x = o16(o, 0xa5);
	w16(0x0002, r16(x + O_X) + F6W(q, o, y));
	w16(0x0008, r16(0x0002) - 0x0020);
	w16(0x0006, r16(0x0008) + 0x0040);
	y += 2;
	w16(0x0004, r16(x + O_Y) + F6W(q, o, y));
	w16(0x000c, r16(0x0004) - 0x0020);
	w16(0x000a, r16(0x000c) + 0x0040);
	if (!(map_at() & 0x80)) return 0;
	y = 6;
	if (cmp_minus(o16(o, O_Y), r16(0x000a))) { y = 3; if (cmp_minus(o16(o, O_Y), r16(0x000c))) y = 0; }
	if (!cmp_minus(o16(o, O_X), r16(0x0008))) { y++; if (!cmp_minus(o16(o, O_X), r16(0x0006))) y++; }
	unsigned v = cart16(0xc05d18 + cart8(0xc059e9 + y) * 2);
	so16(o, 0x24, v);
	if (!v) return 0;
	if (o16(o, 0x0a) & 0x000f) { so16(o, 0xa3, 0); return 0; }
	pad_limits(o);
	pad_run(o);
	so16(o, 0xa3, o16(o, 0x24));
	return 1;
}

/* $C0:5D2A: the next plan, at random from [+ED]+$0C by +9D (0 hang back, 1 / 2 circle, other attack) */
static unsigned next_plan(unsigned o)
{
	const uint8_t *q = load_f6(o, 0x0c);
	if (!o8(o, 0xa2)) return 3;
	w8(0x0000, ((o8(o, 0x9d) & 0x1c) << 2) & 0xff);
	w8(0x0001, 0);
	unsigned y = ((rng() & 0x000f) + r16(0x0000)) & 0xFFFF;
	return F6B(q, o, y);
}

/* $C0:5DA6 / $5D9C: a waiting time from [+ED]+$0F, less a random part */
static unsigned wait_time(unsigned o)
{
	const uint8_t *q = load_f6(o, 0x0f);
	unsigned y = (o16(o, 0x9d) & 0x001e) >> 1;
	w8(0x0000, F6B(q, o, y));
	unsigned y2 = (rng() & 0x000f) | 0x0010;
	unsigned a = (r8(0x0000) - F6B(q, o, y2)) & 0xff;
	return (a & 0x80) ? 0 : a;
}
static void hang_back(unsigned o)
{
	so8(o, 0xa1, wait_time(o));
	so8(o, 0xa3, 0);
	so8(o, 0xa4, 0);
}

/* $C0:5E29: an attack script at random ([+ED]+$0C, +$80 by +9D) into [+E4] */
static void pick_attack(unsigned o)
{
	const uint8_t *q = load_f6(o, 0x0c);
	w8(0x0000, ((o8(o, 0x9d) & 0x1c) << 2) & 0xff);
	w8(0x0001, 0);
	unsigned y = ((rng() & 0x000f) + r16(0x0000) + 0x0080) & 0xFFFF;
	unsigned b = F6B(q, o, y);
	w16(0x1e86, b);
	y = (b * 3 + 0x0109) & 0xFFFF;
	so8(o, 0xe4, F6B(q, o, y));
	so8(o, 0xe5, F6B(q, o, y + 1));
	so8(o, 0xe6, F6B(q, o, y + 2));
	clear_ab(o);
}

/* $C0:5F87: walk toward ($0004, $0006) ($FFFF: either kept) for at most $0002 frames (+AB counts) */
static void walk_to(unsigned o)
{
	if (r16(0x0002) == o16(o, 0xab)) { clear_ab(o); return; }
	unsigned x = 0;
	if (r16(0x0004) != 0xffff) {
		unsigned t = r16(0x0004) & 0xffc0;
		w16(0x0000, t);
		unsigned u = o16(o, O_X) & 0xffc0;
		if (u != t) x = cmp_minus(u, t) ? 6 : 0x0c;
	}
	if (r16(0x0006) != 0xffff) {
		unsigned t = r16(0x0006) & 0xffc0;
		w16(0x0000, t);
		unsigned u = o16(o, O_Y) & 0xffc0;
		if (u != t) x += cmp_minus(u, t) ? 4 : 2;
	}
	if (!x) { clear_ab(o); return; }
	so16(o, 0x24, cart16(0xc05ff9 + x - 2));
	so16(o, 0xab, o16(o, 0xab) + 1);
}

/* the AI script ops ($C0:5F10): 0 stay on this op, $FF end, else the op's length */
static unsigned ai_op(unsigned o, unsigned x, const uint8_t *q);
static unsigned aop_anim(unsigned o, const uint8_t *q)        /* $02 ($6019): play animation b3 and wait for it (or w1 frames) */
{
	unsigned v = o16(o, 0xab);
	if (!v) {
		so8(o, O_ANIM_REQ, E4B(q, o, 3));
		so8(o, O_ANIM_CMD, 0);
		set8(o + 0xb2, 0x08);
	} else if (v == E4W(q, o, 1) || !o8(o, O_ANIM)) {
		clr8(o + 0xb2, 0x08);
		clear_ab(o);
		return 4;
	}
	so16(o, 0xab, o16(o, 0xab) + 1);
	return 0;
}
static unsigned aop_wait(unsigned o, const uint8_t *q)        /* $06 ($60F9): when hit, wait a random time (else end) */
{
	unsigned v = o16(o, 0xab);
	if (v) {
		if (o16(o, 0xad) != v) goto more;
		so16(o, 0xab, 0);
		goto done;
	}
	if (!o8(o, 0x50)) return 0xff;
	{
		unsigned a = wait_time(o);
		so8(o, 0xad, a);
		so8(o, 0xae, 0);
		if (a) goto more;
	}
done:
	clear_ab(o);
	return 1;
more:
	so16(o, 0xab, o16(o, 0xab) + 1);
	return 0;
}
/* op $07 ($612F): grab the target: holding (+80): until the animation ends, then let go (+B2 bit 3) and go on;
 * else the target free (not scripted, not immune +06 bit 6, not +08 bit 4) and within reach (w1 across, $120 in
 * depth: $C0:6920): both hold states, +03 from b3, wait */
static unsigned aop_grab(unsigned o, const uint8_t *q)
{
	if (o8(o, 0x80) | o8(o, 0x81)) {
		if (o8(o, 0x02)) return 0;
		clr8(o + 0xb2, 0x08);
		return 5;
	}
	if (o8(o, 0x38)) return 5;
	unsigned x = o16(o, 0xa5);
	if (!x || (r8(x) & 0x08) || (r8(x + 0x06) & 0x40) || (r8(x + 0x08) & 0x10)) return 5;
	w16(0x0000, E4W(q, o, 1));
	w16(0x0002, 0x0120);
	if (!grab_reach(o, x)) return 5;
	set8(o + 0xb2, 0x08);
	so8(o, 0x0c, 1);
	so16(o, 0x80, 0x00f0);
	so16(o, 0x82, x);
	w16(x + 0x82, o);
	w8(x + 0x0c, 2);
	w8(x + 0x07, r8(x + 0x07) | 0x10);
	so8(o, 0x03, E4B(q, o, 3));
	so8(o, 0x12, 0);
	return 0;
}
static unsigned aop_walk(unsigned o, const uint8_t *q)        /* $08 ($61AF): walk to the target's side (w3 across, w5 depth), w1 frames, running */
{
	face_target(o);
	if (!(o8(o, 0x48) & 0x80)) return 7;
	unsigned x = o16(o, 0xa5);
	if (!x) return 7;
	w16(0x0002, E4W(q, o, 1));
	if (left(o)) w16(0x0004, E4W(q, o, 3) + r16(x + O_X));
	else w16(0x0004, r16(x + O_X) - E4W(q, o, 3));
	unsigned c = r16(0x0d84);
	if (!cmp_minus(c, r16(0x0004))) w16(0x0004, c);
	else {
		c = (c + 0x1000) & 0xFFFF;
		if (cmp_minus(c, r16(0x0004))) w16(0x0004, c);
	}
	w16(0x0006, E4W(q, o, 5) + r16(x + O_Y));
	walk_to(o);
	so16(o, 0x24, o16(o, 0x24) | o16(o, 0x2c));
	return o16(o, 0xab) ? 0 : 7;
}

/* op $05 ($60DB): a pending script (+F3) taken up within distance +A7 of the target */
static unsigned aop_pending(unsigned o, const uint8_t *q)
{
	so16(o, 0xa7, E4W(q, o, 1));
	so8(o, 0xf3, E4B(q, o, 3)); so8(o, 0xf4, E4B(q, o, 4)); so8(o, 0xf5, E4B(q, o, 5));
	return 6;
}
/* op $0B ($628B): choose a target and face it */
static unsigned aop_target(unsigned o, const uint8_t *q)
{
	choose_target(o);
	if (r16(0x000e)) face_target(o);   /* X as $5679 leaves it: the last player slot it looked at */
	return 1;
}
/* op $0C ($629B): walk to a point of the screen (w3, w5 from the camera), w1 frames */
static unsigned aop_walk_screen(unsigned o, const uint8_t *q)
{
	face_target(o);
	if (!(o8(o, 0x48) & 0x80)) return 7;
	w16(0x0002, E4W(q, o, 1));
	w16(0x0004, E4W(q, o, 3) + r16(0x0d84));
	w16(0x0006, E4W(q, o, 5) + r16(0x0d86));
	walk_to(o);
	return o8(o, 0xab) ? 0 : 7;
}
/* op $0D ($62D6): a stage trigger ($0FA3, by whom $0FA4) */
static unsigned aop_trigger(unsigned o, const uint8_t *q)
{
	w16(0x0fa4, o);
	w8(0x0fa3, E4B(q, o, 1));
	return 2;
}

/* op $01 ($5F57): walk to a stage point (w1 frames, w3 x, w5 y) */
static unsigned aop_walk_point(unsigned o, const uint8_t *q)
{
	if (!(o8(o, 0x48) & 0x80)) return 7;
	w16(0x0002, E4W(q, o, 1));
	w16(0x0004, E4W(q, o, 3));
	w16(0x0006, E4W(q, o, 5));
	walk_to(o);
	return (o8(o, 0xab) | o8(o, 0xac)) ? 0 : 7;
}
/* op $04 ($6060): hold a pad (w3: low nibble a direction by facing ($C0:5FF9), bits 4-6 attack / jump / run) for
 * w1 frames (after the first frame only its up / down bits) */
static unsigned aop_pad(unsigned o, const uint8_t *q)
{
	unsigned v = o16(o, 0xab);
	if (v) {
		if (E4W(q, o, 1) == v) { so16(o, 0xab, 0); return 5; }
		so16(o, 0x24, o16(o, 0xa3) & 0x0f00);
		so16(o, 0xab, o16(o, 0xab) + 1);
		return 0;
	}
	so16(o, 0xa3, 0);
	unsigned b = E4W(q, o, 3);
	if (b) {
		unsigned x = 0;
		if (b & 0x000f) {
			unsigned i = ((b & 0x000f) - 1) * 2;
			if (o16(o, O_FLAGS) & 0x0080) i += 0x10;
			x = cart16(0xc05ff9 + i);
		}
		if (b & 0x0010) x |= o16(o, 0x28);
		if (b & 0x0020) x |= o16(o, 0x2a);
		if (b & 0x0040) x |= o16(o, 0x2c);
		so16(o, 0xa3, x);
	}
	so16(o, 0x24, o16(o, 0xa3));
	so16(o, 0xab, o16(o, 0xab) + 1);
	return 0;
}

/* op $03 ($6055): the stage's progress mark ($0DBE, which the enemy script can wait for) */
static unsigned aop_mark(unsigned o, const uint8_t *q)
{
	w8(0x0dbe, E4B(q, o, 1));
	return 2;
}
/* op $16 ($642E): wait for the partner (+9B): each sets its bit (+04) in $0DBF + b1; go on when both have, or
 * when there is no partner */
static unsigned aop_meet(unsigned o, const uint8_t *q)
{
#if ARCADE_3P
	if (o == P3) return 2;                         /* (arcade) P3 is not in the two players' meeting: it goes on */
#endif
	unsigned x = o16(o, 0x9b);
	if (!(r8(x) & 0x01)) return 2;
	unsigned k = E4B(q, o, 1);
	w8(0x0dbf + k, r8(0x0dbf + k) | o8(o, 0x04));
	return r8(0x0dbf + k) == 0x03 ? 2 : 0;
}
/* op $17 ($6455): walk to the target's depth + w3, w1 frames, running */
static unsigned aop_walk_depth(unsigned o, const uint8_t *q)
{
	face_target(o);
	if (!(o8(o, 0x48) & 0x80)) return 5;
	unsigned x = o16(o, 0xa5);
	if (!x) return 5;
	w16(0x0002, E4W(q, o, 1));
	w16(0x0004, 0xffff);
	w16(0x0006, E4W(q, o, 3) + r16(x + O_Y));
	walk_to(o);
	so16(o, 0x24, o16(o, 0x24) | o16(o, 0x2c));
	return o16(o, 0xab) ? 0 : 5;
}
/* op $18 ($6497): the stage's throw-in ($041B = 8, $0472 = $3C) */
static unsigned aop_throw_in(unsigned o, const uint8_t *q)
{
	(void)o;
	w8(0x041b, 0x08);
	w8(0x0472, 0x3c);
	return 1;
}

/* op $14 ($63CA): wait until the animation (+02) has been idle for $3C counts (+AB) */
static unsigned aop_idle(unsigned o, const uint8_t *q)
{
	if (!o16(o, 0xab) && o8(o, 0x14)) {          /* $63D6: a weapon held: animation $2F (put it away) first */
		so8(o, O_ANIM_REQ, 0x2f);
		so8(o, 0x12, 0);
		so8(o, 0xab, 1);
		so8(o, 0xac, 0);
		set8(o + 0xb2, 0x01);
		return 0;
	}
	if (!o8(o, 0x02)) {
		so16(o, 0xab, o16(o, 0xab) + 1);
		if (!cmp_minus(o16(o, 0xab), 0x003c)) {
			clr8(o + 0xb2, 0x01);
			so8(o, 0xab, 0);
			so8(o, 0xac, 0);
			return 1;
		}
	}
	set8(o + 0xb2, 0x01);
	return 0;
}

/* op $15 ($640C): wait until not hit nor held (+07 bits 0 and 4, +3A / +3C / +3E) */
static unsigned aop_free(unsigned o, const uint8_t *q)
{
	if ((o16(o, 0x07) & 0x0011) | o16(o, 0x3a) | o16(o, 0x3c) | o16(o, 0x3e)) {
		set8(o + 0xb2, 0x01);
		return 0;
	}
	clr8(o + 0xb2, 0x01);
	return 1;
}

/* op $0A ($624D): go on (7 bytes) unless the byte at a work RAM address equals the script's (then a jump) */
static unsigned aop_if_byte(unsigned o, const uint8_t *q)
{
	if (r8(E4W(q, o, 1)) != E4B(q, o, 3)) return 7;
	w8(0x0000, E4B(q, o, 4));                    /* $6263: equal: the script goes on at the 24-bit address */
	w8(0x0001, E4B(q, o, 5));
	w8(0x0002, E4B(q, o, 6));
	so8(o, 0xe4, r8(0x0000)); so8(o, 0xe5, r8(0x0001)); so8(o, 0xe6, r8(0x0002));
	so8(o, 0xab, 0); so8(o, 0xac, 0);
	return 0;
}

/* op $09 ($6221): the script goes on at the 24-bit address */
static unsigned aop_jump(unsigned o, const uint8_t *q)
{
	w8(0x0000, E4B(q, o, 1));
	w8(0x0001, E4B(q, o, 2));
	w8(0x0002, E4B(q, o, 3));
	so8(o, 0xe4, r8(0x0000)); so8(o, 0xe5, r8(0x0001)); so8(o, 0xe6, r8(0x0002));
	so8(o, 0xab, 0); so8(o, 0xac, 0);
	return 0;
}

/* op $11 ($6333): the target (+A5) = the first live object $0700-$0A00 of the script's set (+01 bits 0-5); none:
 * the script ends */
static unsigned aop_find(unsigned o, const uint8_t *q)
{
	for (unsigned x = 0x0700; x <= 0x0a00; x += 0x100)
		if ((r8(x) & 0x01) && (r8(x + 0x01) & 0x3f) == E4B(q, o, 1)) { so16(o, 0xa5, x); return 2; }
	return 0xff;
}

/* ops $0E / $0F ($62E9 / $6308): +3C / +3E = the script's word, +09 bit 4 / 5 set; $FFFF: the bit cleared */
static unsigned aop_word_flag(unsigned o, const uint8_t *q, unsigned f, unsigned bit)
{
	unsigned v = E4W(q, o, 1);
	if (v == 0xffff) { clr8(o + 0x09, bit); return 3; }
	so16(o, f, v);
	set8(o + 0x09, bit);
	return 3;
}
/* op $10 ($6327): +0E = the script's byte */
static unsigned aop_0e(unsigned o, const uint8_t *q) { so8(o, 0x0e, E4B(q, o, 1)); return 2; }

/* op $12 ($638D): op $01 facing the target first; done when +AB is 0 (the 65816 tests +AB twice, not +AB | +AC)
 * (no AI script has it: tools/rom/ff3_anim.py) */
static unsigned aop_walk_point_facing(unsigned o, const uint8_t *q)
{
	if (!(o8(o, 0x48) & 0x80)) return 7;
	face_target(o);
	w16(0x0002, E4W(q, o, 1));
	w16(0x0004, E4W(q, o, 3));
	w16(0x0006, E4W(q, o, 5));
	walk_to(o);
	return o8(o, 0xab) ? 0 : 7;
}
/* op $13 ($63C0): $041F = $3C (no AI script has it) */
static unsigned aop_041f(unsigned o, const uint8_t *q) { (void)o; (void)q; w8(0x041f, 0x3c); return 1; }

/* the AI script ops by index ((op - 1) * 2, table $C0:5F10) */
static unsigned ai_op(unsigned o, unsigned x, const uint8_t *q)
{
	switch (x) {
	case 0x00: return aop_walk_point(o, q);   /* op $01 */
	case 0x02: return aop_anim(o, q);         /* op $02 */
	case 0x04: return aop_mark(o, q);         /* op $03 */
	case 0x06: return aop_pad(o, q);          /* op $04 */
	case 0x0a: return aop_wait(o, q);         /* op $06 */
	case 0x0c: return aop_grab(o, q);         /* op $07 */
	case 0x0e: return aop_walk(o, q);         /* op $08 */
	case 0x08: return aop_pending(o, q);      /* op $05 */
	case 0x10: return aop_jump(o, q);         /* op $09 */
	case 0x12: return aop_if_byte(o, q);      /* op $0A */
	case 0x14: return aop_target(o, q);       /* op $0B */
	case 0x16: return aop_walk_screen(o, q);  /* op $0C */
	case 0x18: return aop_trigger(o, q);      /* op $0D */
	case 0x1a: return aop_word_flag(o, q, 0x3c, 0x10);   /* op $0E */
	case 0x1c: return aop_word_flag(o, q, 0x3e, 0x20);   /* op $0F */
	case 0x1e: return aop_0e(o, q);           /* op $10 */
	case 0x20: return aop_find(o, q);         /* op $11 */
	case 0x26: return aop_idle(o, q);         /* op $14 */
	case 0x28: return aop_free(o, q);         /* op $15 */
	case 0x2a: return aop_meet(o, q);         /* op $16 */
	case 0x2c: return aop_walk_depth(o, q);   /* op $17 */
	case 0x2e: return aop_throw_in(o, q);     /* op $18 */
	case 0x22: return aop_walk_point_facing(o, q);   /* op $12 */
	case 0x24: return aop_041f(o, q);         /* op $13 */
	default: not_ported(cart16(0xc05f10 + x) | 0xc00000); return 0;
	}
}

/* $C0:5E7F: run the AI script at [+E4] (a pending one in +F3 takes over within +A7 of the target): 1 while it
 * runs, 0 when it ended */
static int run_script(unsigned o)
{
	if (o8(o, 0xf3) | o8(o, 0xf4) | o8(o, 0xf5)) {
		unsigned x = o16(o, 0xa5);
		unsigned d = abs16(o16(o, O_X) - r16(x + O_X));
		w16(0x0000, d);
		d = (abs16(o16(o, O_Y) - r16(x + O_Y)) + d) & 0xFFFF;
		if (cmp_minus(d, o16(o, 0xa7))) {
			so8(o, 0xe4, o8(o, 0xf3)); so8(o, 0xe5, o8(o, 0xf4)); so8(o, 0xe6, o8(o, 0xf5));
			clear_f3(o);
			clear_ab(o);
		}
	}
	for (;;) {
		const uint8_t *q = e4p(o);
		unsigned b = E4B(q, o, 0);
		if (!b) break;
		unsigned x = ((b - 1) * 2) & 0xFFFF;
		if (!cmp_minus(x, 0x0030)) not_ported(0xc05f40);
		unsigned r = ai_op(o, x, q);
		if (!r) return 1;
		if (r == 0xff) break;
		unsigned c = o8(o, 0xe4) + r;
		so8(o, 0xe4, c);
		c = o8(o, 0xe5) + (c >> 8);
		so8(o, 0xe5, c);
		so8(o, 0xe6, o8(o, 0xe6) + (c >> 8));
		clear_ab(o);
	}
	clear_f3(o);
	return 0;
}

/* $C0:64A4: a player close enough to the AI's own trigger list ([+ED]+$12: the distance, then chances by
 * level +9D (+$20 when +A0 bit 0))? */
static int near_trigger(unsigned o)
{
	const uint8_t *q = load_f6(o, 0x12);
	if (!(o8(o, 0xf8) | o8(o, 0xf6) | o8(o, 0xf7))) return 0;
	w16(0x0008, F6W(q, o, 0));
	w16(0x0002, players_of(o, 0));
	w16(0x0004, players_of(o, 1));
	w16(0x0006, players_of(o, 2));
	int near = 0;
	for (unsigned k = 0; k < 3 && !near; k++) {
		unsigned x = r16(0x0002 + 2 * k);
		if (!x) continue;
		unsigned d = dist_to(o, &x);
		if (x && cmp_minus(d, r16(0x0008))) near = 1;
	}
	if (!near) return 0;
	unsigned y = ((((o8(o, 0xa0) & 0x01) ? 0x20 : 0) + o8(o, 0x9d)) & 0xff) + 2;
	return (((rng() & 0x1f) - F6B(q, o, y)) & 0x80) != 0;
}

/* the modes' common check: hit / held (+0C bit 1, +07 bits 0 and 4) */
static unsigned blocked(unsigned o)
{
	w8(0x0000, o8(o, O_HELD) & 0x02);
	return (o8(o, O_STATE07) & 0x11) | r8(0x0000);
}
static int target_gone(unsigned x) { return !x || !(r8(x) & 0x01) || (r8(x + 0x07) & 0x11); }

static void mode3(unsigned o);
static void mode7(unsigned o);
static void mode4(unsigned o);
static void mode8(unsigned o);
static void mode9(unsigned o);

static void mode0(unsigned o)
{
	if (blocked(o)) { so8(o, 0x9f, 5); return; }
	if (!o8(o, 0xa1)) {
		choose_target(o);
		const uint8_t *q = load_f6(o, 0x0c);
		unsigned a = o8(o, 0x96);
		w16(0x1e86, a);
		unsigned y = (a * 3 + 0x0100) & 0xFFFF;
		so8(o, 0xe4, F6B(q, o, y));
		so8(o, 0xe5, F6B(q, o, y + 1));
		so8(o, 0xe6, F6B(q, o, y + 2));
		so8(o, 0xa1, 1);
		clear_ab(o);
	}
	if (!run_script(o)) { hang_back(o); so8(o, 0x9f, 4); }
}

/* $C0:6554: with a partner (+9B), the AI level +9D moves by a random step from the level data's first table
 * ([+ED] -> [+F6], 16 bytes a row): the row by the partner's +9E bit 0 / 1 (that bit taken) or else by this one's
 * lowest of bits 1-7 (taken); the new level kept only inside $1F3C (excluded) - $1F3B (excluded) */
static void level_step(unsigned o)
{
	unsigned x = o16(o, 0x9b), y;
	if (!x) return;
	unsigned ev = x + 0x9e;
#if ARCADE_3P
	if (o == P3) ev = P3_EV;                       /* (arcade) a CPU P3: P1's events from its own copy (script.c),
	                                                * so P2's step, which clears P1's bits, and P3's both see them */
#endif
	unsigned a = r8(ev);
	if (a & 0x01) { w8(ev, a & 0xfe); y = 0x00; }
	else if (a & 0x02) { w8(ev, a & 0xfd); y = 0x10; }
	else {
		static const uint8_t row[8] = { 0, 0x20, 0x30, 0x40, 0x50, 0x50, 0x70, 0x70 };
		a = o8(o, 0x9e);
		unsigned k;
		for (k = 1; k < 8 && !(a & (1u << k)); k++) {}
		if (k == 8) return;
		clr8(o + 0x9e, 1u << k);
		y = row[k];
	}
	const uint8_t *q = load_f6(o, 0);
	unsigned r = rng() & 0x000f;
	w16(0x0000, r);
	unsigned v = (F6B(q, o, (y + r) & 0xFFFF) + o8(o, 0x9d)) & 0xff;
	if (!cmp_minus8(v, r8(0x1f3b))) return;
	if (v == r8(0x1f3c) || cmp_minus8(v, r8(0x1f3c))) return;
	so8(o, 0x9d, v);
}

static void mode2(unsigned o);
static void mode1(unsigned o)
{
	if (blocked(o)) { so8(o, 0x9f, 5); return; }
	level_step(o);
	choose_target(o);
	if (!o16(o, 0xa5)) {
		wander_dir(o);
		so8(o, 0xa2, 0);
		so8(o, 0x9f, 9);
		mode9(o);
		return;
	}
	unsigned y = partner_side(o);
	if (y != 0xffff && (rng() & 1)) {
		partner_dir(o, 1, y);
		so8(o, 0xa5, 0);
		so8(o, 0xa6, 0);
		so8(o, 0xa2, 0);
		so8(o, 0x9f, 9);
		mode9(o);
		return;
	}
	approach_side(o);
	if (o8(o, 0xa2) == 0xff) {
		face_target(o);
		toward_target(o);
		so8(o, 0x9f, 4);
		mode4(o);
		return;
	}
	so8(o, 0x9f, 2);
	mode2(o);
}

static void mode2(unsigned o)
{
	if (blocked(o)) { so8(o, 0x9f, 5); return; }
	if ((o8(o, 0x04) & 0x03) && (o8(o, O_HELD) & 0x01)) {   /* a CPU player held: struggle */
		held_script(o);
		so8(o, 0x9f, 7);
		mode7(o);
		return;
	}
	if (!(o8(o, 0x04) & 0x03) && (o8(o, 0x09) & 0x04) && !(o8(o, 0xb2) & 0x40)) {
		so8(o, 0x9f, 8);
		so8(o, 0xab, 0);
		mode8(o);
		return;
	}
	if (o8(o, 0xa2)) {
		face_target(o);
		if (player_in_reach(o)) { pick_attack(o); so8(o, 0x9f, 3); mode3(o); return; }
		if (target_gone(o16(o, 0xa5))) { so8(o, 0x9f, 1); return; }
	}
	if (o8(o, 0x48) & 0x80) {
		if (!o8(o, 0xa2)) { pick_attack(o); so8(o, 0x9f, 3); mode3(o); return; }
		if (approach(o)) return;
	}
	unsigned p = next_plan(o);
	if (p == 0) { hang_back(o); so8(o, 0x9f, 4); mode4(o); return; }
	if (p == 1) {
		so8(o, 0xa2, (o8(o, 0xa2) & 7) + 1);
		hold_time(o);
		return;
	}
	if (p == 2) {
		so8(o, 0xa2, ((o8(o, 0xa2) - 2) & 7) + 1);
		hold_time(o);
		return;
	}
	pick_attack(o);
	so8(o, 0x9f, 3);
	mode3(o);
}

/* modes 3 and 7: run the attack script while the target is still the one engaged */
static void attack_body(unsigned o)
{
	if (!(o8(o, 0xb2) & 0x08)) {
		unsigned x = o16(o, 0xa5);
		if (!x || !(r8(x) & 0x01)) goto lost;
		if (r8(x + 0x07) & 0x11) {
			unsigned v = r16(x + 0x60);
			if (!v) v = r16(x + 0x82);
			if (v) {
				w16(0x0000, v);
				if (v != o) goto lost;
			}
		}
	}
	if (run_script(o)) return;
	clear_f3(o);
	if (target_gone(o16(o, 0xa5))) goto lost;
	toward_target(o);
	so8(o, 0xa1, o8(o, 0xa1) >> 1);
	so8(o, 0x9f, 4);
	mode4(o);
	return;
lost:
	clear_f3(o);
	so8(o, 0x9f, 1);
}
static void mode3(unsigned o)
{
	if (blocked(o)) { clear_f3(o); so8(o, 0x9f, 5); return; }
	if ((o8(o, 0x04) & 0x03) && (o8(o, O_HELD) & 0x01)) {   /* a CPU player held: struggle */
		so16(o, 0xa5, o16(o, O_HOLDER));
		held_script(o);
		so8(o, 0x9f, 7);
		return;
	}
	attack_body(o);
}
static void mode7(unsigned o)
{
	if (blocked(o)) { clear_f3(o); so8(o, 0x9f, 5); return; }
	attack_body(o);
}

static void mode4(unsigned o)
{
	if (blocked(o)) { so8(o, 0x9f, 5); return; }
	if ((o8(o, 0x04) & 0x03) && (o8(o, O_HELD) & 0x01)) {   /* a CPU player held: struggle */
		so16(o, 0xa5, o16(o, O_HOLDER));
		held_script(o);
		so8(o, 0x9f, 7);
		return;
	}
	if (!(o8(o, 0x04) & 0x03) && (o8(o, 0x09) & 0x04) && !(o8(o, 0xb2) & 0x40)) {
		so8(o, 0x9f, 8);
		so8(o, 0xab, 0);
		mode8(o);
		return;
	}
	if (player_in_reach(o)) { pick_attack(o); so8(o, 0x9f, 3); return; }
	if (o8(o, 0xa2)) {
		unsigned x = o16(o, 0xa5);
		if (target_gone(x)) goto stop;
		face_target(o);
	}
	{
		unsigned a = (o8(o, 0xa1) - 1) & 0xff;
		if (a & 0x80) goto stop;
		so8(o, 0xa1, a);
		walk(o);
		return;
	}
stop:
	so8(o, 0xa3, 0);
	so8(o, 0xa4, 0);
	so8(o, 0x24, 0);
	so8(o, 0x25, 0);
	so8(o, 0x9f, 1);
}

static void mode5(unsigned o)
{
	unsigned a = blocked(o);
	if (a) { so8(o, 0xa0, a); return; }
	if (near_trigger(o)) {
		so16(o, 0x24, o16(o, 0x28) | o16(o, 0x2a));
		so8(o, 0x9f, 6);
		return;
	}
	toward_target(o);
	if (o8(o, 0x60)) {
		so8(o, 0xa5, o8(o, 0x60));
		pick_attack(o);
		so8(o, 0x9f, 3);
		mode3(o);
		return;
	}
	so8(o, 0x9f, 1);
}

static void mode6(unsigned o) { if (!o8(o, O_ANIM)) so8(o, 0x9f, 1); }

static void mode8(unsigned o)
{
	unsigned a = (o8(o, 0xab) - 1) & 0xff;
	so8(o, 0xab, a);
	if (!(a & 0x80)) { so16(o, 0x24, o16(o, 0xa3)); return; }
	if (!(o8(o, 0x09) & 0x04)) { so8(o, 0x9f, 1); return; }
	unsigned y = !cmp_minus((r16(0x0d84) + 0x0800) & 0xFFFF, o16(o, O_X)) ? 8 : 0;
	unsigned r = rng() & 0x0006;
	w16(0x0000, r);
	unsigned v = cart16(0xc055fa + y + r);
	so16(o, 0x24, v);
	so16(o, 0xa3, v);
	so8(o, 0xab, rng() & 0x3f);
}

static void mode9(unsigned o)
{
	if (blocked(o)) { so8(o, 0x9f, 5); return; }
	if ((o8(o, 0x04) & 0x03) && (o8(o, O_HELD) & 0x01)) {   /* a CPU player held: struggle */
		so16(o, 0xa5, o16(o, O_HOLDER));
		held_script(o);
		so8(o, 0x9f, 7);
		return;
	}
	if (!(o8(o, 0x04) & 0x03) && (o8(o, 0x0a) & 0x03) && !(o8(o, 0xb2) & 0x40)) {
		so8(o, 0x9f, 8);
		so8(o, 0xab, 0);
		mode8(o);
		return;
	}
	if (player_in_reach(o)) { pick_attack(o); so8(o, 0x9f, 3); return; }
	unsigned a = (o8(o, 0xa1) - 1) & 0xff;
	if (a & 0x80) {
		so8(o, 0xa3, 0);
		so8(o, 0xa4, 0);
		so8(o, 0x24, 0);
		so8(o, 0x25, 0);
		so8(o, 0x9f, 1);
		return;
	}
	so8(o, 0xa1, a);
	walk(o);
}

/* $C0:51FC: one frame of an enemy's AI */
void ai_step(unsigned o)
{
	if (!(o8(o, 0xed) | o8(o, 0xee) | o8(o, 0xef))) return;
	w8(0x0462, r8(0x0462) + 1);
	so8(o, 0x24, 0);
	so8(o, 0x25, 0);
	switch (o8(o, 0x9f)) {
	case 0: mode0(o); break;
	case 1: mode1(o); break;
	case 2: mode2(o); break;
	case 3: mode3(o); break;
	case 4: mode4(o); break;
	case 5: mode5(o); break;
	case 6: mode6(o); break;
	case 7: mode7(o); break;
	case 8: mode8(o); break;
	case 9: mode9(o); break;
	default: not_ported(0xc05215);
	}
}

/* $C0:5162: a character under a stage script (+00 bit 3: walk-ins, cut scenes): script +AA (1-based) from the
 * table at [$0408] starts; the AI script ops run until one waits; at the end +00 bit 3 and +07 bit 7 clear */
void scripted_step(unsigned o)
{
	so8(o, 0x24, 0);
	so8(o, 0x25, 0);
	unsigned a = o8(o, 0xaa);
	if (a) {
		so8(o, 0xa9, a);
		so8(o, 0xaa, 0);
		unsigned t = ((o8(o, 0xa9) - 1) & 0xFFFF);
		w16(0x1e86, t);
		t = (t * 3) & 0xFFFF;
		w16(0x0000, t);
		unsigned c = r8(0x0000) + r8(0x0408);
		w8(0x0000, c);
		c = r8(0x0001) + r8(0x0409) + (c >> 8);
		w8(0x0001, c);
		uint32_t p = r16(0x0000) | (uint32_t)((r8(0x040a) + (c >> 8)) & 0xff) << 16;
		so8(o, 0xe4, long8(p));
		so8(o, 0xe5, long8(p + 1));
		so8(o, 0xe6, long8(p + 2));
		so8(o, 0xab, 0);
	}
	if (o8(o, 0xa9)) {
		for (;;) {
			const uint8_t *q = e4p(o);
			unsigned b = E4B(q, o, 0);
			if (!b) break;
			unsigned x = ((b - 1) * 2) & 0xFFFF;
			if (!cmp_minus(x, 0x0030)) not_ported(0xc05f40);
			unsigned r = ai_op(o, x, q) & 0xff;
			if (!r) return;
			unsigned c = o8(o, 0xe4) + r;
			so8(o, 0xe4, c);
			c = o8(o, 0xe5) + (c >> 8);
			so8(o, 0xe5, c);
			so8(o, 0xe6, o8(o, 0xe6) + (c >> 8));
			clear_ab(o);
		}
	}
	so8(o, 0xa9, 0);
	clr8(o + O_FLAGS, 0x08);
	clr8(o + O_STATE07, 0x80);
}
