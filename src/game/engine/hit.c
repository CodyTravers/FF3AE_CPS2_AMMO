/* Hit detection (FF3 $C0:C123, a fixed task): each frame every character's attack boxes against the others' hurt
 * boxes. The box array ([+BD], 8 bytes a box: x0, height0, x1, height1 from the object's x / height) holds hurt
 * boxes 0-2 (+0B bits 0-2), attack boxes 3-4 (+0B bits 3-4) and box 5 (+0B bit 5, enemies: hits anyone). A hit
 * marks the defender (+51 the hurt box, +53 the reaction, +67 / +4A the damage, +60 / +62 the attacker, +64 the
 * points); the defender's own tasks act on it. Read from the 65816 code (captures/re/items.txt), matched slice by
 * slice against Mesen2 recordings (tools/harness/ff3_check.c). */
#include "p3.h"
#include "hit.h"
#include "obj.h"

static inline int cmp_minus(unsigned a, unsigned m) { return ((a - m) & 0x8000) != 0; }

/* box k of slot s ([+BD] + 8k) placed at the slot (x + x0, height + y0, x + x1, height + y1) into scratch from
 * $0000 + at (the attacker's at $0002, a defender's at $000C), the depth (+36) after it */
/* (every s is a slot, an even address: o24 / o16 read r24(s + f) / r16(s + f) from the slot's base) */
static inline __attribute__((always_inline)) void box_at(unsigned s, unsigned k, unsigned at)
{
	uint32_t p = (o24(s, 0xbd) + k * 8) & 0xFFFFFF;
	if ((p >> 16) >= 0xc0 && (p & 0xffff) <= 0xfff8) {   /* (cart data in one bank: one pointer decode) */
		const uint8_t *q = cart_ptr(p);
		unsigned x = r16e(s + O_X), h = r16e(s + 0x38);
		w16e(at, p16(q) + x);
		w16e(at + 2, p16(q + 2) + h);
		w16e(at + 4, p16(q + 4) + x);
		w16e(at + 6, p16(q + 6) + h);
		w16e(at + 8, r16e(s + O_Y));
		return;
	}
#if NATIVE_WORDS
	if ((p >> 16) == 0x7e && !(p & 1) && (p & 0xffff) < RAM_SIZE - 8) {   /* (the 68000: a work RAM record) */
		typedef uint16_t __attribute__((may_alias)) u16a;
		const u16a *q = (const u16a *)&ram[p & 0xffff];
		unsigned x = r16e(s + O_X), h = r16e(s + 0x38);
		w16e(at, q[0] + x);
		w16e(at + 2, q[1] + h);
		w16e(at + 4, q[2] + x);
		w16e(at + 6, q[3] + h);
		w16e(at + 8, r16e(s + O_Y));
		return;
	}
#endif
	w16(at, long16(p) + r16(s + O_X));
	w16(at + 2, long16(p + 2) + r16(s + 0x38));
	w16(at + 4, long16(p + 4) + r16(s + O_X));
	w16(at + 6, long16(p + 6) + r16(s + 0x38));
	w16(at + 8, r16(s + O_Y));
}

/* $C0:C7FC: does the attacker's box ($0002-$000A) meet the defender's ($000C-$0014)? Depth within $A0 either
 * way ($140 for a wide attack: the attacker's +08 bit 0, or a defender with +08 bit 3, whose depth counts $A0
 * further) */
static int boxes_meet(unsigned o, unsigned x)
{
	int wide;
	if (r8(x + 0x08) & 0x08) {
		w16(0x0014, r16(0x0014) + 0x00a0);
		wide = 1;
	} else wide = (o8(o, 0x08) & 0x01) != 0;
	unsigned d = (r16(0x000a) + (wide ? 0x0140 : 0x00a0) - r16(0x0014)) & 0xFFFF;
	if ((d & 0x8000) || !cmp_minus(d, wide ? 0x0280 : 0x0140)) return 0;
	if (cmp_minus(r16(0x0006), r16(0x000c))) return 0;
	if (!cmp_minus(r16(0x0002), r16(0x0010))) return 0;
	if (!cmp_minus(r16(0x0008), r16(0x000e))) return 0;
	if (cmp_minus(r16(0x0004), r16(0x0012))) return 0;
	return 1;
}

