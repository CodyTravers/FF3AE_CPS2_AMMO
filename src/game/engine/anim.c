/* Animation control (FF3 $C0:7504-$7AE9), read from the 65816 code (captures/re/c0_b1.txt) and matched against
 * Mesen2 recordings slice by slice (tools/harness/ff3_check.c). Each object has a task running anim_ctl_task once
 * a frame: it starts the animation an object's logic asked for (+03) and handles holds and releases. */
#include "anim.h"
#include "script.h"
#include "obj.h"
#include "collide.h"

/* $C0:7A1D: start the requested animation (+03): its script pointer from the object's animation table, the
 * per-animation state cleared, the request consumed. */
void anim_start(unsigned o)
{
	unsigned a = o8(o, O_ANIM_REQ);
	so8(o, O_ANIM, a);
	w16(0x0000, a);                          /* the 65816 code computes a * 3 through $0000 */
	uint32_t p = (o24(o, O_ANIM_TABLE) + a * 3u) & 0xFFFFFF;
	const uint8_t *c = cart_run(p, 3);               /* (the table in the cart: one decode, the speed pass 5) */
	so8(o, 0xc6, c ? c[0] : long8(p));
	so8(o, 0xc7, c ? c[1] : long8(p + 1));
	so8(o, 0xc8, c ? c[2] : long8(p + 2));
	/* the per-animation state cleared ($10, $05, $06, $0B, $52, $F9-$FB, $69, $66, $5C, $5D, $B0; stores, not a
	 * table's loop) */
	so8(o, 0x10, 0); so8(o, 0x05, 0); so8(o, 0x06, 0); so8(o, 0x0b, 0); so8(o, 0x52, 0);
	so8(o, 0xf9, 0); so8(o, 0xfa, 0); so8(o, 0xfb, 0); so8(o, 0x69, 0); so8(o, 0x66, 0);
	so8(o, 0x5c, 0); so8(o, 0x5d, 0); so8(o, 0xb0, 0);
	if (!(o8(o, O_FLAGS0A) & 0x30)) clr8(o + O_STATE07, 0x04);
	so8(o, O_ANIM_REQ, 0xff);
	so8(o, O_ANIM_CMD, 0);
	so16(o, 0x30, 0);
	so16(o, 0x32, 0);
	so16(o, 0x54, 0);
	so16(o, 0x56, 0);
}

/* $C0:7A78: load the object's boxes for the requested animation: the header's three words to +40/+42/+44, then
 * (unless +07 bit 3 says keep them, which it clears) the animation's box record: x offset (mirrored when facing
 * left), width and height (each kept when +09 bit 4 / 5 says so). */
#if NATIVE_WORDS && defined(__mc68000__) && !defined(ANIMBOX_C)
#define ANIMBOX_ASM 1
static void anim_boxes_c(unsigned o);
/* (the speed pass 8) In 68000 (~1,240 -> ~450 cycles a call, ~8 calls in a frame of hits): the box table (+E1) in the
 * cart within one bank, the box index (+DE plus the animation) a cart byte and the record within the table's bank;
 * the words moved byte by byte into the slot's native words (a 65816 word's low byte at the odd address); else
 * (nothing written but what the C writes again the same: +40-+46, +1E, +07 bit 3 found clear) the C.
 * ANIMBOX_TEST builds compare the two on random slots; ANIMBOX_C: the C */
