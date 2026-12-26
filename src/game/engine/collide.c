/* Movement and collision for the object step (FF3 $C0:A0DD-$AC6E): the collision map, the bodies in the way, the
 * screen and stage bounds, the height (jump) step. Read from the 65816 code (captures/re/c0_b1.txt), matched
 * call by call against Mesen2 recordings (tools/harness/ff3_check.c). Scratch words the 65816 code passes values
 * through are kept ($0002 / $0004 probe x / y, $0010 / $0012 the frame's move, $0014 / $0016 results). */
#include "collide.h"
#include "obj.h"

static inline int neg16(unsigned v) { return (v & 0x8000) != 0; }
static inline int cmp_minus(unsigned a, unsigned m) { return ((a - m) & 0x8000) != 0; }
static inline int cmp_minus8(unsigned a, unsigned m) { return ((a - m) & 0x80) != 0; }

/* $C0:A0DD: the object's screen position: $0002 x (its x and +30 offset by facing, less the camera x $0D84),
 * $0004 y (y less the camera y $0D86, height +38 and +32), in pixels (12-bit signed); +69 counts a shake. */
void obj_screen_pos(unsigned o)
{
	unsigned x = (o8(o, O_FLAGS) & 0x80) ? o16(o, O_X) - o16(o, 0x30) : o16(o, O_X) + o16(o, 0x30);
	unsigned v = ((x - r16(0x0d84)) & 0xFFFF) >> 4;
	if (v & 0x0800) v |= 0xf000;
	w16(0x0002, v);
	unsigned s = o8(o, 0x69);
	if (s) {
		s = (s - 1) & 0xFF;
		so8(o, 0x69, s);
		if (s & 1) w16(0x0002, r16(0x0002) + ((o8(o, O_FLAGS) & 0x80) ? 2 : 0xFFFE));
	}
	unsigned a = 0;
	if (o16(o, 0x09) & 0x0008) a = (0x10000u - (r16(0x040e) & 0x0fff)) & 0xFFFF;
	v = ((a + o16(o, O_Y) - r16(0x0d86) - o16(o, 0x38) - o16(o, 0x32)) & 0xFFFF) >> 4;
	if (v & 0x0800) v |= 0xf000;
	w16(0x0004, v);
}

/* $C0:AA39: the collision map byte under ($0002, $0004) (1/16 px): the map at $7E:2000, 128 columns of 64 px
 * by rows of 8 px... indexed (y * 2) & $FF00 + (x * 4) >> 8 & $FE; x clamped to 0-$3F80. Writes $0000. */
unsigned map_at(void)
{
	w16(0x0000, (r16(0x0004) << 1) & 0xff00);
	unsigned x = r16(0x0002);
	if (neg16(x)) x = 0;
	else if (!cmp_minus(x, 0x4000)) x = 0x3f80;
	unsigned i = ((((x << 2) & 0xFFFF) >> 8) & 0xfe) + r16(0x0000);
	return r8(0x2000 + (i & 0xFFFF));
}

/* $C0:A712: is the body in slot b standing in the way of the point ($0002, $0004)? (Its depth within 0-$BF
 * below the point, x within its box +38 / +3C (from its hit-box record at [+BD]) widened by $E0.) */
static int __attribute__((noinline)) body_blocks_box(unsigned b);
/* (the 68000: most bodies are rejected by the first tests, before any register is saved: they are inline, the
 * box's test is a call) */
static inline __attribute__((always_inline)) int body_blocks(unsigned b)
{
	if (!(r8(b) & 0x01) || !(r8(b + 0x0b) & 0x80)) return 0;
	unsigned dy = (r16(0x0004) - r16e(b + O_Y)) & 0xFFFF;   /* (b: a slot, $100-aligned) */
	if (neg16(dy) || !cmp_minus(dy, 0x00c0)) return 0;
	return body_blocks_box(b);
}
/* (the record's +38 / +3C through long16, a call of its own: inline, its paths kept the registers body_blocks_box
 * saved at each call; the speed pass 5) */