/* the defender's hurt box (1-3) the attacker's box (already in $0002-$000A) meets, or 0 */
#if NATIVE_WORDS && defined(__mc68000__) && !defined(HIT_C) && !defined(HURT_C)
#define HURT_ASM 1
#ifdef HURT_TEST
static int hurt_force_c;                              /* (the test build: the C on demand) */
#define HURT_FORCE_C hurt_force_c
#else
#define HURT_FORCE_C 0
#endif
/* (the speed pass 8) The common case whole in 68000 (~1,230 -> ~700 cycles a call, ~6 calls in a frame of hits): the
 * defender's boxes in a work RAM record (an even place under RAM_SIZE - 24) and the depth test passed: the bits, the
 * wide flags and the depth, the record's pointer (+BD), the pass 7's loop and the scratch's five words, as the C below;
 * no bits: 0, nothing written (the C's); a depth test that fails, a cart record or any other case (nothing written
 * yet): -1, the C. HURT_TEST builds compare it with the C on random slots; HURT_C (or HIT_C): the C */
static inline int hurt_fast(unsigned o, unsigned x)
{
	const uint8_t *so = slot_at(o), *sx = slot_at(x);
	const uint8_t *q;
	const void *bx, *bh;
	int k;
	unsigned b, a1, a0, h1, h0;
	__asm__ volatile(
		"	moveq #7,%[b]\n"
		"	and.b 0x0a(%[sx]),%[b]\n"                  /* the bits: x's +0B */
		"	jeq 7f\n"
		"	move.w %c[r0a],%[a1]\n"                     /* the depth: $000A less x's +36 */
		"	sub.w 0x36(%[sx]),%[a1]\n"
		"	btst #3,9(%[sx])\n"                         /* x's +08 bit 3: wide, its depth $A0 further */
		"	jeq 1f\n"
		"	add.w #0xa0,%[a1]\n"
		"	jra 2f\n"
		"1:	btst #0,9(%[so])\n"                         /* the attacker's +08 bit 0: wide */
		"	jeq 3f\n"
		"	add.w #0x140,%[a1]\n"
		"2:	tst.w %[a1]\n"
		"	jmi 9f\n"
		"	cmp.w #0x280,%[a1]\n"
		"	jcc 9f\n"
		"	jra 4f\n"
		"3:	add.w #0xa0,%[a1]\n"
		"	tst.w %[a1]\n"
		"	jmi 9f\n"
		"	cmp.w #0x140,%[a1]\n"
		"	jcc 9f\n"
		"4:	cmp.b #0x7e,0xbe(%[sx])\n"                  /* the record (+BD-+BF): bank $7E */
		"	jne 9f\n"
		"	moveq #0,%[a1]\n"
		"	move.b 0xbf(%[sx]),%[a1]\n"
		"	lsl.w #8,%[a1]\n"
		"	move.b 0xbc(%[sx]),%[a1]\n"
		"	btst #0,%[a1]\n"
		"	jne 9f\n"
		"	cmp.w %[lim],%[a1]\n"
		"	jcc 9f\n"
		"	lea %c[ram],%[q]\n"
		"	add.l %[a1],%[q]\n"
		"	move.w 0x34(%[sx]),%[bx]\n"
		"	move.w 0x38(%[sx]),%[bh]\n"
		"	move.w %c[r06],%[a1]\n"                     /* the attacker's box less x's point */
		"	sub.w %[bx],%[a1]\n"
		"	move.w %c[r02],%[a0]\n"
		"	sub.w %[bx],%[a0]\n"
		"	move.w %c[r08],%[h1]\n"
		"	sub.w %[bh],%[h1]\n"
		"	move.w %c[r04],%[h0]\n"
		"	sub.w %[bh],%[h0]\n"
		"	moveq #0,%[k]\n"
		"10:	btst #0,%[b]\n"
		"	jeq 15f\n"
		"	cmp.w (%[q]),%[a1]\n"                       /* !cmp_minus(ax1, x0) */
		"	jmi 14f\n"
		"	cmp.w 4(%[q]),%[a0]\n"                      /* cmp_minus(ax0, x1) */
		"	jpl 14f\n"
		"	cmp.w 2(%[q]),%[h1]\n"                      /* cmp_minus(ah1, h0) */
		"	jpl 14f\n"
		"	cmp.w 6(%[q]),%[h0]\n"                      /* !cmp_minus(ah0, h1) */
		"	jmi 14f\n"
		"	addq.w #1,%[k]\n"                           /* (the box met: 1-3) */
		"	jra 19f\n"
		"14:	cmp.b #1,%[b]\n"
		"	jne 15f\n"
		"	moveq #0,%[k]\n"                            /* (none met) */
		"	jra 19f\n"
		"15:	lsr.b #1,%[b]\n"
		"	addq.w #1,%[k]\n"
		"	addq.l #8,%[q]\n"
		"	jra 10b\n"
		"19:	move.w (%[q]),%[a1]\n"                      /* the scratch: the last box tried, x's depth */
		"	add.w %[bx],%[a1]\n"
		"	move.w %[a1],%c[r0c]\n"
		"	move.w 2(%[q]),%[a1]\n"
		"	add.w %[bh],%[a1]\n"
		"	move.w %[a1],%c[r0e]\n"
		"	move.w 4(%[q]),%[a1]\n"
		"	add.w %[bx],%[a1]\n"
		"	move.w %[a1],%c[r10]\n"
		"	move.w 6(%[q]),%[a1]\n"
		"	add.w %[bh],%[a1]\n"
		"	move.w %[a1],%c[r12]\n"
		"	move.w 0x36(%[sx]),%[a1]\n"
		"	btst #3,9(%[sx])\n"
		"	jeq 20f\n"
		"	add.w #0xa0,%[a1]\n"
		"20:	move.w %[a1],%c[r14]\n"
		"	jra 8f\n"
		"7:	moveq #0,%[k]\n"
		"	jra 8f\n"
		"9:	moveq #-1,%[k]\n"
		"8:\n"
		: [k] "=&d"(k), [b] "=&d"(b), [a1] "=&d"(a1), [a0] "=&d"(a0), [h1] "=&d"(h1), [h0] "=&d"(h0),
		  [q] "=&a"(q), [bx] "=&a"(bx), [bh] "=&a"(bh)
		: [so] "a"(so), [sx] "a"(sx), [lim] "i"(RAM_SIZE - 24), [ram] "i"(ram),
		  [r02] "i"(&ram[2]), [r04] "i"(&ram[4]), [r06] "i"(&ram[6]), [r08] "i"(&ram[8]), [r0a] "i"(&ram[0x0a]),
		  [r0c] "i"(&ram[0x0c]), [r0e] "i"(&ram[0x0e]), [r10] "i"(&ram[0x10]), [r12] "i"(&ram[0x12]),
		  [r14] "i"(&ram[0x14])
		: "cc", "memory");
	return k;
}
#endif
#ifdef HURT_ASM
static unsigned __attribute__((noinline)) hurt_box_c(unsigned o, unsigned x);
static unsigned hurt_box(unsigned o, unsigned x)   /* (the C a call of its own: its registers saved there only) */
{
	if (!HURT_FORCE_C) {
		int k = hurt_fast(o, x);
		if (k >= 0) return (unsigned)k;
	}
	return hurt_box_c(o, x);
}
static unsigned __attribute__((noinline)) hurt_box_c(unsigned o, unsigned x)
#else
static unsigned hurt_box(unsigned o, unsigned x)
#endif
{
	unsigned bits = o16(x, 0x0b) & 7;
	if (!bits) return 0;
	/* boxes_meet's first test, the depth, is the same for each of x's boxes (the attacker's depth at $000A, x's +36,
	 * $A0 more for a wide defender): when it fails, every box fails, and the scratch is left as the last box
	 * tried leaves it (each box_at rewrites $000C-$0015; the wide defender's $A0 added after it) */
	int xw = (o8(x, 0x08) & 0x08) != 0;
	int wide = xw || (o8(o, 0x08) & 0x01);
	unsigned d = (r16(0x000a) + (wide ? 0x0140 : 0x00a0) - o16(x, O_Y) - (xw ? 0x00a0 : 0)) & 0xFFFF;
	if ((d & 0x8000) || !cmp_minus(d, wide ? 0x0280 : 0x0140)) {
		box_at(x, bits & 4 ? 2 : bits & 2 ? 1 : 0, 0x000c);
		if (xw) w16(0x0014, r16(0x0014) + 0x00a0);
		return 0;
	}
	/* (the speed pass 2: the depth passes for every box, so each box is only its rectangle against the attacker's,
	 * in registers; the scratch gets the last box tried, as box_at and boxes_meet leave it. Records in work RAM or in
	 * one cart bank, as box_at reads them; others by the loop below) */
	uint32_t p = o24(x, 0xbd) & 0xFFFFFF;
	unsigned po = p & 0xffff, bank = p >> 16;
	const uint8_t *qc = 0;
	int qr = bank == 0x7e && !(po & 1) && po < RAM_SIZE - 8 - 16;
	if (bank >= 0xc0 && po <= 0xfff8 - 16) qc = cart_ptr(p);
#if NATIVE_WORDS && defined(__mc68000__) && !defined(HIT_C)
	if (qr && !HURT_FORCE_C) {
		/* (the speed pass 7) A record in work RAM (the players' and the enemies' boxes) in 68000: each test
		 * cmp_minus(a, r + b) is the 16-bit N of (a - b) - r, so the attacker's box less the defender's point is
		 * compared with the record's words as they are, in memory; the scratch gets the last box tried, as the C's */
		const uint16_t *q = (const uint16_t *)&ram[po];
		unsigned bx = r16e(x + O_X), bh = r16e(x + 0x38), k, b = bits;
		unsigned a1 = (r16e(0x0006) - bx) & 0xffff, a0 = (r16e(0x0002) - bx) & 0xffff;
		unsigned h1 = (r16e(0x0008) - bh) & 0xffff, h0 = (r16e(0x0004) - bh) & 0xffff;
		__asm__ volatile(
			"	moveq #0,%[k]\n"
			"1:	btst #0,%[b]\n"
			"	beq.s 5f\n"
			"	cmp.w (%[q]),%[a1]\n"                 /* !cmp_minus(ax1, x0) */
			"	bmi.s 4f\n"
			"	cmp.w 4(%[q]),%[a0]\n"                /* cmp_minus(ax0, x1) */
			"	bpl.s 4f\n"
			"	cmp.w 2(%[q]),%[h1]\n"                /* cmp_minus(ah1, h0) */
			"	bpl.s 4f\n"
			"	cmp.w 6(%[q]),%[h0]\n"                /* !cmp_minus(ah0, h1) */
			"	bmi.s 4f\n"
			"	addq.w #1,%[k]\n"                     /* (the box met: 1-3) */
			"	bra.s 9f\n"
			"4:	cmp.b #1,%[b]\n"
			"	bne.s 5f\n"
			"	moveq #0,%[k]\n"                      /* (none met) */
			"	bra.s 9f\n"
			"5:	lsr.b #1,%[b]\n"
			"	addq.w #1,%[k]\n"
			"	addq.l #8,%[q]\n"
			"	bra.s 1b\n"
			"9:\n"
			: [k] "=&d"(k), [b] "+d"(b), [q] "+a"(q)
			: [a1] "d"(a1), [a0] "d"(a0), [h1] "d"(h1), [h0] "d"(h0)
			: "cc", "memory");
		w16e(0x000c, q[0] + bx); w16e(0x000e, q[1] + bh); w16e(0x0010, q[2] + bx); w16e(0x0012, q[3] + bh);
		w16e(0x0014, r16e(x + O_Y) + (xw ? 0x00a0 : 0));
		return k & 0xffff;
	}
#endif
	if (qc || qr) {
		unsigned bx = r16e(x + O_X), bh = r16e(x + 0x38);
		unsigned ax0 = r16e(0x0002), ah0 = r16e(0x0004), ax1 = r16e(0x0006), ah1 = r16e(0x0008);
		unsigned x0 = 0, h0 = 0, x1 = 0, h1 = 0, k = 0;
		for (unsigned b = bits; b; b >>= 1, k++) {
			if (!(b & 1)) continue;
			if (qc) {
				const uint8_t *q = qc + 8 * k;
				x0 = p16(q) + bx; h0 = p16(q + 2) + bh; x1 = p16(q + 4) + bx; h1 = p16(q + 6) + bh;
			} else {
				unsigned q = po + 8 * k;
				x0 = r16e(q) + bx; h0 = r16e(q + 2) + bh; x1 = r16e(q + 4) + bx; h1 = r16e(q + 6) + bh;
			}
			if (!cmp_minus(ax1, x0) && cmp_minus(ax0, x1) && cmp_minus(ah1, h0) && !cmp_minus(ah0, h1)) {
				k++;                                    /* (the box met: 1-3) */
				break;
			}
			if (b == 1) { k = 0; break; }              /* (none met) */
		}
		w16e(0x000c, x0); w16e(0x000e, h0); w16e(0x0010, x1); w16e(0x0012, h1);
		w16e(0x0014, r16e(x + O_Y) + (xw ? 0x00a0 : 0));
		return k;
	}
	for (unsigned k = 0; k < 3; k++) {
		if (!(o16(x, 0x0b) & (1u << k))) continue;
		box_at(x, k, 0x000c);
		if (boxes_meet(o, x)) return k + 1;
	}
	return 0;
}