void anim_boxes(unsigned o)
{
	uint8_t *s = slot_at(o);
	unsigned r;
	__asm__ volatile(
		"	moveq #0,%[r]\n"
		"	moveq #0,%%d0\n"
		"	move.b 0xe2(%[s]),%%d0\n"              /* +E3: the table's bank */
		"	cmp.w #0xc0,%%d0\n"
		"	jcs 9f\n"
		"	moveq #0,%%d1\n"
		"	move.b 0xe3(%[s]),%%d1\n"              /* +E2, +E1: its offset */
		"	lsl.w #8,%%d1\n"
		"	move.b 0xe0(%[s]),%%d1\n"
		"	cmp.w #0xfffa,%%d1\n"
		"	jhi 9f\n"
		"	and.w #0x3f,%%d0\n"
		"	add.w %%d0,%%d0\n"
		"	add.w %%d0,%%d0\n"
		"	lea %c[bb],%%a1\n"
		"	move.l (%%a1,%%d0.w),%%a1\n"
		"	add.l %%d1,%%a1\n"                      /* the header */
		"	move.b 1(%%a1),0x40(%[s])\n"
		"	move.b (%%a1),0x41(%[s])\n"
		"	move.b 3(%%a1),0x42(%[s])\n"
		"	move.b 2(%%a1),0x43(%[s])\n"
		"	move.b 5(%%a1),0x44(%[s])\n"
		"	move.b 4(%%a1),0x45(%[s])\n"
		"	clr.w 0x46(%[s])\n"
		"	clr.w 0x1e(%[s])\n"
		"	bclr #3,6(%[s])\n"                      /* +07 bit 3: keep the boxes (cleared) */
		"	jne 8f\n"
		"	moveq #0,%%d2\n"                         /* the index: +DE-+E0 plus +03, 24 bits */
		"	move.w 0xde(%[s]),%%d2\n"
		"	moveq #0,%%d3\n"
		"	move.b 2(%[s]),%%d3\n"
		"	add.l %%d3,%%d2\n"
		"	moveq #0,%%d3\n"
		"	move.b 0xe1(%[s]),%%d3\n"
		"	swap %%d2\n"
		"	add.w %%d2,%%d3\n"                      /* (the carry into the bank) */
		"	swap %%d2\n"
		"	cmp.w #0xc0,%%d3\n"
		"	jcs 9f\n"
		"	cmp.w #0xff,%%d3\n"
		"	jhi 9f\n"
		"	and.w #0x3f,%%d3\n"
		"	add.w %%d3,%%d3\n"
		"	add.w %%d3,%%d3\n"
		"	lea %c[bb],%%a2\n"
		"	move.l (%%a2,%%d3.w),%%a2\n"
		"	moveq #0,%%d4\n"
		"	move.w %%d2,%%d4\n"
		"	moveq #0,%%d0\n"
		"	move.b (%%a2,%%d4.l),%%d0\n"            /* the record */
		"	add.w %%d0,%%d0\n"
		"	move.w %%d0,%c[e86]\n"                  /* $1E86: the record * 2 */
		"	moveq #0,%%d5\n"
		"	move.w %%d0,%%d5\n"
		"	add.w %%d0,%%d5\n"
		"	add.w %%d0,%%d5\n"                      /* the record * 6 */
		"	move.l %%d1,%%d4\n"
		"	add.l %%d5,%%d4\n"
		"	cmp.l #0xfff4,%%d4\n"                   /* (offset + record * 6 + 12 <= $10000) */
		"	jhi 9f\n"
		"	lea 6(%%a1,%%d5.w),%%a1\n"
		"	move.b 1(%%a1),%%d0\n"                   /* x, mirrored when facing left */
		"	lsl.w #8,%%d0\n"
		"	move.b (%%a1),%%d0\n"
		"	btst #7,1(%[s])\n"
		"	jeq 1f\n"
		"	neg.w %%d0\n"
		"1:	move.w %%d0,0x3a(%[s])\n"
		"	btst #4,8(%[s])\n"                      /* +09 bit 4: keep +3C */
		"	jne 2f\n"
		"	move.b 3(%%a1),0x3c(%[s])\n"
		"	move.b 2(%%a1),0x3d(%[s])\n"
		"2:	btst #5,8(%[s])\n"                      /* bit 5: keep +3E */
		"	jne 8f\n"
		"	move.b 5(%%a1),0x3e(%[s])\n"
		"	move.b 4(%%a1),0x3f(%[s])\n"
		"8:	moveq #1,%[r]\n"
		"9:\n"
		: [r] "=&d"(r)
		: [s] "a"(s), [bb] "i"(bank_base), [e86] "i"(&ram[0x1e86])
		: "d0", "d1", "d2", "d3", "d4", "d5", "a1", "a2", "cc", "memory");
	if (!r) anim_boxes_c(o);
}
static void anim_boxes_c(unsigned o)
#else
void anim_boxes(unsigned o)
#endif
{
	uint32_t p = o24(o, O_BOX_TABLE);
	const uint8_t *c = cart_run(p, 6);
	so16(o, 0x40, c ? p16(c) : long16(p));
	so16(o, 0x42, c ? p16(c + 2) : long16(p + 2));
	so16(o, 0x44, c ? p16(c + 4) : long16(p + 4));
	so16(o, 0x46, 0);
	so16(o, 0x1e, 0);
	if (o8(o, O_STATE07) & 0x08) {
		clr8(o + O_STATE07, 0x08);
		return;
	}
	unsigned rec = long8((o24(o, O_BOX_INDEX) + o8(o, O_ANIM_REQ)) & 0xFFFFFF);
	w16(0x1e86, rec * 2);
	uint32_t q = (p + rec * 6u + 6u) & 0xFFFFFF;
	/* (the speed pass 7: the record in the header's bank, from the header's pointer: no second decode) */
	c = c && (p & 0xffff) + rec * 6u + 12u <= 0x10000u ? c + rec * 6u + 6u : cart_run(q, 6);
	unsigned x = c ? p16(c) : long16(q);
	so16(o, O_BOX_X, (o8(o, O_FLAGS) & 0x80) ? (0x10000u - x) & 0xFFFF : x);
	if (!(o8(o, O_BOXMASK) & 0x10)) so16(o, O_BOX_W, c ? p16(c + 2) : long16(q + 2));
	if (!(o8(o, O_BOXMASK) & 0x20)) so16(o, O_BOX_H, c ? p16(c + 4) : long16(q + 4));
}