static uint32_t __attribute__((noinline)) box_38_3c(uint32_t box)
{
	return (uint32_t)long16(box + 0x38) << 16 | long16(box + 0x3c);
}
static int __attribute__((noinline)) body_blocks_box(unsigned b)
{
	uint32_t box = o24(b, 0xbd);                     /* (b a slot: its field, no test of b's parity) */
	unsigned bx = r16e(b + O_X), w38, w3c;
#if NATIVE_WORDS
	if ((box >> 16) == 0x7e && !(box & 1) && (box & 0xffff) < RAM_SIZE - 0x40) {   /* (the 68000: a RAM record) */
		w38 = r16e((box & 0xffff) + 0x38); w3c = r16e((box & 0xffff) + 0x3c);
	} else
#endif
	{ uint32_t w = box_38_3c(box); w38 = w >> 16; w3c = w & 0xffff; }
	unsigned lo = (w38 + bx - 0x00e0) & 0xFFFF;
	if (!cmp_minus(lo, r16(0x0002))) return 0;
	unsigned hi = (w3c + bx + 0x00e0) & 0xFFFF;
	if (cmp_minus(hi, r16(0x0002))) return 0;
	return 1;
}

/* $C0:A6B7: the first of the bodies in slots $0700-$0A00 (those not masked by +04 bits 2-5) in the way of
 * ($0002, $0004): its height from its record ([+BD]+$3A, + $400; $400 -> $2000), or 0. */
unsigned body_in_way(unsigned o)
{
	static const unsigned slot[4] = { 0x0700, 0x0800, 0x0900, 0x0a00 };
	for (int i = 0; i < 4; i++) {
		if (o16(o, 0x04) & (0x04u << i)) continue;
		if (body_blocks(slot[i])) {
			unsigned v = long16(r24(slot[i] + 0xbd) + 0x3a);
			return v == 0x0400 ? 0x2000 : (v + 0x0400) & 0xFFFF;
		}
	}
	return 0;
}

/* $C0:A229: the map byte (+48) and the body in the way (+99) where the object stands; +0A bit 6 when blocked. */
void obj_probe(unsigned o)
{
	w16(0x0002, o16(o, O_X));
	w16(0x0004, o16(o, O_Y));
	so16(o, 0x48, map_at());
	unsigned b = body_in_way(o);
	so16(o, 0x99, b);
	if (b) set8(o + 0x0a, 0x40);
}

/* $C0:A24D: the screen's left / right bounds ($044B / $044D from the camera $0D84) and the stage's depth bounds
 * ($0700-$0D40 from $0D90) against the object's next position: +0A bits 0-3, +09 bit 2; objects with +04 bits
 * 0-1 are pushed back inside across. */
void obj_bounds(unsigned o)
{
	unsigned x = 0;
	unsigned v = (o16(o, O_X) + r16(0x0010) - r16(0x0d84)) & 0xFFFF;
	if (v == r16(0x044b) || cmp_minus(v, r16(0x044b))) {
		x = 1;
		if (o16(o, 0x04) & 0x0003) {
			unsigned t = (r16(0x0d84) + r16(0x044b)) & 0xFFFF;
			if (!cmp_minus(t, o16(o, O_X))) so16(o, O_X, t);
		}
	} else if (!cmp_minus(v, r16(0x044d))) {
		x = 2;
		if (o16(o, 0x04) & 0x0003) {
			unsigned t = (r16(0x0d84) + r16(0x044d)) & 0xFFFF;
			if (cmp_minus(t, o16(o, O_X))) so16(o, O_X, t);
		}
	}
	set8(o + 0x0a, x);
	if (x) set8(o + 0x09, 0x04);
	else clr8(o + 0x09, 0x04);
	x = 0;
	v = (o16(o, O_Y) + r16(0x0012) - r16(0x0d90)) & 0xFFFF;
	if (cmp_minus(v, 0x0700)) x = 4;
	else if (!cmp_minus(v, 0x0d40)) x = 8;
	set8(o + 0x0a, x);
}