/* the checks both kinds of hit share: x there, not scripted, not hit already, on the attacker's side (+4B
 * against x's +04), not frozen */
static inline int can_be_hit(unsigned o, unsigned x)
{
	if (!(o8(x, 0) & 0x01) || (o8(x, 0) & 0x08) || (o8(x, 0x20) | o8(x, 0x21))) return 0;
	if (!(o8(o, 0x4b) & o8(x, 0x04))) return 0;
	if (o8(x, 0x51)) return 0;
	return 1;
}

/* $C0:C281: o's attack boxes 3 and 4 against x (the tests that reject most pairs inline, the boxes a call) */
static void __attribute__((noinline)) attack_boxes(unsigned o, unsigned x, unsigned *att);
static inline __attribute__((always_inline)) void attack(unsigned o, unsigned x, unsigned *att)
{
	if (!can_be_hit(o, x) || (o8(x, O_HELD) & 0x02)) return;
	if (!(o8(x, 0x0b) & 0x07)) { so8(x, 0x51, 0); return; }
	attack_boxes(o, x, att);
}
/* *att: the attacker's box in $0002-$000B (slot | box; 0: not known; hit_task's, no static: the work RAM is full):
 * within one slice of the task nothing but box_at writes there, and the fields box_at reads (+BD, +34, +36, +38) do
 * not change, so the same box is not placed again (the speed pass 2: an attacker against each defender) */