/* $C0:7995: an object held by another (+0C bit 0) is let go: the holder (+82) starts the animation in this
 * object's +B0 and is placed at this object's position plus its offset (+7A mirrored by facing, +7C), moved
 * through the collision step $C0:A827; both objects' hold state is cleared. */
void anim_release(unsigned o)
{
	if (!(o8(o, O_HELD) & 0x01)) return;
	w8(0x0000, o8(o, 0xb0));
	unsigned h = o16(o, O_HOLDER);
	so8(h, O_ANIM_REQ, r8(0x0000));
	anim_start(h);
	clr8(h + O_FLAGS, 0x20);
	so8(h, O_ANIM_REQ, 0xff);
	so8(h, O_HELD, 0);
	so8(h, 0x80, 0);
	so8(h, 0x81, 0);
	so8(h, O_ANIM_NEXT, 0);
	so8(h, 0x50, 0);
	so8(h, O_ROOT_LEAVE, 0x3c);
	unsigned dx = o16(o, 0x7a);
	w16(0x0006, (o8(o, O_FLAGS) & 0x80) ? (0x10000u - dx) & 0xFFFF : dx);
	w16(0x0008, o16(o, 0x7c));
	so16(h, O_X, o16(o, O_X));
	so16(h, O_Y, o16(o, O_Y));
	obj_move_by(h);
	so16(h, O_X, o16(h, O_X) + r16(0x0006));
	so16(h, O_Y, o16(h, O_Y) + r16(0x0008));
	so8(o, O_HELD, 0);
	so8(o, 0x80, 0);
	so8(o, 0x81, 0);
	so8(o, 0x82, 0);
	so8(o, 0x83, 0);
	clr8(o + O_STATE07, 0x02);
}