/* $C0:A3F1: a player on a slope or stairs (map $10-$4F): the move bent by the slope's handler, chosen from the
 * table $C0:A44B (9 entries a slope kind: by the move's directions): handlers 1-13, all of the table $C0:A535. */
static unsigned half(unsigned v) { return neg16(v) ? (v >> 1) | 0x8000 : v >> 1; }   /* LSR, sign kept */
static void slope_move(unsigned o)
{
	unsigned k = (o16(o, 0x48) - 0x10) & 0xFFFF;
	if (!cmp_minus(k, 0x0020)) k = (k - 0x20) & 0xFFFF;
	w16(0x1e86, k);
	w16(0x0000, (k * 9) & 0xFFFF);
	unsigned x = 0;
	if (r16(0x0012)) x = neg16(r16(0x0012)) ? 3 : 6;
	if (r16(0x0010)) x += neg16(r16(0x0010)) ? 1 : 2;
	unsigned h = cart8(0xc0a44b + ((x + r16(0x0000)) & 0xFFFF));
	switch (h) {
	case 0: return;
	case 1:                                             /* $A54F: stopped */
		w16(0x0010, 0);
		w16(0x0012, 0);
		return;
	case 2:                                             /* $A556: the move across, the same in depth */
		if (o16(o, 0x0a) & 0x000c) { w16(0x0010, 0); w16(0x0012, 0); return; }
		w16(0x0012, r16(0x0010));
		return;
	case 3:                                             /* $A564: the move across, the other way in depth */
		if (o16(o, 0x0a) & 0x000c) { w16(0x0010, 0); w16(0x0012, 0); return; }
		w16(0x0012, (0x10000 - r16(0x0010)) & 0xFFFF);
		return;
	case 4:                                             /* $A576: the move in depth, the same across */
		if (o16(o, 0x0a) & 0x0003) { w16(0x0010, 0); w16(0x0012, 0); return; }
		w16(0x0010, r16(0x0012));
		return;
	case 5:                                             /* $A584: the move in depth, the other way across */
		if (o16(o, 0x0a) & 0x0003) { w16(0x0010, 0); w16(0x0012, 0); return; }
		w16(0x0010, (0x10000 - r16(0x0012)) & 0xFFFF);
		return;
	case 7:                                             /* $A5AD: across, half of it the other way in depth */
		if (o16(o, 0x0a) & 0x000c) { w16(0x0010, 0); w16(0x0012, 0); return; }
		w16(0x0012, half((0x10000 - r16(0x0010)) & 0xFFFF));
		return;
	case 9:                                             /* $A5DF: in depth, half of it the other way across */
		if (o16(o, 0x0a) & 0x0003) { w16(0x0010, 0); w16(0x0012, 0); return; }
		w16(0x0010, half((0x10000 - r16(0x0012)) & 0xFFFF));
		return;
	case 11:                                            /* $A61A: across turned into depth the other way, half across */
		if (o16(o, 0x0a) & 0x000c) { w16(0x0010, 0); w16(0x0012, 0); return; }
		w16(0x0012, (0x10000 - r16(0x0010)) & 0xFFFF);
		w16(0x0010, half(r16(0x0010)));
		return;
	case 6:                                             /* $A596: across, half of it in depth */
		if (o16(o, 0x0a) & 0x000c) { w16(0x0010, 0); w16(0x0012, 0); return; }
		w16(0x0012, half(r16(0x0010)));
		return;
	case 8:                                             /* $A5C8: in depth, half of it across */
		if (o16(o, 0x0a) & 0x0003) { w16(0x0010, 0); w16(0x0012, 0); return; }
		w16(0x0010, half(r16(0x0012)));
		return;
	case 10:                                            /* $A5FD: the move across turned into depth, half across */
		if (o16(o, 0x0a) & 0x000c) { w16(0x0010, 0); w16(0x0012, 0); return; }
		w16(0x0012, r16(0x0010));
		w16(0x0010, half(r16(0x0010)));
		return;
	case 12:                                            /* $A63E: the stairs: the depth move across, half of it in depth */
		if (o16(o, 0x0a) & 0x0003) { w16(0x0010, 0); w16(0x0012, 0); return; }
		w16(0x0010, r16(0x0012));
		w16(0x0012, half(r16(0x0012)));
		return;
	case 13:                                            /* $A65B: the same, the other way across */
		if (o16(o, 0x0a) & 0x0003) { w16(0x0010, 0); w16(0x0012, 0); return; }
		w16(0x0010, (0x10000 - r16(0x0012)) & 0xFFFF);
		w16(0x0012, half(r16(0x0012)));
		return;
	default:
		not_ported(cart16(0xc0a535 + (h - 1) * 2) | 0xc00000);
	}
}