static void __attribute__((noinline)) attack_boxes(unsigned o, unsigned x, unsigned *att)
{
	unsigned k = 0;
	if (o8(o, 0x0b) & 0x08) {
		if (*att != (o | 3)) { box_at(o, 3, 0x0002); *att = o | 3; }
		k = hurt_box(o, x);
	}
	if (!k && (o8(o, 0x0b) & 0x10)) {
		if (*att != (o | 4)) { box_at(o, 4, 0x0002); *att = o | 4; }
		k = hurt_box(o, x);
	}
	if (!k) { so8(x, 0x51, 0); return; }
	so8(x, 0x51, k);
	so8(x, 0x53, o8(o, 0x52));
	w8(x + 0x67, o8(o, 0x4a));
	w8(x + 0x4a, o8(o, 0x4a));
	w16(x + 0x60, o);
	w16(x + 0x62, o);
	w16(x + 0x64, o16(o, 0x5c));
}

/* $C0:C521: o's box 5 (a thrown or falling enemy) against x: reaction $2E, damage $0A, the thrower (+62) */
static void slam(unsigned o, unsigned x, unsigned *att)
{
	if (!can_be_hit(o, x)) return;
	if (!(r8(x + 0x0b) & 0x07)) return;
	box_at(o, 5, 0x0002);
	*att = 0;
	unsigned k = hurt_box(o, x);
	if (!k) { w8(x + 0x51, 0); return; }
	w8(x + 0x51, k);
	w8(x + 0x53, 0x2e);
	w8(x + 0x67, 0x0a);
	w8(x + 0x4a, 0);
	w16(x + 0x60, o16(o, 0x62));
	w16(x + 0x62, o16(o, 0x62));
	w16(x + 0x64, o16(o, 0x5c));
}