/* $C0:7608: switch to the animation in +51 ($FF: animation $16). */
static void anim_switch(unsigned o)
{
	anim_release(o);
	so8(o, 0x50, 0);
	if (o8(o, O_ANIM_NEXT) == 0xff) {
		so8(o, O_ANIM_REQ, 0x16);
		return;
	}
	unsigned x = o;
	if (o >= 0x0700) {                       /* an enemy: remember who it was fighting */
		x = o16(o, 0x62);
		if (x < 0x0700 && !(o8(o, 0x08) & 0x08)) w16(0x0453, x);
	}
	so8(o, O_ANIM_REQ, o8(o, O_ANIM_AFTER));
	if (!(o8(o, 0xb2) & 0x10)) {             /* face away from (or toward) the object in +60 */
		x = o16(o, 0x60);
		if (r8(x) & 0x80) clr8(o + O_FLAGS, 0x80);
		else set8(o + O_FLAGS, 0x80);
	}
	if ((r8(x + 0x06) & 0x80) && !(o8(o, 0xb2) & 0x04) && o8(o, O_ANIM_AFTER) != 0x2e) {
		/* $765A: moved to the attack's point (+54 / +56 of x) */
		w16(0x0006, r16(x + 0x54) - o16(o, O_X));
		w16(0x0008, 0);
		obj_move_by(o);
		so16(o, O_X, o16(o, O_X) + r16(0x0006));
		so16(o, O_Y, o16(o, O_Y) + r16(0x0008));
		so16(o, 0x38, r16(x + 0x56));
	}
}

/* $C0:7504: one frame of an object's animation control task; returns the yield point (the 65816 address after
 * the JSL $C0:E090 it yields with). */
static uint32_t __attribute__((noinline)) anim_ctl_from_held(unsigned o);
uint32_t anim_ctl_task(uint32_t resume)
{
	(void)resume;   /* every yield returns to the loop top */
	unsigned o = task_obj();
	if (!(o8(o, O_FLAGS) & 0x01)) return 0xc07519;
	/* the common frame (not held or frozen, no animation queued): the two tests that end it, before the call that
	 * saves the registers (the tests below in the same order) */
	if (!(o8(o, O_HELD) & 0x03) && !o8(o, O_ANIM_NEXT)) {
		if (o8(o, 0x68)) return 0xc07588;
		if (o8(o, O_ANIM_REQ) == 0xff) return 0xc07597;
	}
	return anim_ctl_from_held(o);
}
static uint32_t __attribute__((noinline)) anim_ctl_from_held(unsigned o)
{
	if (o8(o, O_HELD) & 0x02) {
		if (r8(0x0480)) { held_spawn(o); w8(0x0480, 0); }
		return 0xc07530;
	}
	if (o8(o, O_ANIM_NEXT)) {
		anim_switch(o);
		so8(o, O_ANIM_NEXT, 0);
		clr8(o + O_STATE07, 0x08);
		anim_boxes(o);
		anim_start(o);
		clr8(o + O_FLAGS, 0x20);
		return 0xc07550;
	}
	if ((o8(o, O_HELD) & 0x01) && !(o8(o, O_STATE07) & 0x02)) {
		unsigned t = (o16(o, O_HOLD_TIMER) - 1) & 0xFFFF;
		so16(o, O_HOLD_TIMER, t);
		if (t & 0x8000) {                    /* the hold ran out */
			anim_release(o);
			so8(o, 0x50, 0);
			so8(o, O_ANIM_REQ, 0);
			anim_boxes(o);
			anim_start(o);
			clr8(o + O_FLAGS, 0x20);
			return 0xc0757c;
		}
	}
	if (o8(o, 0x68)) return 0xc07588;
	if (o8(o, O_ANIM_REQ) == 0xff) return 0xc07597;
	if (o8(o, O_HEIGHT) & 0x01) return 0xc075a4;
	switch (o8(o, O_ANIM_CMD)) {
	case 0:
		anim_boxes(o);
		anim_start(o);
		return 0xc075b5;
	case 1:
		anim_start(o);
		return 0xc075c3;
	case 2:
		anim_boxes(o);
		so8(o, O_ANIM_REQ, 0xff);
		so8(o, O_ANIM_CMD, 0);
		return 0xc075d7;
	case 3: {
		unsigned f = long8((o24(o, 0xd5) + 1) & 0xFFFFFF);
		if (f & 0x02) set8(o + O_FLAGS, 0x80);
		else if (f & 0x01) clr8(o + O_FLAGS, 0x80);
		anim_boxes(o);
		anim_start(o);
		so8(o, O_ANIM_REQ, 0xff);
		so8(o, O_ANIM_CMD, 0);
		return 0xc07605;
	}
	default:
		return 0xc07605;
	}
}