/* $C0:A2D2: the frame's move ($0010, $0012) against the bounds bits, the collision map and the bodies: the move
 * is kept, slid along one axis, or stopped. */
void obj_move_check(unsigned o)
{
	unsigned x = r16(0x0010), y = r16(0x0012);
	if (x) {
		if (neg16(x)) { if (o8(o, 0x0a) & 0x01) x = 0; }
		else if (o8(o, 0x0a) & 0x02) x = 0;
	}
	if (y) {
		if (neg16(y)) { if (o8(o, 0x0a) & 0x04) y = 0; }
		else if (o8(o, 0x0a) & 0x08) y = 0;
	}
	w16(0x0010, x);
	w16(0x0012, y);
	if (!x && !y) return;
	w16(0x0002, x + o16(o, O_X));
	w16(0x0004, y + o16(o, O_Y));
	unsigned a = map_at();
	so16(o, 0x48, a);
	w16(0x0014, a);
	if (a & 0x80) {
		a = body_in_way(o);
		if (!a) return;
		w16(0x0016, a);
		so16(o, 0x48, 0x70);
	}
	if ((o16(o, 0x04) & 0x0003) && !(o16(o, 0x07) & 0x0011) && !o16(o, 0x38)) {
		unsigned m = o16(o, 0x48);
		if (cmp_minus(m, 0x0050) && !cmp_minus(m, 0x0010)) { slope_move(o); return; }
	}
	if (r16(0x0010)) {
		w16(0x0002, r16(0x0010) + o16(o, O_X));
		w16(0x0004, o16(o, O_Y));
		a = map_at();
		so16(o, 0x48, a);
		if (a & 0x80) {
			a = body_in_way(o);
			if (!a) { w16(0x0012, 0); return; }
			w16(0x0016, a);
			so16(o, 0x48, 0x70);
		}
	}
	if (r16(0x0012)) {
		w16(0x0004, r16(0x0012) + o16(o, O_Y));
		w16(0x0002, o16(o, O_X));
		a = map_at();
		so16(o, 0x48, a);
		if (a & 0x80) {
			a = body_in_way(o);
			if (!a) { w16(0x0010, 0); return; }
			w16(0x0016, a);
			so16(o, 0x48, 0x70);
		}
	}
	if (o16(o, 0x48) == 0x0070) {
		so16(o, 0x99, r16(0x0016));
		set8(o + 0x0a, 0x80);
		return;
	}
	w16(0x0010, 0);
	w16(0x0012, 0);
}

/* $C0:A67F: a step onto a map edge (map byte $01-$0F) by a player (+04 bits 0-1) on the ground: remembered in
 * +93 (the fall). */