/* $C0:C694: small object s (a thrown weapon: its box +24 / +26 around x / height) against x's hurt boxes; a hit
 * gives x +51 = 3-5 (the box), the reaction +21, the damage +23, the thrower +28, the points +2C, and takes x's
 * side out of s's sides (+22) */
static void small_hit(unsigned s, unsigned x, unsigned *att)
{
	if (!(r8(x) & 0x01) || (r8(x + 0x20) | r8(x + 0x21))) return;
	if (!(o8(s, 0x22) & r8(x + 0x04))) return;
	if (r8(x + 0x51)) return;
	if (!(r8(x + 0x0b) & 0x07)) return;
	*att = 0;
	w16(0x0002, o16(s, 0x06) - o16(s, 0x24));
	w16(0x0004, o16(s, 0x0a) + o16(s, 0x26) - 0x0400);
	w16(0x0006, o16(s, 0x06) + o16(s, 0x24));
	w16(0x0008, o16(s, 0x0a) - o16(s, 0x26) - 0x0400);
	w16(0x000a, o16(s, 0x08));
	unsigned n = 0;
	for (unsigned k = 0; k < 3 && !n; k++) {
		if (!(r16(x + 0x0b) & (1u << k))) continue;
		box_at(x, k, 0x000c);
		if (boxes_meet(s, x)) n = k + 3;
	}
	if (!n) return;
	w8(x + 0x51, n);
	w8(x + 0x53, o8(s, 0x21));
	so8(s, 0x22, o8(s, 0x22) & ~r8(x + 0x04));
	w8(x + 0x67, o8(s, 0x23));
	w8(x + 0x4a, 0);
	w16(x + 0x60, o16(s, 0x28));
	w16(x + 0x62, o16(s, 0x28));
	w16(x + 0x64, o16(s, 0x2c));
}