#if defined(ANIMBOX_TEST) && defined(ANIMBOX_ASM)
/* (a test build: anim_boxes' 68000 against its C on random slots: the slot's $100 bytes and $1E86-$1E87 after each,
 * the tables in random cart places (sometimes work RAM: the C's), the flags random; checks / misses at $FFF8F4 / 6) */
void animbox_test(void)
{
	uint32_t x = 192837465u;
	uint8_t keep[0x100], after[0x102];
	const unsigned o = 0x0800;
	for (unsigned n = 0; n < 4000; n++) {
		for (unsigned k = 0; k < 0x100; k++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; ram[o + k] = (uint8_t)x; }
		x ^= x << 13; x ^= x >> 17; x ^= x << 5;
		unsigned b1 = 0xc0 + (x & 0x3f), b2 = 0xc0 + (x >> 6 & 0x3f);
		if ((x >> 12 & 7) == 0) b1 = 0x7e;
		if ((x >> 15 & 7) == 0) b2 = 0x7e;
		if ((x >> 18 & 15) == 0) so16(o, 0xe1, 0xfff0 + (x >> 22 & 15));   /* (near a bank's end) */
		so8(o, 0xe3, b1);
		so8(o, 0xe0, b2);
		if (b1 == 0x7e) so16(o, 0xe1, 0x1000 + (f16(o, 0xe1) & 0x3ffe));   /* (work RAM: inside ram[], not the slot) */
		if ((x >> 26 & 3) == 0) so16(o, 0xde, 0xff00 | (x >> 28));         /* (the index's add carrying) */
		if (b2 == 0x7e) so16(o, 0xde, 0x1000 + (f16(o, 0xde) & 0x3fff));
		for (unsigned k = 0; k < 0x100; k++) keep[k] = ram[o + k];
		w16(0x1e86, 0x5a5a);
		anim_boxes(o);
		for (unsigned k = 0; k < 0x100; k++) after[k] = ram[o + k];
		after[0x100] = ram[0x1e86]; after[0x101] = ram[0x1e87];
		for (unsigned k = 0; k < 0x100; k++) ram[o + k] = keep[k];
		w16(0x1e86, 0x5a5a);
		anim_boxes_c(o);
		unsigned bad = after[0x100] != ram[0x1e86] || after[0x101] != ram[0x1e87];
		for (unsigned k = 0; k < 0x100; k++) bad |= after[k] != ram[o + k];
		if (bad) (*(volatile uint16_t *)0xFFF8F6)++;
#ifdef ANIMBOX_DEBUG
		if (bad) {
			for (unsigned k = 0; k < 0x100; k++) { ram[0x7000 + k] = keep[k]; ram[0x7300 + k] = ram[o + k]; }
			for (unsigned k = 0; k < 0x102; k++) ram[0x7100 + k] = after[k];
			ram[0x7400] = ram[0x1e86]; ram[0x7401] = ram[0x1e87];
			for (;;) { extern void watchdog(void); watchdog(); }
		}
#endif
		(*(volatile uint16_t *)0xFFF8F4)++;
	}
	for (unsigned k = 0; k < 0x100; k++) ram[o + k] = 0;
	w16(0x1e86, 0);
}
#endif