void obj_edge(unsigned o)
{
	if (!r8(0x0014)) return;
	if (r8(0x0593) | r8(0x0693)) return;
	if (r8(0x041f) & o8(o, 0x04)) return;
	if (o8(o, O_FLAGS) & 0x04) return;
	if (!(o8(o, 0x04) & 0x03)) return;
	if (o8(o, O_HELD) & 0x03) return;
	if (o8(o, O_STATE07) & 0x11) return;
	unsigned a = r8(0x0014);
	if (!cmp_minus8(a, 0x10)) return;
	so8(o, 0x93, a);
}

/* $C0:A15B: the height step: +38 height, +3E vertical speed (+40 gravity, +42 / +44 the fall's step and limit);
 * landing on a body (+0A bit 6, +99 its height) and the landing animation. */
void obj_height(unsigned o)
{
	unsigned v = o16(o, 0x3e);
	if (v && !neg16(v)) {                       /* rising */
		so16(o, 0x38, v + o16(o, 0x38));
		if ((o16(o, 0x0a) & 0x0080) && cmp_minus(o16(o, 0x38), o16(o, 0x99))) {
			w16(0x0010, 0);
			w16(0x0012, 0);
		} else {
			w16(o + 0xb2, o16(o, 0xb2) & ~0x0002u);
		}
		w16(o + 0x0a, o16(o, 0x0a) | 0x0010);
		so16(o, 0x3e, o16(o, 0x3e) - o16(o, 0x40));
		return;
	}
	int land = 0;
	if (o16(o, 0x0a) & 0x0040) {
		if ((r16(0x0010) | r16(0x0012)) && !(o16(o, 0x0a) & 0x0080)) {
			if (cmp_minus(o16(o, 0x38), o16(o, 0x99))) land = 1;
			else w16(o + 0xb2, o16(o, 0xb2) & ~0x0002u);
		} else {
			if (cmp_minus(o16(o, 0x38), o16(o, 0x99))) {
				w16(o + 0xb2, o16(o, 0xb2) | 0x0002);
				return;
			}
		}
	} else {
		if ((r16(0x0010) | r16(0x0012)) && (o16(o, 0x0a) & 0x0080)) {
			if (cmp_minus(o16(o, 0x38), o16(o, 0x99))) { w16(0x0010, 0); w16(0x0012, 0); }
		} else if (o16(o, 0xb2) & 0x0002) land = 1;
	}
	if (land) {                                 /* $A1E6 */
		clr8(o + 0xb2, 0x02);
		if (o8(o, O_STATE07) & 0x11) set8(o + O_HEIGHT, 0x10);
		else {
			so8(o, O_ANIM_REQ, 0x2d);
			so8(o, O_ANIM_CMD, 0x01);
			so16(o, 0x3c, 0);
		}
	}
	v = (o16(o, 0x3e) + o16(o, 0x38)) & 0xFFFF;   /* $A204 */
	if (neg16(v) || !v) {
		so16(o, 0x38, 0);
		so16(o, 0x3e, 0);
		return;
	}
	so16(o, 0x38, v);
	w16(o + 0x0a, o16(o, 0x0a) | 0x0020);
	unsigned t = (o16(o, 0x3e) - o16(o, 0x42)) & 0xFFFF;
	if (!cmp_minus(t, o16(o, 0x44))) so16(o, 0x3e, t);
}

/* $C0:A76E: apply the move; +3A eased toward 0 by +46; +3C plus +1E. */
void obj_apply_move(unsigned o)
{
	so16(o, O_X, o16(o, O_X) + r16(0x0010));
	so16(o, O_Y, o16(o, O_Y) + r16(0x0012));
	if (o16(o, 0x46) && o16(o, 0x3a)) {
		unsigned v = o16(o, 0x3a), w;
		if (!neg16(v)) { w = (v - o16(o, 0x46)) & 0xFFFF; if (neg16(w)) w = 0; }
		else { w = (v + o16(o, 0x46)) & 0xFFFF; if (!neg16(w)) w = 0; }
		so16(o, 0x3a, w);
	}
	so16(o, 0x3c, o16(o, 0x3c) + o16(o, 0x1e));
}