static int can_attack(unsigned o)
{
	return (o8(o, O_FLAGS) & 0x01) && !o8(o, 0x51) && !(o8(o, O_HELD) & 0x02);
}

/* $C0:C123: one slice of the hit detection task */
uint32_t hit_task(uint32_t resume)
{
	(void)resume;
	if ((r8(0x046f) & 0x01) && !r8(0x0405)) return 0xc0c135;
	unsigned att = 0;                                         /* (the scratch as other code left it) */
	for (unsigned p = 0x0500; p <= 0x0600; p += 0x100) {      /* the players */
		if (!can_attack(p) || (o8(p, O_FLAGS) & 0x08)) continue;
		if (!r8(0x1f5a)) {
			if (!(o8(p, 0x0b) & 0x18)) continue;
			unsigned q = (p == 0x0500) ? 0x0600 : 0x0500;   /* the other player */
			if (!(r8(q) & 0x08)) attack(p, q, &att);
			if (p3_on() && !(r8(P3) & 0x08)) attack(p, P3, &att);   /* (arcade: P3) */
		}
		for (unsigned x = 0x0700; x <= 0x0a00; x += 0x100) attack(p, x, &att);
	}
	int p3 = p3_on();
	if (p3 && can_attack(P3) && !(o8(P3, O_FLAGS) & 0x08)) {  /* P3 (arcade): as the players */
		if (!r8(0x1f5a) && (o8(P3, 0x0b) & 0x18)) {
			if (!(r8(0x0500) & 0x08)) attack(P3, 0x0500, &att);
			if (!(r8(0x0600) & 0x08)) attack(P3, 0x0600, &att);
		}
		for (unsigned x = 0x0700; x <= 0x0a00; x += 0x100) attack(P3, x, &att);
	}
	for (unsigned e = 0x0700; e <= 0x0a00; e += 0x100) {     /* the enemies */
		if (!can_attack(e)) continue;
		if (o8(e, 0x0b) & 0x18) { attack(e, 0x0500, &att); attack(e, 0x0600, &att); if (p3) attack(e, P3, &att); }
		if (o8(e, 0x0b) & 0x20) {
			if (!r8(0x1f5a)) { slam(e, 0x0500, &att); slam(e, 0x0600, &att); if (p3) slam(e, P3, &att); }
			for (unsigned x = 0x0700; x <= 0x0a00; x += 0x100) slam(e, x, &att);
		}
	}
	for (unsigned s = 0x0b00; s != 0x0c80; s += 0x30) {     /* the small objects (thrown weapons) */
		if (!r8(s) || !(r8(s + 0x20) & 0x01)) continue;
		if (!r8(0x1f5a)) { small_hit(s, 0x0500, &att); small_hit(s, 0x0600, &att); if (p3) small_hit(s, P3, &att); }
		for (unsigned x = 0x0700; x <= 0x0a00; x += 0x100) small_hit(s, x, &att);
	}
	return 0xc0c27e;
}