/* $C0:AB26: the ground under the object: stage triggers ($0FA3, map bytes $81-$87), +09 bit 1 (standing on a
 * step: map bytes $30-$4F, $54, $55, or a body lower than the height), +06 bit 2 falls, +93 the edge fall,
 * then the off-screen check of +08 bit 3. */
void obj_ground(unsigned o)
{
	if (!r8(0x0fa3) && (o8(o, O_STATE07) & 0x01) && (o8(o, 0x0a) & 0x30) && !(o8(o, 0x08) & 0x08)) {
		unsigned m = o16(o, 0x48);
		if (!cmp_minus(m, 0x0081) && cmp_minus(m, 0x0088)) {     /* a trigger tile: its entry in $0F60 (8 bytes) */
			unsigned t = m - 0x80;
			w8(0x0fa3, t);
			unsigned x = ((t - 1) & 0xFF) * 8;
			int keep = 0;
			if (r16(0x0f60 + x)) {
				unsigned lo = ((r8(0x0f65 + x) << 7) - 0x1000) & 0xFFFF;
				if (cmp_minus(lo, r16(0x0d84)) && cmp_minus((r8(0x0f66 + x) << 7) & 0xFFFF, r16(0x0d84)) == 0)
					keep = 1;
			}
			if (keep) w16(0x0fa4, o);                       /* who stepped on it */
			else w8(0x0fa3, 0);
		}
	}
	int step = 0;
	unsigned m = o8(o, 0x48);
	if (!(m & 0x80)) {
		if (m == 0x54 || m == 0x55) step = 1;
		else if (!cmp_minus8(m, 0x30) && cmp_minus8(m, 0x50)) step = 1;
		else if (m == 0x70) {
			if (o16(o, 0x99) != 0x0800 && cmp_minus((o16(o, 0x38) + 0x0200) & 0xFFFF, o16(o, 0x99))) step = 1;
		}
	}
	if (step) set8(o + 0x09, 0x02);
	else clr8(o + 0x09, 0x02);
	if (o8(o, 0x06) & 0x04) {                   /* $ABD3: off its ground (map below $70) or off the screen's width: falls */
		unsigned a = o8(o, 0x48);
		int fall = (a - 0x70) & 0x80;
		if (!fall) {
			a = (o8(o, 0x35) - r8(0x0d85)) & 0xff;   /* its x against the camera's, in 256 px */
			fall = !((a - 0x15) & 0x80) || ((a - 0xfb) & 0x80);
		}
		if (fall) {
			so8(o, 0xff, a);
			clr8(o + 0x06, 0x04);
			so16(o, 0x38, 0);
			set8(o + 0x06, 0x08);
		}
	}
	if (o8(o, 0x93)) {                          /* $ABF9: its trigger n (1-based; the stage's 4-byte entries at $0436:
	                                             * a 24-bit script, a gate): once, unless the gate's object ($0F60 +
	                                             * 8 (g - 1)) is still there: the script into $0DB0-$0DB2 */
		unsigned y = ((o8(o, 0x93) - 1) * 4) & 0xff;
		so8(o, 0x93, 0);
		unsigned g = r8(0x0439 + y);
		if (!g || !(r8(0x0f60 + (g - 1) * 8) | r8(0x0f61 + (g - 1) * 8))) {
			if (r8(0x0436 + y) | r8(0x0437 + y) | r8(0x0438 + y)) {
				w8(0x0db0, r8(0x0436 + y));
				w8(0x0db1, r8(0x0437 + y));
				w8(0x0db2, r8(0x0438 + y));
			}
		}
	}
	if (o16(o, 0x08) & 0x0008) {                /* left 24 px behind the screen's left edge: removed */
		unsigned d = (o16(o, O_X) - r16(0x0d84)) & 0xFFFF;
		if (cmp_minus(d, 0xfe80)) {
			unsigned id = o8(o, 0x8a), x = 0;
			while (r8(0x0e27 + x) != id) {
				x += 2;
				if (!cmp_minus(x, 0x0010)) break;
			}
			w8(0x0e27 + x, 0);
			w8(0x0e28 + x, 0);
			so8(o, O_FLAGS, 0);
		}
	}
}