#if defined(HURT_TEST) && defined(HURT_ASM)
/* (a test build: hurt_box's 68000 against the C (HURT_FORCE_C: the C's loop too) on random slots: the attacker's
 * box in $0002-$000B random, the defender's bits, flags, depth and record (work RAM at random even places, sometimes
 * odd, high or in the cart: the C's), the attacker's +08 random; the result and $0000-$0017 after each; checks /
 * misses at $FFF8F4 / $FFF8F6) */
void hurt_test(void)
{
	uint32_t x = 27182818u;
	const unsigned o = 0x0700, d = 0x0800;
	uint8_t sc[0x18], sa[0x18];
	for (unsigned n = 0; n < 5000; n++) {
		for (unsigned k = 0; k < 0x100; k++) {
			x ^= x << 13; x ^= x >> 17; x ^= x << 5;
			ram[o + k] = (uint8_t)x; ram[d + k] = (uint8_t)(x >> 8);
		}
		for (unsigned k = 0; k < 0x18; k++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; ram[k] = (uint8_t)x; }
		x ^= x << 13; x ^= x >> 17; x ^= x << 5;
		if (x & 1) so16(d, 0x36, (r16(0x000a) + (x >> 1 & 0x1ff) - 0x100) & 0xffff);   /* (the depth near: passes) */
		unsigned po = 0x1000 + (x >> 10 & 0x3ffe);
		if ((x >> 24 & 7) == 0) po |= 1;
		if ((x >> 27 & 7) == 0) po = 0x7ff0;
		so16(d, 0xbd, po);
		so8(d, 0xbf, (x >> 30) ? 0x7e : 0xc3);
		if ((x >> 8 & 3) == 0) {                          /* (the attacker's box over one of the defender's) */
			unsigned b = x >> 12 & 3, bx = r16(d + 0x34), bh = r16(d + 0x38);
			unsigned q = po & 0xfffe;
			if (b < 3 && q < 0x7fe0) {
				w16(0x0002, r16(q + 8 * b) + bx); w16(0x0006, r16(q + 8 * b + 4) + bx);
				w16(0x0004, r16(q + 8 * b + 2) + bh); w16(0x0008, r16(q + 8 * b + 6) + bh);
			}
		}
		for (unsigned k = 0; k < 0x18; k++) sc[k] = ram[k];
		hurt_force_c = 0;
		unsigned ka = hurt_box(o, d);
		for (unsigned k = 0; k < 0x18; k++) { sa[k] = ram[k]; ram[k] = sc[k]; }
		hurt_force_c = 1;
		unsigned kc = hurt_box(o, d);
		unsigned bad = ka != kc;
		for (unsigned k = 0; k < 0x18; k++) bad |= sa[k] != ram[k];
		if (bad) (*(volatile uint16_t *)0xFFF8F6)++;
		(*(volatile uint16_t *)0xFFF8F4)++;
	}
	hurt_force_c = 0;
	for (unsigned k = 0; k < 0x100; k++) ram[o + k] = ram[d + k] = 0;
}
#endif