/* $C0:AA6C: does the body in slot x stop the move ($0006, $0008)? Tried whole, then along x, then along y (an
 * axis that is free is kept, the other zeroed). Blocked: +0A bit 7, +99 its height + $400; returns 1. */
static int body_stops(unsigned o, unsigned x)
{
	if (!(r8(x) & 0x01) || !(r8(x + 0x0b) & 0x80)) goto clear;
	unsigned dx = r16(0x0006), dy = r16(0x0008);
	if (!dx) {
		if (!dy) return 0;
		w16(0x0002, o16(o, O_X));
		w16(0x0004, o16(o, O_Y) + dy);
		if (body_blocks(x)) goto blocked;
		goto clear;
	}
	if (!dy) {
		w16(0x0002, o16(o, O_X) + dx);
		w16(0x0004, o16(o, O_Y));
		if (body_blocks(x)) goto blocked;
		goto clear;
	}
	w16(0x0002, o16(o, O_X) + dx);
	w16(0x0004, o16(o, O_Y) + dy);
	if (!body_blocks(x)) goto clear;
	w16(0x0002, o16(o, O_X) + dx);
	w16(0x0004, o16(o, O_Y));
	if (!body_blocks(x)) { w16(0x0008, 0); goto clear; }
	w16(0x0002, o16(o, O_X));
	w16(0x0004, o16(o, O_Y) + dy);
	if (!body_blocks(x)) { w16(0x0006, 0); goto clear; }
blocked:
	w16(o + 0x0a, o16(o, 0x0a) | 0x0080);
	so16(o, 0x99, 0x0400 + long16(r24(x + 0xbd) + 0x3a));
	return 1;
clear:
	so16(o, 0x99, 0);
	return 0;
}

/* $C0:A827: a scripted move ($0006, $0008) against the bodies (stopped) and the map's slope tiles, which turn it
 * (bit 7 walkable ends; $50-$63 and the $10-$4F ranges nudge x by $80 / y by $40 or $100; $70 and below $10
 * stop it). */
void obj_move_by(unsigned o)
{
	static const unsigned slot[4] = { 0x0700, 0x0800, 0x0900, 0x0a00 };
	for (int i = 0; i < 4; i++)
		if (!(o8(o, 0x04) & (0x04u << i)) && body_stops(o, slot[i])) goto stop;
	if (o8(o, O_STATE07) & 0x80) return;
	for (;;) {
		w16(0x0002, o16(o, O_X) + r16(0x0006));
		w16(0x0004, o16(o, O_Y) + r16(0x0008));
		unsigned a = map_at();
		if (a & 0x80) return;
		a &= 0xff;
		int dx = 0, dy = 0;
		switch (a) {
		case 0x50: dy = 0x40; break;
		case 0x51: dy = -0x40; break;
		case 0x52: case 0x54: dx = -0x80; break;
		case 0x53: case 0x55: dx = 0x80; break;
		case 0x60: dy = -0x100; break;
		case 0x61: dy = 0x100; break;
		case 0x62: dx = -0x100; break;
		case 0x63: dx = 0x100; break;
		case 0x70: goto stop;
		default:
			if (a < 0x10) goto stop;
			else if (a < 0x20) dx = -0x80;
			else if (a < 0x30) dx = 0x80;
			else if (a < 0x40) dx = -0x80;
			else if (a < 0x50) dx = 0x80;
			else return;
		}
		w16(0x0006, r16(0x0006) + dx);
		w16(0x0008, r16(0x0008) + dy);
	}
stop:
	w16(0x0006, 0);
	w16(0x0008, 0);
}
