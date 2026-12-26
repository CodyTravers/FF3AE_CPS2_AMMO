/* The animation script interpreter (FF3 $C0:7AEA, opcode table $C0:7B39) and its frame op: each object's script
 * task. Read from the 65816 code (captures/re/anim.txt, c0_b1.txt), matched slice by slice against Mesen2
 * recordings (tools/harness/ff3_check.c). Opcodes not ported yet stop the slice with not_ported(their address). */
#include "script.h"
#ifdef FF3_TRACE_FRAMES
void trace_frame(unsigned set, unsigned frame);
#endif
#include "obj.h"
#include "p3.h"
#include "step.h"
#include "anim.h"
#include "collide.h"
#include "sys.h"
#include "small.h"
#include "chr.h"
#include "spawn.h"
#include "stage.h"

static inline int cmp_minus(unsigned a, unsigned m) { return ((a - m) & 0x8000) != 0; }
static inline int cmp_minus8(unsigned a, unsigned m) { return ((a - m) & 0x80) != 0; }

/* the script byte at +C6 + i */
static inline unsigned sb(unsigned o, unsigned i) { return long8((o24(o, O_SCRIPT) + i) & 0xFFFFFF); }

/* $C0:747F: a sprite VRAM slot for graphics id $0002 of size $0004 in the 8-entry table $0E27 (id, size):
 * the id's own entry if it has one, else the first gap big enough. Out: $0000 the slot (x16 tiles) or $FF,
 * $0001 = 1. */
void vram_slot(void)
{
	unsigned id = r8(0x0002), size = r8(0x0004);
	unsigned x = 0, y = 0;
	for (;;) {
		unsigned a = r8(0x0e27 + x);
		if (!a) {
			x += 2;
			if (cmp_minus(x, 0x0010)) continue;
			w16(0x0000, y);
			if (!cmp_minus8((x - r8(0x0000)) & 0xFF, size)) goto take;
			goto fail;
		}
		if (a == id) {
			w16(0x0000, y);
			if (x == r16(0x0000)) goto found;
			goto drop;
		}
		w16(0x0000, y);
		if (!cmp_minus8((x - r8(0x0000)) & 0xFF, size)) {
			for (;;) {                         /* a gap here: drop the id's entry further on, if any */
				x += 2;
				if (!cmp_minus(x, 0x0010)) goto take;
				if (r8(0x0e27 + x) == id) goto drop;
			}
		}
		x = (x + r8(0x0e28 + x)) & 0xFF;
		if (!cmp_minus8(x, 0x10)) goto fail;
		y = x;
	}
drop:
	w8(0x0e27 + x, 0);
	w8(0x0e28 + x, 0);
take:
	w8(0x0e27 + y, id);
	w8(0x0e28 + y, size);
found:
	w8(0x0000, y << 4);
	w8(0x0001, 1);
	return;
fail:
	w8(0x0000, 0xff);
}

/* $C0:7DB7: the graphics set (1-based) from the set table $C1:0000 (6 bytes: +3 the sprite graphics base) */
static void gfx_set(unsigned o, unsigned set)
{
	unsigned x = ((set - 1) * 2) & 0xFFFF;
	w16(0x0000, x);
	x = (x * 3) & 0xFFFF;
	const uint8_t *c = cart_run(0xc10003 + x, 3);      /* (one decode: the speed pass 7) */
	so16(o, 0xea, c ? p16(c) : cart16(0xc10003 + x));
	so8(o, 0xec, c ? c[2] : cart8(0xc10005 + x));
}

/* $C0:7DD6: frame n's record pointers in the set ([+EA] + n * 6 + 3): $0000-$0002 the chunk / piece list,
 * $0004-$0006 the box list */
static void frame_ptrs(unsigned o, unsigned n)
{
	unsigned y = (n * 2) & 0xFFFF;
	w16(0x0000, y);
	y = (y * 3 + 3) & 0xFFFF;
	uint32_t p = o24(o, 0xea) + y;
	const uint8_t *c = cart_run(p & 0xFFFFFF, 6);       /* (the set table: cart data, one decode) */
	if (c) {
		w8(0x0000, c[0]); w8(0x0001, c[1]); w8(0x0002, c[2]);
		w8(0x0004, c[3]); w8(0x0005, c[4]); w8(0x0006, c[5]);
		return;
	}
	w8(0x0000, long8(p)); w8(0x0001, long8(p + 1)); w8(0x0002, long8(p + 2));
	w8(0x0004, long8(p + 3)); w8(0x0005, long8(p + 4)); w8(0x0006, long8(p + 5));
}

/* $C0:7E0F: the frame's chunk list (from [+F6] + y: tile count, 24-bit offset from the graphics base +EA,
 * VRAM tile; $FF ends) into the sprite DMA queue $0FC6 (7 bytes: size, source, VRAM word address; $0FC0 the
 * queue's end, $0FC2 the bytes queued), a chunk that crosses a bank split in two. Returns y at the $FF. */
#if FF3_SNES_VIDEO
static unsigned dma_chunks(unsigned o, unsigned y)
{
	const uint8_t *p = cart_ptr(o24(o, 0xf6));   /* the frame's chunk list (cart data) */
	unsigned g0 = o8(o, 0xea), g1 = o8(o, 0xeb), g2 = o8(o, 0xec), base = o16(o, 0x22) + r16(0x0004);
	for (;;) {
		unsigned b = p[y];
		if (b == 0xff) return y;
		y++;
		unsigned size = (b * 32) & 0xFFFF;
		unsigned x = r16(0x0fc0);
		w16(0x0fc6 + x, size);
		w16(0x0fc2, r16(0x0fc2) + size);
		unsigned s0 = p[y] + g0;
		w8(0x0fc8 + x, s0);
		y++;
		unsigned s1 = p[y] + g1 + (s0 >> 8);
		w8(0x0fc9 + x, s1);
		y++;
		unsigned s2 = p[y] + g2 + (s1 >> 8);
		w8(0x0fca + x, s2);
		y++;
		unsigned v = p[y] + base;
		y++;
		w16(0x0fcb + x, ((v << 4) + 0x6000) & 0xFFFF);
		x += 7;
		w16(0x0fc0, x);
		unsigned a = r16(0x0fbf + x);
		w16(0x0000, a);
		if (a + r16(0x0fc1 + x) > 0xFFFF) {        /* crosses a bank: split, then back to the list */
			unsigned t = (0x10000u - r16(0x0fc1 + x)) & 0xFFFF;
			w16(0x0fbf + x, t);
			w16(0x0002, t);
			w16(0x0fcb + x, (t >> 1) + r16(0x0fc4 + x));
			w16(0x0fc6 + x, r16(0x0000) - r16(0x0002));
			w8(0x0fca + x, r8(0x0fc3 + x) + 1);
			w8(0x0fc8 + x, 0);
			w8(0x0fc9 + x, 0);
			x += 7;
			w16(0x0fc0, x);
		}
	}
}
#endif

/* a 16-bit write through the bank the 65816 code set as DBR (+BF) */
static void wb16(unsigned bank, unsigned a, unsigned v)
{
	if (bank != 0x7e && !((bank & 0x40) == 0 && a < 0x2000)) not_ported(0xc07ef0);
	w16(a, v);
}

#ifdef FBOX_TEST
static int fbox_force_c;                              /* (the test build: the C path on demand) */
#define FBOX_FORCE_C fbox_force_c
#else
#define FBOX_FORCE_C 0
#endif
/* $C0:7EBA: the frame's boxes ([+D2]: box number, then x0, y0, x1, y1 from the object's point (+30, +32);
 * bit 7 ends) into the object's box array ([+BD], 8 bytes a box), mirrored when the object faces left (flags +00
 * EOR +05 bit 7); +0B gets a bit per box present. */
static void frame_boxes(unsigned o)
{
	const uint8_t *p = cart_ptr(o24(o, 0xd2));   /* the frame's box list (cart data) */
	unsigned y = 0, bank = o8(o, 0xbf);
	unsigned px = o16(o, 0x30), py = o16(o, 0x32);
	w8(0x0001, 0);
	w16(0x0002, o16(o, 0xbd));
	int mirror = (o8(o, O_FLAGS) ^ o8(o, O_HEIGHT)) & 0x80;
	unsigned base = o16(o, 0xbd);
	if (bank == 0x7e && base >= 0x1000 && base <= 0xf000) {
		/* (the speed pass 7: the array in work RAM (DBR $7E, always; the players' at $6100 / $6140, P3's $1B80, the
		 * enemies' from $C0:73E9): wb16's test once, the box's bit table by one decode, $0000 and +0B written once
		 * after the loop with what its last box leaves: the boxes' writes (base + b * 8, b < $80) reach neither
		 * them, $0002 nor a slot) */
		const uint8_t *bits = cart_ptr(0xc07f7b);
		unsigned m = o8(o, 0x0b), b, last = 0x100;
#if NATIVE_WORDS && defined(__mc68000__) && !defined(FBOX_C)
		/* (the speed pass 8) the loop in 68000 (an even array wholly in the work RAM; ~1,250 -> ~600 cycles a call):
		 * each box's four words read byte by byte (a record is 9 bytes: odd places), the high byte through the stack
		 * (pair16's), summed in registers and stored as native words; the last box and +0B's bits as the C's.
		 * FBOX_TEST builds compare it with the C below on random boxes; FBOX_C: the C */
		if (!(base & 1) && base + 0x400 <= RAM_SIZE && !FBOX_FORCE_C) {
			const uint8_t *q = p;
			unsigned px16 = px & 0xffff, py16 = py & 0xffff, lb = last, mm = m, w0, w1;
			__asm__ volatile(
				"	tst.w %[mi]\n"
				"	jne 5f\n"
				"1:	moveq #0,%[w0]\n"
				"	move.b (%[q])+,%[w0]\n"
				"	jmi 9f\n"
				"	move.w %[w0],%[lb]\n"
				"	or.b (%[bits],%[w0].w),%[mm]\n"
				"	lsl.w #3,%[w0]\n"
				"	add.w %[base],%[w0]\n"
				"	lea (%[ram],%[w0].l),%%a3\n"
				"	move.b 1(%[q]),-(%%sp)\n"             /* x0 + px */
				"	move.w (%%sp)+,%[w1]\n"
				"	move.b (%[q]),%[w1]\n"
				"	add.w %[px],%[w1]\n"
				"	move.w %[w1],(%%a3)+\n"
				"	move.b 3(%[q]),-(%%sp)\n"             /* py - y0 */
				"	move.w (%%sp)+,%[w1]\n"
				"	move.b 2(%[q]),%[w1]\n"
				"	move.w %[py],%[w0]\n"
				"	sub.w %[w1],%[w0]\n"
				"	move.w %[w0],(%%a3)+\n"
				"	move.b 5(%[q]),-(%%sp)\n"             /* x1 + px */
				"	move.w (%%sp)+,%[w1]\n"
				"	move.b 4(%[q]),%[w1]\n"
				"	add.w %[px],%[w1]\n"
				"	move.w %[w1],(%%a3)+\n"
				"	move.b 7(%[q]),-(%%sp)\n"             /* py - y1 */
				"	move.w (%%sp)+,%[w1]\n"
				"	move.b 6(%[q]),%[w1]\n"
				"	move.w %[py],%[w0]\n"
				"	sub.w %[w1],%[w0]\n"
				"	move.w %[w0],(%%a3)\n"
				"	addq.l #8,%[q]\n"
				"	jra 1b\n"
				/* mirrored: +4 = -(px + x0), +0 = -(px + x1) */
				"5:	moveq #0,%[w0]\n"
				"	move.b (%[q])+,%[w0]\n"
				"	jmi 9f\n"
				"	move.w %[w0],%[lb]\n"
				"	or.b (%[bits],%[w0].w),%[mm]\n"
				"	lsl.w #3,%[w0]\n"
				"	add.w %[base],%[w0]\n"
				"	lea (%[ram],%[w0].l),%%a3\n"
				"	move.b 1(%[q]),-(%%sp)\n"
				"	move.w (%%sp)+,%[w1]\n"
				"	move.b (%[q]),%[w1]\n"
				"	add.w %[px],%[w1]\n"
				"	neg.w %[w1]\n"
				"	move.w %[w1],4(%%a3)\n"
				"	move.b 3(%[q]),-(%%sp)\n"
				"	move.w (%%sp)+,%[w1]\n"
				"	move.b 2(%[q]),%[w1]\n"
				"	move.w %[py],%[w0]\n"
				"	sub.w %[w1],%[w0]\n"
				"	move.w %[w0],2(%%a3)\n"
				"	move.b 5(%[q]),-(%%sp)\n"
				"	move.w (%%sp)+,%[w1]\n"
				"	move.b 4(%[q]),%[w1]\n"
				"	add.w %[px],%[w1]\n"
				"	neg.w %[w1]\n"
				"	move.w %[w1],(%%a3)\n"
				"	move.b 7(%[q]),-(%%sp)\n"
				"	move.w (%%sp)+,%[w1]\n"
				"	move.b 6(%[q]),%[w1]\n"
				"	move.w %[py],%[w0]\n"
				"	sub.w %[w1],%[w0]\n"
				"	move.w %[w0],6(%%a3)\n"
				"	addq.l #8,%[q]\n"
				"	jra 5b\n"
				"9:\n"
				: [q] "+a"(q), [lb] "+d"(lb), [mm] "+d"(mm), [w0] "=&d"(w0), [w1] "=&d"(w1)
				: [mi] "dm"((unsigned)mirror), [bits] "a"(bits), [base] "dm"(base), [ram] "a"(ram), [px] "d"(px16),
				  [py] "d"(py16)
				: "a3", "cc", "memory");
			if (lb != 0x100) { w8(0x0000, lb); so8(o, 0x0b, mm & 0xff); }
			return;
		}
#endif
		while (!((b = p[y]) & 0x80)) {
			unsigned x = (b * 8 + base) & 0xFFFF, x0 = p16(p + y + 1), y0 = p16(p + y + 3), x1 = p16(p + y + 5),
				y1 = p16(p + y + 7);
			y += 9;
			if (!mirror) {
				w16(x, x0 + px); w16(x + 2, py - y0); w16(x + 4, x1 + px); w16(x + 6, py - y1);
			} else {
				w16(x + 4, 0x10000u - ((px + x0) & 0xFFFF)); w16(x + 2, py - y0);
				w16(x, 0x10000u - ((px + x1) & 0xFFFF)); w16(x + 6, py - y1);
			}
			m |= bits[b];
			last = b;
		}
		if (last != 0x100) { w8(0x0000, last); so8(o, 0x0b, m); }
		return;
	}
	for (;;) {
		unsigned b = p[y];
		if (b & 0x80) break;
		w8(0x0000, b);
		y++;
		unsigned x = ((b & 0xff) * 8 + r16(0x0002)) & 0xFFFF;
		if (!mirror) {
			wb16(bank, x, p16(p + y) + px); y += 2;
			wb16(bank, x + 2, py - p16(p + y)); y += 2;
			wb16(bank, x + 4, p16(p + y) + px); y += 2;
			wb16(bank, x + 6, py - p16(p + y)); y += 2;
		} else {
			wb16(bank, x + 4, 0x10000u - ((px + p16(p + y)) & 0xFFFF)); y += 2;
			wb16(bank, x + 2, py - p16(p + y)); y += 2;
			wb16(bank, x, 0x10000u - ((px + p16(p + y)) & 0xFFFF)); y += 2;
			wb16(bank, x + 6, py - p16(p + y)); y += 2;
		}
		so8(o, 0x0b, o8(o, 0x0b) | cart8(0xc07f7b + r16(0x0000)));
	}
}

/* $C0:9F73: the object this one holds (+82) follows it ($AC6F) and is drawn */
static void hold_follow(unsigned h)
{
	if (!(o8(h, O_HEIGHT) & 0x20) && !(r8(0x041f) & o8(h, 0x04)) && !o8(h, 0x68)) {   /* $AC6F */
		unsigned x = o16(h, O_HOLDER);
		unsigned d = o16(h, 0x30);
		w16(0x0000, (o8(h, O_FLAGS) & 0x80) ? (0x10000u - d) & 0xFFFF : d);
		unsigned v = (r16(x) & 0x80) ? r16(x + O_X) - r16(x + 0x7a) : r16(x + O_X) + r16(x + 0x7a);
		so16(h, O_X, v + r16(0x0000));
		so16(h, O_Y, r16(x + O_Y) + r16(x + 0x7c));
		so16(h, 0x38, r16(x + 0x38) + r16(x + 0x7e) + o16(h, 0x32));
		if (r8(x + O_HELD) & 0x04) {
			w16(x + 0x7a, r16(x + 0x7a) + r16(x + 0x74));
			w16(x + 0x7c, r16(x + 0x7c) + r16(x + 0x76));
			w16(x + 0x7e, r16(x + 0x7e) + r16(x + 0x78));
			unsigned t = (r16(x + 0x78) - 4) & 0xFFFF;
			if (!cmp_minus(t, 0xff9c)) w16(x + 0x78, t);
		}
	}
	obj_sprite(h);
}

/* the frame wait (the end of op $01, $7CFF): the object's step, the held object, yield */
static uint32_t frame_wait(unsigned o)
{
	obj_step(o);
	if (o8(o, O_HELD) & 0x01) hold_follow(o16(o, O_HOLDER));
	return 0xc07d0f;
}

/* $C0:7D2B: is the frame over? 0 wait on, 1 next op (the frame ran out or was cut), 2 dispatch again. (The speed
 * pass 5: the common frame, none of the cuts' tests holding, before the call that takes the rest: its long8 and the
 * script's copy kept the registers the C saved at each call) */
static int __attribute__((noinline)) frame_over_cut(unsigned o);
static int frame_over(unsigned o)
{
	if (!(o8(o, O_FLAGS) & 0x01)) return 2;
	if (r8(0x041f) & o8(o, 0x04)) return 0;
	unsigned a = (o8(o, 0x68) - 1) & 0xFF;
	if (!(a & 0x80)) { so8(o, 0x68, a); return 0; }
	unsigned t = o8(o, O_ANIM_TIMER);
	if (!t) return 2;
	if (!(o8(o, 0x06) & 0x09) && !(o8(o, O_HEIGHT) & 0x10) && !(o8(o, 0x08) & 0x04)) {
		so8(o, O_ANIM_TIMER, t - 1);                  /* (the frame's time counts down) */
		return t == 1;
	}
	return frame_over_cut(o);
}
/* (frame_over from its fifth test on) */
static int __attribute__((noinline)) frame_over_cut(unsigned o)
{
	if ((o8(o, 0x06) & 0x01) && !(long8((o24(o, 0xd5) + 1) & 0xFFFFFF) & 0x0f)) return 0;
	if (o8(o, O_HEIGHT) & 0x10) {
		if (o8(o, 0x0a) & 0x30) return 0;
		clr8(o + O_HEIGHT, 0x10);
		so8(o, O_ANIM_TIMER, 0);
		return 1;
	}
	if ((o8(o, 0x06) & 0x08) && !(o8(o, 0x0a) & 0x30)) {
		clr8(o + 0x06, 0x08);
		so8(o, O_ANIM_TIMER, 0);
		so8(o, 0xc6, o8(o, 0xe7));
		so8(o, 0xc7, o8(o, 0xe8));
		so8(o, 0xc8, o8(o, 0xe9));
		return 2;
	}
	if (o8(o, 0x08) & 0x04) {
		if (!(o8(o, 0x09) & 0x04) && !(o8(o, 0x48) & 0x7f)) return 0;
		clr8(o + 0x08, 0x04);
		so8(o, O_ANIM_TIMER, 0);
		return 1;
	}
	unsigned t = (o8(o, O_ANIM_TIMER) - 1) & 0xFF;
	so8(o, O_ANIM_TIMER, t);
	return t ? 0 : 1;
}

/* op $01 ($7C4B): show a frame: graphics set and frame number, the VRAM slot (enemies), the chunks into the DMA
 * queue, the piece list (+C9), the boxes, the frame's time (+10); then wait. Bytes: 01 time set frame flags. */
static uint32_t op_frame(unsigned o)
{
	if (o8(o, 0x04) & 0x3c) {     /* enemies: a VRAM slot (the spawner waits for one, so both builds keep it) */
		w8(0x0002, o8(o, 0x8a));
		w8(0x0004, o8(o, 0x8b));
		vram_slot();
		if (r8(0x0000) != 0xff) so8(o, 0x22, r8(0x0000));
	}
#if !FF3_SNES_VIDEO && !defined(OPF_C)
	/* (the speed pass 8) The CPS-2 build's common frame: the script, the set table's entry and the frame's record all
	 * cart data in one bank each (each one decode): gfx_set's and frame_ptrs' work here, the 24-bit sums as words, the
	 * scratch $0000-$0006 left as their byte writes leave it ($0000-$0002 the chunk list's offset, $0004-$0005 0,
	 * $0006 the box list's bank byte; $0003 untouched), the script's bytes 1 and 4 read again only when frame_boxes
	 * moved the script (never: as the C below, which takes every other case; ff3_check_cps checks this one) */
	{
		uint32_t a = o24(o, O_SCRIPT);
		const uint8_t *sp = cart_run(a, 5), *g = 0, *c = 0;
		uint32_t ea = 0;
		if (sp) g = cart_run(0xc10003 + ((((sp[2] - 1) * 2) & 0xFFFF) * 3 & 0xFFFF), 3);
		if (g) {
			ea = p16(g) | (uint32_t)g[2] << 16;
			c = cart_run((ea + ((((sp[3] * 2) & 0xFFFF) * 3 + 3) & 0xFFFF)) & 0xFFFFFF, 6);
		}
		if (c) {
			unsigned fl = sp[4];
			so16(o, 0xea, ea & 0xFFFF);
			so8(o, 0xec, ea >> 16);
			w16e(0x0000, p16(c));
			w8(0x0002, c[2]);
			w16e(0x0004, 0);
			w8(0x0006, c[5]);
			so8(o, 0xc9, sp[2]);
			so8(o, 0xca, sp[3]);
			uint32_t f6 = (ea + (p16(c) | (uint32_t)c[2] << 16)) & 0xFFFFFF, d24 = p16(c + 3) | (uint32_t)c[5] << 16;
			so16(o, 0xf6, f6 & 0xFFFF);
			so8(o, 0xf8, f6 >> 16);
			so16(o, 0xd2, d24 & 0xFFFF);
			so8(o, 0xd4, d24 >> 16);
			if (*cart_ptr(f6) != 0xff) sprite_queue_note();   /* (the chunks the SNES would queue: sys.h) */
			int boxes = 1;
			if (!(fl & 0x40)) {
				so8(o, 0x0b, 0);
				if (!fl) boxes = 0;
			}
			if (boxes && d24) {
				uint32_t dv = (ea + d24) & 0xFFFFFF;
				so16(o, 0xd2, dv & 0xFFFF);
				so8(o, 0xd4, dv >> 16);
				frame_boxes(o);
				so8(o, 0x0b, (o24(o, O_SCRIPT) == a ? sp[4] : sb(o, 4)) & o8(o, 0x0b));
			}
			so8(o, O_ANIM_TIMER, o24(o, O_SCRIPT) == a ? sp[1] : sb(o, 1));
			return frame_wait(o);
		}
	}
#endif
	/* the op's bytes 1-4 read once (cart data: one decode; until frame_boxes, which writes RAM, as the bytes after
	 * it are read again) */
	const uint8_t *sp = cart_run(o24(o, O_SCRIPT), 5);
	unsigned set = sp ? sp[2] : sb(o, 2), fr = sp ? sp[3] : sb(o, 3);
	gfx_set(o, set);
	frame_ptrs(o, fr);
#if !FF3_SNES_VIDEO
	so8(o, 0xc9, set);          /* the CPS-2 build: the frame to draw (set, frame) where the SNES keeps a pointer */
	so8(o, 0xca, fr);
#endif
#ifdef FF3_TRACE_FRAMES
	trace_frame(set, fr);
#endif
	unsigned c = o8(o, 0xea) + r8(0x0000);
	so8(o, 0xf6, c);
	c = o8(o, 0xeb) + r8(0x0001) + (c >> 8);
	so8(o, 0xf7, c);
	so8(o, 0xf8, o8(o, 0xec) + r8(0x0002) + (c >> 8));
	so8(o, 0xd2, r8(0x0004));
	so8(o, 0xd3, r8(0x0005));
	so8(o, 0xd4, r8(0x0006));
	w8(0x0004, 0);
	w8(0x0005, 0);
#if FF3_SNES_VIDEO
	unsigned y = dma_chunks(o, 0) + 1;
	c = o8(o, 0xf6) + (y & 0xff);
	so8(o, 0xc9, c);
	c = o8(o, 0xf7) + (y >> 8) + (c >> 8);
	so8(o, 0xca, c);
	so8(o, 0xcb, o8(o, 0xf8) + (c >> 8));
#else
	if (*cart_ptr(o24(o, 0xf6)) != 0xff) sprite_queue_note();   /* (the chunks the SNES would queue: sys.h) */
#endif
	unsigned fl = sp ? sp[4] : sb(o, 4);
	int boxes = 1;
	if (!(fl & 0x40)) {
		so8(o, 0x0b, 0);
		if (!fl) boxes = 0;
	}
	if (boxes && (o8(o, 0xd2) | o8(o, 0xd3) | o8(o, 0xd4))) {
		c = o8(o, 0xea) + o8(o, 0xd2);
		so8(o, 0xd2, c);
		c = o8(o, 0xeb) + o8(o, 0xd3) + (c >> 8);
		so8(o, 0xd3, c);
		so8(o, 0xd4, o8(o, 0xec) + o8(o, 0xd4) + (c >> 8));
		frame_boxes(o);
		so8(o, 0x0b, sb(o, 4) & o8(o, 0x0b));
	}
	so8(o, O_ANIM_TIMER, sb(o, 1));
	return frame_wait(o);
}

/* the opcodes: each returns a yield point (>= $C00000), or the number of script bytes to step over before the
 * next opcode ($7AF5; 0: dispatch again at once, $7B08) */
typedef uint32_t (*Op)(unsigned o);
static uint32_t jump_at(unsigned o, unsigned i);
static unsigned sb16(unsigned o, unsigned i)      /* (both bytes in one cart bank: one decode, the speed pass 2) */
{
	uint32_t a = (o24(o, O_SCRIPT) + i) & 0xFFFFFF;
#if NATIVE_WORDS && defined(__mc68000__) && !defined(SCRIPT_C)
	/* (the speed pass 7: the test and the decode on the 24-bit address as it is, no pointer to test: ~330 -> ~200
	 * cycles a call) */
	if ((uint16_t)(a >> 16) >= 0xc0 && (uint16_t)a != 0xffff) return p16(cart_ptr(a));
	return long8(a) | long8((a + 1) & 0xFFFFFF) << 8;
#endif
	const uint8_t *q = cart_run(a, 2);
	return q ? p16(q) : long8(a) | long8((a + 1) & 0xFFFFFF) << 8;
}

/* (the speed pass 8) An op that reads many of its bytes: the script pointer as it is at the op's start decoded once
 * (cart data in one bank: the bytes read through it; else sb / sb16 as before). Only in ops that do not move the
 * pointer before their last read (op09, op4d, op27, op56, op1f, op26, op08: the holder's script, x's, is another
 * slot's) */
#define SB_DECL(o, n) const uint8_t *sbp_ = cart_run(o24(o, O_SCRIPT), n)
#define SB(o, i) (sbp_ ? (unsigned)sbp_[i] : sb(o, i))
#define SB16(o, i) (sbp_ ? p16(sbp_ + (i)) : sb16(o, i))
static uint32_t op01(unsigned o) { return op_frame(o); }
/* $03 ($7FA5): start animation n (a new script) */
static uint32_t op03(unsigned o)
{
	so8(o, O_ANIM_REQ, sb(o, 1));
	anim_boxes(o);
	anim_start(o);
	clr8(o + O_FLAGS, 0x20);
	return 0;
}
/* $24 ($865B): start one of 16 animations picked at random (the table at the script's 24-bit pointer, $FF: none;
 * not while scripted (+38 / +39) or +B1 is set: step over) */
static uint32_t op24(unsigned o)
{
	if (o8(o, 0x38) | o8(o, 0x39) | o8(o, 0xb1)) return 4;
	so8(o, 0xf6, sb(o, 1));
	so8(o, 0xf7, sb(o, 2));
	so8(o, 0xf8, sb(o, 3));
	unsigned y = rng() & 0x0f;
	unsigned a = long8((o24(o, 0xf6) + y) & 0xFFFFFF);
	if (a == 0xff) return 4;
	so8(o, O_ANIM_REQ, a);
	anim_boxes(o);
	anim_start(o);
	clr8(o + O_FLAGS, 0x20);
	return 0;
}
/* $73 ($9BD9): +B1 = the script's byte */
static uint32_t op73(unsigned o) { so8(o, 0xb1, sb(o, 1)); return 2; }
/* $75 ($9C16): start the animation the script lists for the facing / mode in +01 bits 6-7 (1-3; $FF or 0: none) */
static uint32_t op75(unsigned o)
{
	unsigned y = (o8(o, 0x01) & 0xc0) >> 6;
	if (!y) return 4;
	unsigned a = sb(o, y);
	if (a == 0xff) return 4;
	so8(o, O_ANIM_REQ, a);
	so8(o, 0x02, a);
	anim_boxes(o);
	anim_start(o);
	clr8(o + O_FLAGS, 0x20);
	return 0;
}
/* $76 ($9C46): the screen effect's parameters $0480-$048D from the script (14 bytes) */
static uint32_t op76(unsigned o)
{
	for (unsigned i = 0; i < 14; i++) w8(0x0480 + i, sb(o, 1 + i));
	return 15;
}
/* $C0:93C6 (and $7915): +01 bits 6-7 = b; +ED-+EF = that one's entry of the set's list (the set table $C1:0000
 * by +01 bits 0-5: its 24-bit pointer, +15 the list) */
static void set_level(unsigned o, unsigned b)
{
	w8(0x0000, b << 6);
	unsigned id = o8(o, 0x01) & 0x3f;
	so8(o, 0x01, id | (b << 6));
	unsigned x = ((id - 1) * 2) & 0xFFFF;
	w16(0x1e86, x);
	x = (x * 3) & 0xFFFF;
	uint32_t p = cart16(0xc10000 + x) | (uint32_t)cart8(0xc10002 + x) << 16;
	so8(o, 0xf6, p); so8(o, 0xf7, p >> 8); so8(o, 0xf8, p >> 16);
	uint32_t q = long8((p + 15) & 0xFFFFFF) | long8((p + 16) & 0xFFFFFF) << 8 | (uint32_t)long8((p + 17) & 0xFFFFFF) << 16;
	w8(0x1e86, b);
	unsigned y = b * 3;
	p = long8((q + y) & 0xFFFFFF) | long8((q + y + 1) & 0xFFFFFF) << 8 | (uint32_t)long8((q + y + 2) & 0xFFFFFF) << 16;
	so8(o, 0xf6, p); so8(o, 0xf7, p >> 8); so8(o, 0xf8, p >> 16);
	so8(o, 0xed, p); so8(o, 0xee, p >> 8); so8(o, 0xef, p >> 16);
}
/* $54 ($93BF): the AI level (+01 bits 6-7, +ED) = the script's byte (low 2 bits) */
static uint32_t op54(unsigned o) { set_level(o, sb(o, 1) & 0x03); return 2; }
/* $55 ($9445): end the first of the objects $0700-$0A00 of the script's set (+01 bits 0-5): its +00 = 0, and with
 * +04 bits 2-5 set, its graphics slot ($0E27 list, by +8A) freed */
static uint32_t op55(unsigned o)
{
	unsigned id = sb(o, 1);
	for (unsigned x = 0x0700; x <= 0x0a00; x += 0x100) {
		if ((r8(x + 0x01) & 0x3f) != id) continue;
		w8(x, 0);
		if (!(r8(x + 0x04) & 0x3c)) break;
		unsigned a = r8(x + 0x8a);
		for (unsigned i = 0; i < 0x10; i += 2)
			if (r8(0x0e27 + i) == a) { w8(0x0e27 + i, 0); w8(0x0e28 + i, 0); break; }
		break;
	}
	return 2;
}
/* $C0:94A5 / $C0:7692: spawn a character (a helper or a thrown object) into the first free slot $0700-$0A00
 * (three of them unless $041B bit 5): a VRAM slot for graphics id $0E25 + 1 (size x 2), set (+01), level (bit 7:
 * + $1F36), speed, the place (absolute, or from o: x mirrored by its facing) nudged off the map's slope tiles,
 * the animation (+03); the slot set up as $C0:1DF4 with the slot's display blocks. 0 when full or no VRAM. */
typedef struct { unsigned set, size, level, anim, speed, abs, x, y, z; } Child;
static unsigned spawn_child(unsigned o, const Child *c, int from_held)
{
	unsigned all = r8(0x0700) & r8(0x0800) & r8(0x0900);
	if (r8(0x041b) & 0x20) all &= r8(0x0a00);
	if (all & 0x01) return 0;
	w8(0x0002, r8(0x0e25) + 1);
	w8(0x0004, c->size << 1);
	vram_slot();
	if (r8(0x0000) == 0xff) return 0;
	w8(0x0006, 0);
	unsigned x = 0x0700;
	if (r8(x) & 0x01) {
		w8(0x0006, 1); x = 0x0800;
		if (r8(x) & 0x01) {
			w8(0x0006, 2); x = 0x0900;
			if (from_held ? r8(x) != 0 : (r8(x) & 0x01) != 0) { w8(0x0006, 3); x = 0x0a00; }   /* ($7692: the whole byte) */
		}
	}
	w8(x + 0x8a, r8(0x0002));
	w8(x + 0x8b, r8(0x0004));
	w16(x + 0x22, r16(0x0000));
	w16(x + 0xa5, 0x0500);
	w16(x + 0x9b, 0);
	w8(x + 0x01, c->set);
	w8(x + 0x8e, 0);
	w8(x + 0xa5, o8(o, 0xa5));
	unsigned b = c->level;
	if (b & 0x80) b = ((b & 0x7f) + r8(0x1f36)) & 0xff;
	w8(x + 0x9d, b);
	w16(x + 0x58, c->speed);
	w16(x + 0x5a, c->speed);
	w8(x + 0x11, 0);
	w8(x, o8(o, 0x00));
	if (c->abs) {
		w16(0x0002, c->x);
		w16(0x0004, c->y);
		w16(x + 0x38, c->z);
	} else {
		if (o8(o, 0x00) & 0x80) w16(0x0002, o16(o, O_X) - c->x);
		else w16(0x0002, c->x + o16(o, O_X));
		w16(0x0004, c->y + o16(o, O_Y));
		w16(x + 0x38, c->z + o16(o, 0x38));
	}
	for (;;) {                                    /* off the slope tiles */
		int dx = 0, dy = 0;
		switch (map_at()) {
		case 0x52: case 0x54: dx = -0x80; break;
		case 0x53: case 0x55: dx = 0x80; break;
		case 0x50: dy = 0x80; break;
		case 0x51: dy = -0x80; break;
		case 0x60: dy = 0x200; break;
		case 0x61: dy = -0x200; break;
		case 0x62: dx = -0x200; break;
		case 0x63: dx = 0x200; break;
		default: goto placed;
		}
		w16(0x0002, r16(0x0002) + dx);
		w16(0x0004, r16(0x0004) + dy);
	}
placed:
	w16(x + O_X, r16(0x0002));
	w16(x + O_Y, r16(0x0004));
	unsigned i = r8(0x0006) << 4;                 /* the slot's display blocks and box array */
	so8(x, 0xcc, cart8(0xc073e1 + i)); so8(x, 0xcd, cart8(0xc073e2 + i)); so8(x, 0xce, cart8(0xc073e3 + i));
	so8(x, 0xfc, cart8(0xc073e4 + i)); so8(x, 0xfd, cart8(0xc073e5 + i)); so8(x, 0xfe, cart8(0xc073e6 + i));
	so8(x, 0x0d, cart8(0xc073e7 + i)); so8(x, 0x72, cart8(0xc073e7 + i));
	so8(x, 0x04, cart8(0xc073e8 + i));
	so8(x, 0xbd, cart8(0xc073e9 + i)); so8(x, 0xbe, cart8(0xc073ea + i)); so8(x, 0xbf, cart8(0xc073eb + i));
	so16(x, 0x24, cart16(0xc073ec + i));
	so16(x, 0x28, 0x4000);
	so16(x, 0x2a, 0x8000);
	chr_init(x);
	if (from_held) so16(x, 0x5e, 0);
	else if (o16(x, 0x01) & 0x003f) so16(x, 0x5e, cart16(0xc07421 + ((o16(x, 0x01) & 0x003f) - 1) * 2));
	if (o8(x, 0xed) | o8(x, 0xee) | o8(x, 0xef)) {           /* the AI level's data */
		unsigned k = (o8(x, 0x01) >> 6) & 3;
		w8(0x1e86, k);
		unsigned y = k * 3;
		uint32_t p = o24(x, 0xed);
		w8(0x0000, long8(p + y)); w8(0x0001, long8(p + y + 1)); w8(0x0002, long8(p + y + 2));
		so8(x, 0xed, r8(0x0000)); so8(x, 0xee, r8(0x0001)); so8(x, 0xef, r8(0x0002));
	}
	w8(x + 0x03, c->anim);
	w8(x + 0x12, 0);
	w8(0x0e25, r8(0x0e25) + 1);
	return x;
}
/* $56 ($94A5): spawn a character: bytes set, size, level, animation, speed (2), absolute, x, y, z (2 each) */
static uint32_t op56(unsigned o)
{
	SB_DECL(o, 14);
	Child c = { SB(o, 1), SB(o, 2), SB(o, 3), SB(o, 4), SB16(o, 5), SB(o, 7), SB16(o, 8), SB16(o, 10), SB16(o, 12) };
	spawn_child(o, &c, 0);
	return 14;
}
/* $C0:7692: a held object's spawn (op $76's parameters $0480-$048D, $0480 the set): the child as op $56; then
 * the holder's own AI level ($048D, as op $54) and +9F = 1 */
void held_spawn(unsigned o)
{
	Child c = { r8(0x0480), r8(0x0481), r8(0x0482), r8(0x0483), r16(0x0484), r8(0x0486), r16(0x0487), r16(0x0489),
		r16(0x048b) };
	if (!spawn_child(o, &c, 1)) return;
	set_level(o, r8(0x048d) & 0x03);
	so8(o, 0x9f, 1);
}
/* $57 ($974A): start one of 16 animations picked at random ($FF: none), as op $24 without its tests */
static uint32_t op57(unsigned o)
{
	so8(o, 0xf6, sb(o, 1));
	so8(o, 0xf7, sb(o, 2));
	so8(o, 0xf8, sb(o, 3));
	unsigned a = long8((o24(o, 0xf6) + (rng() & 0x0f)) & 0xFFFFFF);
	if (a == 0xff) return 4;
	so8(o, O_ANIM_REQ, a);
	anim_boxes(o);
	anim_start(o);
	clr8(o + O_FLAGS, 0x20);
	return 0;
}
/* $37 ($8AF1): a palette from graphics set byte 1 (its record's first 24-bit offset: +CF-+D1) into the buffer
 * $1800 at sprite palette +0D (byte 3 set: +72), 32 bytes; $049B counts the change */
static uint32_t op37(unsigned o)
{
	unsigned x = ((sb(o, 1) - 1) * 2) & 0xFFFF;
	w16(0x1e86, x);
	x = (x * 3) & 0xFFFF;
	const uint8_t *cs = cart_run(0xc10003 + x, 3);      /* (one decode: the speed pass 7) */
	so16(o, 0xea, cs ? p16(cs) : cart16(0xc10003 + x));
	so8(o, 0xec, cs ? cs[2] : cart8(0xc10005 + x));
	uint32_t e = o24(o, 0xea);
	w8(0x0000, long8(e)); w8(0x0001, long8((e + 1) & 0xFFFFFF)); w8(0x0002, long8((e + 2) & 0xFFFFFF));
	unsigned c = o8(o, 0xea) + r8(0x0000);
	so8(o, 0xcf, c);
	c = o8(o, 0xeb) + r8(0x0001) + (c >> 8);
	so8(o, 0xd0, c);
	so8(o, 0xd1, o8(o, 0xec) + r8(0x0002) + (c >> 8));
	unsigned pal = sb(o, 3) ? o8(o, 0x72) : o8(o, 0x0d);
	unsigned d = 0x1800 + 0x0100 + ((pal << 5) & 0xff);
	uint32_t p = o24(o, 0xcf);
	for (unsigned y = 0; y < 0x20; y++) w8(d + y, long8((p + y) & 0xFFFFFF));
	w8(0x049b, r8(0x049b) + 1);
	return 4;
}
/* $61 ($989C): follow the small object +94 ($0B00 + it; $FFFF none: the object ends, op $06): x / depth / height
 * its own + the script's offsets (x mirrored by its +05 bit 0) */
static uint32_t op06(unsigned o);
static uint32_t op61(unsigned o)
{
	unsigned k = o16(o, 0x94);
	if (k == 0xffff) return op06(o);
	unsigned x = (k + 0x0b00) & 0xFFFF;
	if (r16(x + 0x05) & 0x0001) so16(o, O_X, r16(x + 0x06) - sb16(o, 1));
	else so16(o, O_X, r16(x + 0x06) + sb16(o, 1));
	so16(o, O_Y, r16(x + 0x08) + sb16(o, 3));
	so16(o, 0x38, r16(x + 0x0a) + sb16(o, 5));
	return 7;
}
/* $62 ($98E5): end the small object +94: its +00 = 0, its VRAM entry ($0C80 list, by +2A) freed */
static uint32_t op62(unsigned o)
{
	unsigned k = o16(o, 0x94);
	if (k == 0xffff) return 1;
	unsigned x = (k + 0x0b00) & 0xFFFF;
	w8(x, 0);
	unsigned a = r8(x + 0x2a);
	for (unsigned i = 0; i < 0x10; i += 2)
		if (r8(0x0c80 + i) == a) { w8(0x0c80 + i, 0); w8(0x0c81 + i, 0); break; }
	return 1;
}
/* $74 ($9BE7): the small object +94's type (+01), +21 and +13 (byte 3 x 16) from the script */
static uint32_t op74(unsigned o)
{
	unsigned k = o16(o, 0x94);
	if (k == 0xffff) return 4;
	unsigned x = (k + 0x0b00) & 0xFFFF;
	w8(x + 0x01, sb(o, 1));
	w8(x + 0x21, sb(o, 2));
	w8(x + 0x13, sb(o, 3) << 4);
	return 4;
}
/* $02 ($7F83): place the object: x / depth / height from the script's words (a negative one: kept) */
static uint32_t op02(unsigned o)
{
	unsigned v = sb16(o, 1);
	if (!(v & 0x8000)) so16(o, O_X, v);
	v = sb16(o, 3);
	if (!(v & 0x8000)) so16(o, O_Y, v);
	v = sb16(o, 5);
	if (!(v & 0x8000)) so16(o, 0x38, v);
	return 7;
}
/* $5F ($9868): +09 bit 3 */
static uint32_t op5f(unsigned o) { if (sb(o, 1)) set8(o + 0x09, 0x08); else clr8(o + 0x09, 0x08); return 2; }
/* $67 ($9A5A): the stage trigger $0DBE = the script's byte */
static uint32_t op67(unsigned o) { w8(0x0dbe, sb(o, 1)); return 2; }
/* $68 ($9A69): health (+58) below the script's word: a jump (bytes 3-5) */
static uint32_t op68(unsigned o) { return cmp_minus(o16(o, 0x58), sb16(o, 1)) ? jump_at(o, 3) : 6; }
/* $79 ($9CBC): $0FA2 = the script's byte */
static uint32_t op79(unsigned o) { w8(0x0fa2, sb(o, 1)); return 2; }
/* $64 ($99D0): a jump to one of 16 24-bit addresses picked at random (the table at the script's pointer; 0: on) */
static uint32_t op64(unsigned o)
{
	so8(o, 0xf6, sb(o, 1)); so8(o, 0xf7, sb(o, 2)); so8(o, 0xf8, sb(o, 3));
	unsigned k = rng() & 0x0f;
	w16(0x1e86, k);
	uint32_t t = (o24(o, 0xf6) + k * 3) & 0xFFFFFF;
	w8(0x0000, long8(t)); w8(0x0001, long8((t + 1) & 0xFFFFFF)); w8(0x0002, long8((t + 2) & 0xFFFFFF));
	if (!(r8(0x0000) | r8(0x0001) | r8(0x0002))) return 4;
	so8(o, 0xc6, r8(0x0000)); so8(o, 0xc7, r8(0x0001)); so8(o, 0xc8, r8(0x0002));
	return 0;
}
/* $70 ($9B5A), $5D ($9811): $0FA4 = this object, $0FA3 = the script's byte */
static uint32_t op70(unsigned o) { w16(0x0fa4, o); w8(0x0fa3, sb(o, 1)); return 2; }
/* $71 ($9B6F): a jump by a character no player is (1-4, from a random start, stepping on past the players'):
 * the script's 24-bit address for it (byte (n - 1) * 3 + 1). (Arcade, 3 players: P3's is passed over too.) */
static uint32_t op71(unsigned o)
{
	w8(0x0000, (r8(0x0500) & 0x01) ? r8(0x0501) & 0x3f : 0);
	w8(0x0002, (r8(0x0600) & 0x01) ? r8(0x0601) & 0x3f : 0);
	unsigned p3c = 0;
#if ARCADE_3P
	if (p3_on() && (r8(P3) & 0x01)) p3c = r8(P3 + 0x01) & 0x3f;
#endif
	unsigned a = rng();
	do a = (a & 0x03) + 1; while (a == r8(0x0000) || a == r8(0x0002) || a == p3c);
	w8(0x1e86, a - 1);
	return jump_at(o, (a - 1) * 3 + 1);
}
/* $77 ($9C98): the held spawn's parameters cleared ($0480 = 0) */
static uint32_t op77(unsigned o) { (void)o; w8(0x0480, 0); return 1; }
/* $04, $12, $13, $14, $1A: toggle a bit of +05 */
static uint32_t op04(unsigned o) { so8(o, O_HEIGHT, o8(o, O_HEIGHT) ^ 0x10); return 1; }
static uint32_t op12(unsigned o) { so8(o, O_HEIGHT, o8(o, O_HEIGHT) ^ 0x02); return 1; }
static uint32_t op13(unsigned o) { so8(o, O_HEIGHT, o8(o, O_HEIGHT) ^ 0x04); return 1; }
static uint32_t op14(unsigned o) { so8(o, O_HEIGHT, o8(o, O_HEIGHT) ^ 0x08); return 1; }
static uint32_t op1a(unsigned o) { so8(o, O_HEIGHT, o8(o, O_HEIGHT) ^ 0x01); return 1; }
/* $05 ($7FC8): back 5 bytes (repeat the frame before) */
static uint32_t op05(unsigned o)
{
	unsigned c = o8(o, 0xc6) - 5;
	so8(o, 0xc6, c);
	unsigned b = (c >> 8) & 1;
	c = o8(o, 0xc7) - b;
	so8(o, 0xc7, c);
	b = (c >> 8) & 1;
	so8(o, 0xc8, o8(o, 0xc8) - b);
	return 0;
}
/* $C0:800D: jump to the 24-bit address at script byte i (through $0000-$0002) */
static uint32_t jump_at(unsigned o, unsigned i)
{
	w8(0x0000, sb(o, i));
	w8(0x0001, sb(o, i + 1));
	w8(0x0002, sb(o, i + 2));
	so8(o, 0xc6, r8(0x0000));
	so8(o, 0xc7, r8(0x0001));
	so8(o, 0xc8, r8(0x0002));
	return 0;
}
/* $07 ($8008): jump to a 24-bit address */
static uint32_t op07(unsigned o) { return jump_at(o, 1); }
/* $0A ($8131): wait n frames (the object keeps stepping) */
static uint32_t wait_frame(unsigned o)
{
	obj_step(o);
	if (o8(o, O_HELD) & 0x01) hold_follow(o16(o, O_HOLDER));
	return 0xc0814a;
}
static uint32_t op0a(unsigned o)
{
	so8(o, O_ANIM_TIMER, sb(o, 1));
	return wait_frame(o);
}
/* $0E ($819D): turn round */
static uint32_t op0e(unsigned o) { so8(o, O_FLAGS, o8(o, O_FLAGS) ^ 0x80); return 1; }
/* $11 ($81F5): +05 bit 5 on / off */
static uint32_t op11(unsigned o)
{
	if (sb(o, 1)) set8(o + O_HEIGHT, 0x20);
	else clr8(o + O_HEIGHT, 0x20);
	return 2;
}
/* $18 ($826E): the hit lands on the target (+60, or the holder +82 when held): its reaction (+50 from +4C unless
 * both are players), the hit sound $1F76 into +66, a 4-frame hit stop (+68) unless it is held or immune, and
 * this attacker's bits cleared from its +4B */
static uint32_t op18(unsigned o)
{
	unsigned x = (o8(o, O_HELD) & 0x02) ? o16(o, O_HOLDER) : o16(o, 0x60);
	if (x) {
		if (((r8(x + 0x04) | o8(o, 0x04)) & 0x03) != 0x03) w8(x + 0x50, r8(x + 0x4c));
		w8(x + 0x66, r8(0x1f76));
	}
	x = o16(o, 0x60);
	if (x) {
		if (!(r8(x + O_HELD) & 0x01) && !(r8(x + 0x06) & 0x20)) w8(x + 0x68, 4);
		w8(x + 0x4b, ~o8(o, 0x04) & r8(x + 0x4b));
	}
	return 1;
}
/* $19 ($82BD): an attack: damage / kind (+52, +4A, +4B = $3F), an optional point (+54 / +56 from x / height,
 * +06 bit 7), +5C */
static uint32_t op19(unsigned o)
{
	so8(o, 0x52, sb(o, 1));
	so8(o, 0x4a, sb(o, 2));
	so8(o, 0x4b, 0x3f);
	w16(0x0000, sb16(o, 3));
	w16(0x0002, sb16(o, 5));
	if (r16(0x0000) | r16(0x0002)) {
		so16(o, 0x54, (o8(o, O_FLAGS) & 0x80) ? o16(o, O_X) - r16(0x0000) : o16(o, O_X) + r16(0x0000));
		so16(o, 0x56, o16(o, 0x38) + r16(0x0002));
		set8(o + 0x06, 0x80);
	} else clr8(o + 0x06, 0x80);
	so16(o, 0x5c, sb16(o, 7));
	return 9;
}

/* $0F ($81AA): set the move (+3A mirrored by facing, +3C); $FFFF keeps one */
static uint32_t op0f(unsigned o)
{
	unsigned v = sb16(o, 1);
	if (v != 0xffff) so16(o, O_BOX_X, (o8(o, O_FLAGS) & 0x80) ? (0x10000u - v) & 0xFFFF : v);
	v = sb16(o, 3);
	if (v != 0xffff) so16(o, O_BOX_W, v);
	return 5;
}
/* $15 ($8234): clear the 128 bytes at [+D5] */
static uint32_t op15(unsigned o)
{
	uint32_t p = o24(o, 0xd5);
	if ((p >> 16) != 0x7e && !((p & 0x400000) == 0 && (p & 0xFFFF) < 0x2000)) not_ported(0xc0823b);
	for (int y = 0x7f; y >= 0; y--) w8((p + y) & 0xFFFF, 0);
	return 1;
}
/* $17 ($8261): drop the second sprite */
static uint32_t op17(unsigned o) { so8(o, 0xf9, 0); so8(o, 0xfa, 0); so8(o, 0xfb, 0); return 1; }
/* $1D ($83B6): face the target (+60, else +A5) unless +B2 bit 4, and reload the boxes of the animation */
static uint32_t op1d(unsigned o)
{
	unsigned x = o16(o, 0x60);
	if (!x) x = o16(o, 0xa5);
	if (x && !(o16(o, 0xb2) & 0x0010)) {
		if (!cmp_minus(r16(x + O_X), o16(o, O_X))) clr8(o + O_FLAGS, 0x80);
		else set8(o + O_FLAGS, 0x80);
		so8(o, O_ANIM_REQ, o8(o, O_ANIM));
		anim_boxes(o);
		so8(o, O_ANIM_REQ, 0xff);
	}
	return 1;
}
/* $23 ($8626): jump to a 24-bit address when health (+58) is 0 */
static uint32_t op23(unsigned o) { return o16(o, 0x58) ? 4 : op07(o); }
/* $28 ($88BF), $2A ($88EE), $2D ($8986), $34 ($8AB3): +07 bits 0 / 6 / 1 / 4 on or off ($28 off also clears the
 * target +60, on sets +9E bit 1) */
static uint32_t op28(unsigned o)
{
	if (sb(o, 1)) {
		set8(o + O_STATE07, 0x01); set8(o + 0x9e, 0x02);
		if (o == 0x0500 && p3_game() && r8(P3_CPU)) set8(P3_EV, 0x02);   /* (arcade: a CPU P3's copy of P1's) */
	}
	else { clr8(o + O_STATE07, 0x01); so8(o, 0x60, 0); so8(o, 0x61, 0); }
	return 2;
}
static uint32_t op2a(unsigned o) { if (sb(o, 1)) set8(o + O_STATE07, 0x40); else clr8(o + O_STATE07, 0x40); return 2; }
static uint32_t op2d(unsigned o) { if (sb(o, 1)) set8(o + O_STATE07, 0x02); else clr8(o + O_STATE07, 0x02); return 2; }
static uint32_t op34(unsigned o) { if (sb(o, 1)) set8(o + O_STATE07, 0x10); else clr8(o + O_STATE07, 0x10); return 2; }
/* $30 ($8A52): the hit reaction set (+4C-+4F), +09 bit 7 */
static uint32_t op30(unsigned o)
{
	for (unsigned i = 0; i < 4; i++) so8(o, 0x4c + i, sb(o, 1 + i));
	if (sb(o, 5)) set8(o + 0x09, 0x80);
	else clr8(o + 0x09, 0x80);
	return 6;
}
/* $35 ($8ACB): shake for n frames (+69) */
static uint32_t op35(unsigned o) { so8(o, 0x69, sb(o, 1)); return 2; }
/* $38 ($8B70): clear the hit reaction (+4C-+50) */
static uint32_t op38(unsigned o) { for (unsigned i = 0; i < 5; i++) so8(o, 0x4c + i, 0); return 1; }
/* $3C ($8BB4): wait n frames, 6 at a time while the input buffer [+D5]+$40 has something */
static uint32_t wait_input(unsigned o)
{
	obj_step(o);
	if (o8(o, O_HELD) & 0x01) hold_follow(o16(o, O_HOLDER));
	return 0xc08bcd;
}
static uint32_t op3c(unsigned o) { so8(o, O_ANIM_TIMER, sb(o, 1)); return wait_input(o); }
static uint32_t op3c_resume(unsigned o)
{
	unsigned t = o8(o, O_ANIM_TIMER);
	if (!t) return 0;
	uint32_t p = o24(o, 0xd5);
	if (long8((p + 0x40) & 0xFFFFFF) | long8((p + 0x41) & 0xFFFFFF)) {
		if (t == 6 || cmp_minus8(t, 6)) { so8(o, O_ANIM_TIMER, 0); return 2; }
		so8(o, O_ANIM_TIMER, t - 6);
		return wait_input(o);
	}
	so8(o, O_ANIM_TIMER, t - 1);
	if (t - 1 == 0) { so8(o, O_ANIM_TIMER, 0); return 2; }
	return wait_input(o);
}
/* $3D ($8C05): 0 clears +06 bit 6, 2 sets +08 bit 4, others set +06 bit 6 */
static uint32_t op3d(unsigned o)
{
	unsigned b = sb(o, 1);
	if (!b) clr8(o + 0x06, 0x40);
	else if (b == 2) set8(o + 0x08, 0x10);
	else set8(o + 0x06, 0x40);
	return 2;
}
/* $52 ($9381): branch on +14 (1-4): start the animation in the script's byte +14 */
static uint32_t op52(unsigned o)
{
	unsigned a = o8(o, 0x14);
	if (a && cmp_minus8(a, 5)) {
		so8(o, O_ANIM_REQ, sb(o, a));
		anim_boxes(o);
		anim_start(o);
		clr8(o + O_FLAGS, 0x20);
		return 0;
	}
	return 5;
}
/* $5E ($9826): +08 bit 5 and the facing lock +B2 bit 4: 0 off, 1 on, 2 on facing right, 3 on facing left,
 * 4 unlock facing */
static uint32_t op5e(unsigned o)
{
	switch (sb(o, 1)) {
	case 0: clr8(o + 0x08, 0x20); break;
	case 2: clr8(o + O_FLAGS, 0x80); set8(o + 0xb2, 0x10); set8(o + 0x08, 0x20); break;
	case 3: set8(o + O_FLAGS, 0x80); set8(o + 0xb2, 0x10); set8(o + 0x08, 0x20); break;
	case 1: set8(o + 0x08, 0x20); break;
	case 4: clr8(o + 0xb2, 0x10); break;
	}
	return 2;
}
/* $6A ($9AD0): +08 bit 3 */
static uint32_t op6a(unsigned o) { set8(o + 0x08, 0x08); return 1; }

/* $06 ($7FE0): the object ends: off, +9E bit 0, its VRAM slot freed */
static uint32_t op06(unsigned o)
{
	so8(o, O_FLAGS, 0);
	set8(o + 0x9e, 0x01);
	if (o == 0x0500 && p3_game() && r8(P3_CPU)) set8(P3_EV, 0x01);       /* (arcade: a CPU P3's copy of P1's) */
	if (o8(o, 0x04) & 0x3c) {
		unsigned id = o8(o, 0x8a), x = 0;
		while (r8(0x0e27 + x) != id) {
			x += 2;
			if (!cmp_minus(x, 0x0010)) break;
		}
		w8(0x0e27 + x, 0);
		w8(0x0e28 + x, 0);
	}
	return 0;
}
/* $1C ($834C): a move by (x mirrored by facing, y) through the collision step, kept on screen for players;
 * height + the third word */
static uint32_t op1c(unsigned o)
{
	unsigned v = sb16(o, 1);
	w16(0x0006, (o8(o, O_FLAGS) & 0x80) ? (0x10000u - v) & 0xFFFF : v);
	w16(0x0008, sb16(o, 3));
	obj_move_by(o);
	so16(o, O_X, o16(o, O_X) + r16(0x0006));
	so16(o, O_Y, o16(o, O_Y) + r16(0x0008));
	if (o16(o, 0x04) & 0x0003) {
		unsigned t = (r16(0x0d84) + r16(0x044d)) & 0xFFFF;
		if (cmp_minus(t, o16(o, O_X))) so16(o, O_X, t);
		else {
			t = (r16(0x0d84) + r16(0x044b)) & 0xFFFF;
			if (!cmp_minus(t, o16(o, O_X))) so16(o, O_X, t);
		}
	}
	so16(o, 0x38, sb16(o, 5) + o16(o, 0x38));
	return 7;
}
/* $1E ($83F0): flags bit 1 on / off */
static uint32_t op1e(unsigned o) { if (sb(o, 1)) set8(o + O_FLAGS, 0x02); else clr8(o + O_FLAGS, 0x02); return 2; }
/* $40 ($8C57): a sound effect (word), always (0), while alive (1) or once dead (2) */
static uint32_t op40(unsigned o)
{
	unsigned b = sb(o, 3);
	int play = b == 0 || (b == 1 && (o8(o, 0x58) | o8(o, 0x59))) || (b == 2 && !(o8(o, 0x58) | o8(o, 0x59)));
	if (play) {
		w16(0x0000, sb16(o, 1));
		sfx_push();
	}
	return 4;
}
/* $59 ($979B): wait one of eight times at random */
static uint32_t wait_rand(unsigned o)
{
	obj_step(o);
	if (o8(o, O_HELD) & 0x01) hold_follow(o16(o, O_HOLDER));
	return 0xc097bc;
}
static uint32_t op59(unsigned o)
{
	unsigned y = (rng() & 7) + 1;
	so8(o, O_ANIM_TIMER, sb(o, y));
	return wait_rand(o);
}
static uint32_t op59_resume(unsigned o)
{
	unsigned t = o8(o, O_ANIM_TIMER);
	if (!t) return 0;
	so8(o, O_ANIM_TIMER, t - 1);
	return t - 1 ? wait_rand(o) : 9;
}
/* $6C ($9B1B): the holder's animation on release (+B0) */
static uint32_t op6c(unsigned o) { so8(o, 0xb0, sb(o, 1)); return 2; }

/* $48 ($8D9F): the hit lands: health (+58) less the damage (+67; 1 between two players), points and the super
 * meter for the attacker (+62) when it is a player, its HUD; at 0 the kill (the attacker's +1C counts kills);
 * then the animation in the script's byte 1 ($FF none), unless the hit leaves the object standing */
static uint32_t op48(unsigned o)
{
	unsigned x = o16(o, 0x62);
	if (x) {
		unsigned a = ((r8(x + 0x04) | o8(o, 0x04)) & 0x03) == 0x03 ? 1 : o8(o, 0x67);
		w8(0x0000, a);
		w8(0x0001, 0);
		unsigned h = (o16(o, 0x58) - r16(0x0000)) & 0xFFFF;
		if (!h || (h & 0x8000)) {
			so16(o, 0x58, 0);
			x = o16(o, 0x62);
			if (x && (r16(x + 0x04) & 0x0003)) {
				unsigned v = (r16(x + 0x1c) + 1) & 0xFFFF;
				if (!v) v = 0x00ff;
				w16(x + 0x1c, v);
				score_hit(o, x);
				score_kill(o, x);
				hud_push(o, x);
				meter_add(x, 3);
			}
		} else {
			so16(o, 0x58, h);
			x = o16(o, 0x62);
			if (x) {
				meter_add(x, 1);
				score_hit(o, x);
				hud_push(o, x);
				if (o8(o, O_STATE07) & 0x04) return 3;
				if (!(o8(o, 0x0a) & 0x30)) return 3;
			}
		}
	}
	unsigned b = sb(o, 1);
	if (b == 0xff) return 3;
	so8(o, O_ANIM_REQ, b);
	anim_boxes(o);
	anim_start(o);
	clr8(o + O_FLAGS, 0x20);
	return 0;
}

/* $26 ($86C6): a hit spark in the first free entry of the effect list $0D00-$0D7F (16 bytes: $0B, its 3-byte
 * record from $C0:8769 by entry, x, y, height, palette): at the script's offset (x mirrored by facing) from the
 * object; none when the list is full */
static uint32_t op26(unsigned o)
{
	SB_DECL(o, 5);
	w8(0x0000, 0);
	w8(0x0001, 0);
	unsigned x = 0x0d00;
	while (r8(x)) {
		x += 0x10;
		w8(0x0000, r8(0x0000) + 3);
		if (!cmp_minus(x, 0x0d80)) return 5;
	}
	unsigned dx = SB16(o, 1);
	if (o8(o, O_FLAGS) & 0x80) w16(x + 4, o16(o, O_X) - o16(o, 0x30) - dx);
	else w16(x + 4, o16(o, O_X) + dx + o16(o, 0x30));
	unsigned h = o16(o, 0x38) + o16(o, 0x32) + SB16(o, 3);
	if (o16(o, 0x0a) & 0x0040) h -= o16(o, 0x99);
	w16(x + 8, h);
	w16(x + 6, o16(o, O_Y) + 3);
	w8(x + 0x0a, o8(o, 0x0e) << 4);
	w8(x, 0x0b);
	unsigned i = r16(0x0000);
	const uint8_t *c = cart_run(0xc08769 + i, 3);       /* (one decode: the speed pass 7) */
	w8(x + 1, c ? c[0] : cart8(0xc08769 + i));
	w8(x + 2, c ? c[1] : cart8(0xc0876a + i));
	w8(x + 3, c ? c[2] : cart8(0xc0876b + i));
	return 5;
}

/* $08 ($8030): the sprite's offset (+30, +32) */
static uint32_t op08(unsigned o) { SB_DECL(o, 5); so16(o, 0x30, SB16(o, 1)); so16(o, 0x32, SB16(o, 3)); return 5; }
/* $09 ($8046): a second sprite (a weapon or an effect drawn with the object): set and frame (0: none), its tile
 * offset (+70), palette (+72; bit 7: the object's +0D), +08 flip bits, its offset (+6A / +6C / +6E), optional
 * boxes from its frame record at the offset */
static uint32_t op09(unsigned o)
{
	SB_DECL(o, 13);
	unsigned set = SB(o, 1);
	if (!set) {
		so8(o, 0xf9, 0); so8(o, 0xfa, 0); so8(o, 0xfb, 0);
		return 13;
	}
	gfx_set(o, set);
	frame_ptrs(o, SB(o, 2));
	unsigned c = o8(o, 0xea) + r8(0x0000);
	so8(o, 0xf6, c);
	c = o8(o, 0xeb) + r8(0x0001) + (c >> 8);
	so8(o, 0xf7, c);
	so8(o, 0xf8, o8(o, 0xec) + r8(0x0002) + (c >> 8));
	so8(o, 0xd2, r8(0x0004));
	so8(o, 0xd3, r8(0x0005));
	so8(o, 0xd4, r8(0x0006));
	unsigned a = SB(o, 3);
	w8(0x0004, a);
	so8(o, 0x70, a);
	w8(0x0005, 0);
	so8(o, 0x71, 0);
#if FF3_SNES_VIDEO
	unsigned y = dma_chunks(o, 0) + 1;
	c = o8(o, 0xf6) + (y & 0xff);
	so8(o, 0xf9, c);
	c = o8(o, 0xf7) + (y >> 8) + (c >> 8);
	so8(o, 0xfa, c);
	so8(o, 0xfb, o8(o, 0xf8) + (c >> 8));
#else
	if (*cart_ptr(o24(o, 0xf6)) != 0xff) sprite_queue_note();
	so8(o, 0xf9, set); so8(o, 0xfa, SB(o, 2)); so8(o, 0xfb, 0);   /* the CPS-2 build: the frame to draw (set, frame) */
#endif
	unsigned b = SB(o, 4);
	so8(o, 0x72, (b & 0x80) ? o8(o, 0x0d) : b);
	clr8(o + 0x08, 0xc2);
	set8(o + 0x08, SB(o, 5));
	so16(o, 0x6a, SB16(o, 6));
	so16(o, 0x6c, SB16(o, 8));
	so16(o, 0x6e, SB16(o, 10));
	if (SB(o, 12) && (o8(o, 0xd2) | o8(o, 0xd3) | o8(o, 0xd4))) {
		c = o8(o, 0xea) + o8(o, 0xd2);
		so8(o, 0xd2, c);
		c = o8(o, 0xeb) + o8(o, 0xd3) + (c >> 8);
		so8(o, 0xd3, c);
		so8(o, 0xd4, o8(o, 0xec) + o8(o, 0xd4) + (c >> 8));
		unsigned s30 = o16(o, 0x30), s32 = o16(o, 0x32);
		so16(o, 0x30, (o16(o, 0x6a) << 4) + s30);
		so16(o, 0x32, (o16(o, 0x6e) << 4) + s32);
		frame_boxes(o);
		so16(o, 0x32, s32);
		so16(o, 0x30, s30);
	}
	return 13;
}
/* $4F ($9299): +08 bit 0 */
static uint32_t op4f(unsigned o) { if (sb(o, 1)) set8(o + 0x08, 0x01); else clr8(o + 0x08, 0x01); return 2; }
/* $50 ($92B1): palette +0D: the byte, or 0 for the slot's own ($C0:92D6 by slot) */
static uint32_t op50(unsigned o)
{
	unsigned b = sb(o, 1);
	so8(o, 0x0d, b ? b : cart8(0xc092d6 + (((o >> 8) - 5) & 0xff)));
	return 2;
}

/* $C0:8512: a held object (x) shows the first frame of the script it was just given (no opcode: set, frame,
 * +05, the offset +30 / +32), its boxes (+0B bits 0-2 only) */
static void hold_frame(unsigned x)
{
	if (o8(x, 0x04) & 0x3c) {
		w8(0x0002, o8(x, 0x8a));
		w8(0x0004, o8(x, 0x8b));
		vram_slot();
		if (r8(0x0000) != 0xff) so8(x, 0x22, r8(0x0000));
	}
	gfx_set(x, sb(x, 0));
	frame_ptrs(x, sb(x, 1));
#if !FF3_SNES_VIDEO
	so8(x, 0xc9, sb(x, 0));
	so8(x, 0xca, sb(x, 1));
#endif
	unsigned c = o8(x, 0xea) + r8(0x0000);
	so8(x, 0xf6, c);
	c = o8(x, 0xeb) + r8(0x0001) + (c >> 8);
	so8(x, 0xf7, c);
	so8(x, 0xf8, o8(x, 0xec) + r8(0x0002) + (c >> 8));
	so8(x, 0xd2, r8(0x0004));
	so8(x, 0xd3, r8(0x0005));
	so8(x, 0xd4, r8(0x0006));
	so8(x, O_HEIGHT, sb(x, 2));
	so16(x, 0x30, sb16(x, 3));
	so16(x, 0x32, sb16(x, 5));
	w16(0x0004, 0);
#if FF3_SNES_VIDEO
	unsigned y = dma_chunks(x, 0) + 1;
	c = o8(x, 0xf6) + (y & 0xff);
	so8(x, 0xc9, c);
	c = o8(x, 0xf7) + (y >> 8) + (c >> 8);
	so8(x, 0xca, c);
	so8(x, 0xcb, o8(x, 0xf8) + (c >> 8));
#else
	if (*cart_ptr(o24(x, 0xf6)) != 0xff) sprite_queue_note();
#endif
	so8(x, 0x0b, 0);
	if (o8(x, 0xd2) | o8(x, 0xd3) | o8(x, 0xd4)) {
		c = o8(x, 0xea) + o8(x, 0xd2);
		so8(x, 0xd2, c);
		c = o8(x, 0xeb) + o8(x, 0xd3) + (c >> 8);
		so8(x, 0xd3, c);
		so8(x, 0xd4, o8(x, 0xec) + o8(x, 0xd4) + (c >> 8));
		frame_boxes(x);
		so8(x, 0x0b, o8(x, 0x0b) & 0x07);
	}
}

/* $1F ($8408): the object holding another (+82, a grab or a throw): the held one's offset (+7A-+7E), its
 * animation (byte 7, $FF none) shown at once, its facing (byte 8: 0 kept, 1 the same as the holder, 2 opposite,
 * 3 turned), damage (byte 9) to its health with the hold's reaction, the HUD */
static uint32_t op1f(unsigned o)
{
	SB_DECL(o, 10);
	unsigned x = o16(o, O_HOLDER);
	if (!x) return 10;
	if (cmp_minus(o, 0x0700)) w16(0x0453, o);
	so16(o, 0x7a, SB16(o, 1));
	so16(o, 0x7c, SB16(o, 3));
	so16(o, 0x7e, SB16(o, 5));
	unsigned b = SB(o, 7);
	if (b != 0xff) {
		w8(0x0000, b);
		so8(x, O_ANIM_REQ, r8(0x0000));
		anim_boxes(x);
		anim_start(x);
		clr8(x + O_FLAGS, 0x20);
		hold_frame(x);
	}
	x = o16(o, O_HOLDER);
	switch (SB(o, 8)) {
	case 0: break;
	case 1:
		w8(0x0000, o8(o, O_FLAGS) & 0x80);
		w8(x, (r8(x) & 0x7f) | r8(0x0000));
		break;
	case 2:
		w8(0x0000, (o8(o, O_FLAGS) & 0x80) ^ 0x80);
		w8(x, (r8(x) & 0x7f) | r8(0x0000));
		break;
	default:
		w8(x, r8(x) ^ 0x80);
	}
	w8(0x0000, SB(o, 9));
	w8(0x0001, 0);
	unsigned h = (r16(x + 0x58) - r16(0x0000)) & 0xFFFF;
	if (!h || (h & 0x8000)) {
		if (o8(o, 0x06) & 0x10) h = 1;                /* the hold leaves 1 */
		else {
			w8(x + 0x58, 0);
			w8(x + 0x59, 0);
			if (o8(o, 0x06) & 0x02) {
				clr8(o + 0x06, 0x02);
				so8(o, 0xc6, o8(o, 0xe7));
				so8(o, 0xc7, o8(o, 0xe8));
				so8(o, 0xc8, o8(o, 0xe9));
				return 0;
			}
			goto hud;
		}
	}
	w16(x + 0x58, h);
	so8(o, 0x50, o8(o, 0x4c));
hud:
	hud_push(o16(o, O_HOLDER), o);
	return 10;
}

/* $0C / $0D ($816D / $8185): +05 bit 7 / bit 6 on or off */
static uint32_t op0c(unsigned o) { if (sb(o, 1)) set8(o + O_HEIGHT, 0x80); else clr8(o + O_HEIGHT, 0x80); return 2; }
static uint32_t op0d(unsigned o) { if (sb(o, 1)) set8(o + O_HEIGHT, 0x40); else clr8(o + O_HEIGHT, 0x40); return 2; }
/* $20 ($85C3): shorten the hold timer (+80) by w, not below 1 */
static uint32_t op20(unsigned o)
{
	unsigned v = (o16(o, 0x80) - sb16(o, 1)) & 0xFFFF;
	if (!v || (v & 0x8000)) v = 1;
	so16(o, 0x80, v);
	return 3;
}
/* $21 ($85DD): by the direction held (toward / away from the facing): animation b1 or b2, else go on */
static uint32_t op21(unsigned o)
{
	uint32_t h = (o24(o, 0xd5) + 1) & 0xFFFFFF;
	unsigned b = long8(h), y;
	if (!(o8(o, O_FLAGS) & 0x80)) {
		if (b & 0x02) y = 2;
		else if (b & 0x01) y = 1;
		else return 3;
	} else {
		if (b & 0x02) y = 1;
		else if (b & 0x01) y = 2;
		else return 3;
	}
	so8(o, O_ANIM_REQ, sb(o, y));
	anim_boxes(o);
	anim_start(o);
	clr8(o + O_FLAGS, 0x20);
	return 0;
}
/* $22 ($8619): +06 bit 0 toggled */
static uint32_t op22(unsigned o) { so8(o, 0x06, o8(o, 0x06) ^ 0x01); return 1; }
/* $2E ($899E) / $44 ($8CC5): a script to jump to when cut short (+E7) with +06 bit 3 / bit 1 */
static uint32_t op2e(unsigned o)
{
	so8(o, 0xe7, sb(o, 1)); so8(o, 0xe8, sb(o, 2)); so8(o, 0xe9, sb(o, 3));
	set8(o + 0x06, 0x08);
	return 4;
}
static uint32_t op44(unsigned o)
{
	so8(o, 0xe7, sb(o, 1)); so8(o, 0xe8, sb(o, 2)); so8(o, 0xe9, sb(o, 3));
	set8(o + 0x06, 0x02);
	return 4;
}
/* $31 ($8A7E): the box header (+40, +42, +44: gravity, the fall's step and limit) */
static uint32_t op31(unsigned o) { so16(o, 0x40, sb16(o, 1)); so16(o, 0x42, sb16(o, 3)); so16(o, 0x44, sb16(o, 5)); return 7; }
/* $32 ($8A9A): stun (+11) */
static uint32_t op32(unsigned o) { so8(o, 0x11, sb(o, 1)); return 2; }
/* $3E ($8C27): +46 (the ease of +3A) */
static uint32_t op3e(unsigned o) { so16(o, 0x46, sb16(o, 1)); return 3; }
/* $3F ($8C37): health less the pending damage +66, not below 1 */
static uint32_t op3f(unsigned o)
{
	unsigned v = (o16(o, 0x58) - (o16(o, 0x66) & 0xff)) & 0xFFFF;
	if (!v || (v & 0x8000)) v = 1;
	so16(o, 0x58, v);
	so8(o, 0x66, 0);
	return 1;
}
/* $49 ($8E3B): points (BCD word) to this player's score */
static uint32_t op49(unsigned o)
{
	w16(0x0000, sb16(o, 1));
	w16(0x0002, 0);
	score_add(o);
	score_extend(o);
	return 3;
}
/* $4A ($8EBF): face the target (+60), the boxes of the animation reloaded */
static uint32_t op4a(unsigned o)
{
	unsigned x = o16(o, 0x60);
	if (cmp_minus(r16(x + O_X), o16(o, O_X))) set8(o + O_FLAGS, 0x80);
	else clr8(o + O_FLAGS, 0x80);
	so8(o, O_ANIM_REQ, o8(o, O_ANIM));
	anim_boxes(o);
	so8(o, O_ANIM_REQ, 0xff);
	return 1;
}

/* $27 ($8781): throw the held object (+82): its animation (b1, also +53), turned (b2), damage (b3, its attack
 * +4A / +4B against the thrower's side), points (w12, +64; the meter $9D60), launched from the thrower: across
 * by w4 through the collision step ($FFFF none), height w6, speed w8 / w10 ($FFFF none, +07 bit 3); both
 * objects' hold state cleared */
static uint32_t op27(unsigned o)
{
	SB_DECL(o, 14);
	if (!(o8(o, O_HELD) & 0x01)) return 14;
	w8(0x000c, SB(o, 2));
	w8(0x000e, SB(o, 3));
	w16(0x0010, SB16(o, 4));
	w16(0x0012, SB16(o, 6));
	w16(0x0016, SB16(o, 8));
	w16(0x0018, SB16(o, 10));
	w16(0x0014, SB16(o, 12));
	if (!(o16(o, 0x04) & 0x0003)) hold_follow(o16(o, O_HOLDER));
	unsigned a = SB(o, 1), h = o16(o, O_HOLDER);
	so8(h, O_ANIM_REQ, a);
	so8(h, O_ANIM_AFTER, a);
	so8(h, O_ANIM_CMD, 0);
	if (r8(0x000c)) so8(h, O_FLAGS, o8(h, O_FLAGS) ^ 0x80);
	clr8(h + O_STATE07, 0x02);
	so8(h, O_HELD, 0);
	for (unsigned f = 0x80; f <= 0x83; f++) so8(h, f, 0);
	for (unsigned f = 0x7a; f <= 0x7d; f++) so8(h, f, 0);
	so8(h, O_ANIM_NEXT, 0);
	so8(h, 0x50, 0);
	so8(h, O_ROOT_LEAVE, 0x3c);
	so16(h, 0x62, o);
	so16(h, 0x60, o);
	so8(h, 0x67, r8(0x000e));
	so8(h, 0x4a, r8(0x000e));
	so8(h, 0x4b, 0x3f ^ o8(o, 0x04));
	so16(h, 0x64, r16(0x0014));
	if (r16(0x0014)) meter_add(h, 5);
	so16(h, 0x38, o16(o, 0x38) + r16(0x0012));
	if (r16(0x0010) != 0xffff) {
		unsigned d = r16(0x0010);
		w16(0x0006, (o16(o, O_FLAGS) & 0x0080) ? (0x10000u - d) & 0xFFFF : d);
		w16(0x0008, 0);
		so16(h, O_X, o16(o, O_X));
		obj_move_by(h);
		so16(h, O_X, o16(h, O_X) + r16(0x0006));
		so16(h, O_Y, o16(h, O_Y) + r16(0x0008));
	}
	if ((r16(0x0016) & r16(0x0018)) != 0xffff) {
		unsigned v = r16(0x0016);
		so16(h, O_BOX_X, (o16(h, O_FLAGS) & 0x0080) ? (0x10000u - v) & 0xFFFF : v);
		so16(h, O_BOX_H, r16(0x0018));
		set8(h + O_STATE07, 0x08);
	}
	anim_boxes(h);
	anim_start(h);
	clr8(h + O_FLAGS, 0x20);
	so8(o, O_HELD, 0);
	for (unsigned f = 0x80; f <= 0x83; f++) so8(o, f, 0);
	clr8(o + O_STATE07, 0x02);
	return 14;
}

/* $4D ($8F38): drop an item (a small object): kind from the script (+B: a 24-bit table picked by +9D and the
 * random numbers, or the kind itself), its flags, place, drift and fall; +94 the slot (from $0B00) or $FFFF, which
 * jumps to the address at +12 */
static uint32_t op4d(unsigned o)
{
	SB_DECL(o, 18);
	unsigned s = small_find();
	if (!s) goto none;
	so8(o, 0xf6, SB(o, 0x0b));
	so8(o, 0xf7, SB(o, 0x0c));
	so8(o, 0xf8, SB(o, 0x0d));
	unsigned kind;
	if (!(o8(o, 0xf8) | o8(o, 0xf7))) {
		kind = o8(o, 0xf6);
		if (!kind) return 0x15;
	} else {
		w8(0x0000, o8(o, 0x9d) << 3);
		w8(0x0001, 0);
		w16(0x0000, (rng() & 0x0007) + r16(0x0000));
		kind = long8((o24(o, 0xf6) + r16(0x0000)) & 0xFFFFFF);
		if (!kind) return 0x15;
	}
	w8(0x0008, kind);
	so8(o, 0x14, 0);
	w8(0x0006, SB(o, 0x0e));
	w8(0x0007, SB(o, 0x0f));
	w8(0x0014, ((o8(o, 0x0e) << 3 | o8(o, 0x0d)) << 1));
	w8(0x0009, 0);
	w8(0x0015, (o8(o, 0x08) & 0x08) ? 0 : (o8(o, O_FLAGS) & 0x80) ? 2 : 0);
	w8(0x0016, SB(o, 0x10));
	w8(0x001a, SB(o, 0x11));
	{
		unsigned dx = SB16(o, 1), vx = SB16(o, 7);
		if (o8(o, O_FLAGS) & 0x80) {
			w16(0x000a, o16(o, O_X) - dx);
			w16(0x0010, 0x10000u - vx);
		} else {
			w16(0x000a, o16(o, O_X) + dx);
			w16(0x0010, vx);
		}
	}
	w16(0x000c, o16(o, O_Y) + SB16(o, 3));
	w16(0x000e, o16(o, 0x38) + SB16(o, 5));
	w16(0x0012, SB16(o, 9));
	w16(0x0018, o);
	w16(0x001c, o16(o, 0x5c));
	small_create(s);
	if (r16(0x0000) == 0xffff) goto none;
	so16(o, 0x94, r16(0x0000) - 0x0b00);
	return 0x15;
none:
	so16(o, 0x94, 0xffff);
	return jump_at(o, 0x12);
}

/* $4E ($904D): the item the player touched (+13: its index into the slot table $C0:91F1) taken: the slot freed with
 * its VRAM; kinds below 5 are weapons (held: +14, a small object made again where the player stands for the one
 * dropped, then animation +14's entry of the script), $18 an extra life, $19 +20 = $258, the rest food (points and
 * health from $C0:9201, 8 bytes a kind); a message into the player's queue (+86, +88 / +89) */
static uint32_t op4e(unsigned o)
{
	unsigned i = o8(o, 0x13);
	if (!i) return 5;
	unsigned x = cart16(0xc091f1 + ((i - 1) & 0xFF) * 2);
	unsigned kind = r8(x);
	if (!kind) return 5;
	w8(0x0000, kind);
	so8(o, 0x13, 0);
	w8(x, 0);
	unsigned id = r8(x + 0x2a), y;
	for (y = 0; y < 0x10; y += 2)
		if (r8(0x0c80 + y) == id) break;
	if (y >= 0x10) return 5;
	w8(0x0c80 + y, 0);
	w8(0x0c81 + y, 0);
	if (cmp_minus8(r8(0x0000), 0x05)) {           /* a weapon */
		unsigned k = r8(0x0000);
		if (o8(o, 0x14)) {                         /* drop the one held */
			w8(0x0008, o8(o, 0x14));
			w8(0x0009, 0);
			w8(0x0006, 0x01);
			w8(0x0007, 0x10);
			w16(0x000a, o16(o, O_X));
			w16(0x000c, o16(o, O_Y));
			w16(0x000e, 0);
			w16(0x0010, 0);
			w16(0x0012, 0);
			w8(0x0014, o8(o, 0x0e) << 4);
			w8(0x0015, 0); w8(0x0016, 0); w8(0x0018, 0); w8(0x0019, 0);
			w8(0x001a, 0); w8(0x001c, 0); w8(0x001d, 0);
			small_create(x);
		}
		so8(o, 0x14, k);
		unsigned q = (o8(o, 0x88) + 1) & 0x0f;
		if (q != o8(o, 0x89)) {
			so8(o, 0x88, q);
			unsigned e = q * 8 + o16(o, 0x86);
			w16(e + 2, 1);
			w16(e + 4, 0);
			w8(e, 0x78);
			w8(e + 1, 0x22);
			w8(e + 6, o8(o, 0x14));
		}
		so8(o, O_ANIM_REQ, sb(o, o8(o, 0x14)));
		anim_boxes(o);
		anim_start(o);
		clr8(o + O_FLAGS, 0x20);
		return 0;
	}
	w8(0x0004, r8(0x0000));
	if (r8(0x0004) == 0x18) {                      /* an extra life */
		so8(o, 0x15, o8(o, 0x15) + 1);
		w16(0x0000, 0x0017);
		sfx_push();
		w8(0x0002, 0x22);
	} else if (r8(0x0004) == 0x19) {
		so16(o, 0x20, 0x0258);
		w16(0x0000, 0x001d);
		sfx_push();
		w8(0x0002, 0x22);
	} else {                                       /* food: points and health */
		w16(0x0000, 0x001d);
		sfx_push();
		unsigned t = ((r8(0x0004) - 5) & 0xFF) * 8;
		w16(0x0002, cart16(0xc09201 + t));
		w16(0x0000, cart16(0xc09203 + t));
		score_add(o);
		score_extend(o);
		unsigned h = (cart16(0xc09205 + t) + o16(o, 0x58)) & 0xFFFF;
		if (!cmp_minus(h, 0x0047)) h = 0x0047;
		so16(o, 0x58, h);
		w16(0x0002, cart16(0xc09207 + t) + 0x0020);
	}
	unsigned q = (o8(o, 0x88) + 1) & 0x0f;
	if (q != o8(o, 0x89)) {
		so8(o, 0x88, q);
		unsigned e = q * 8 + o16(o, 0x86);
		w16(e + 2, 1);
		w16(e + 4, 0);
		w8(e, 0x78);
		w8(e + 1, r8(0x0002));
		w8(e + 6, r8(0x0004));
	}
	return 5;
}

/* $51 ($92DC): throw the weapon held (+14) as a small object: place and speed from the script, the thrower's side
 * (+0E) as its palette */
static uint32_t op51(unsigned o)
{
	if (!o8(o, 0x14)) return 9;
	unsigned s = small_find();
	if (!s) { so8(o, 0x14, 0); return 9; }
	w8(0x0008, o8(o, 0x14));
	w8(0x0006, 0x02);
	w8(0x0007, (rng() & 0x03) ? 0x10 : 0x18);
	w8(0x0009, 0);
	{
		unsigned dx = sb16(o, 1), vx = sb16(o, 5);
		if (o8(o, O_FLAGS) & 0x80) {
			w16(0x000a, o16(o, O_X) - dx);
			w16(0x0010, 0x10000u - vx);
		} else {
			w16(0x000a, o16(o, O_X) + dx);
			w16(0x0010, vx);
		}
	}
	w16(0x000c, o16(o, O_Y));
	w16(0x000e, o16(o, 0x38) + sb16(o, 3));
	w16(0x0012, sb16(o, 7));
	w16(0x0018, o);
	w16(0x0014, 0);
	w16(0x0014, o16(o, 0x0e) << 4);
	w16(0x0015, 0);
	w16(0x0016, 0);
	w16(0x001a, 0);
	w16(0x001c, 0);
	w16(0x001d, 0);                                /* (16-bit: $1E's low byte too) */
	small_create(s);
	so8(o, 0x14, 0);
	return 9;
}

/* $6B ($9ADB): jump by the weapon held (+14, 1-4) to the n-th 24-bit address after the op, else step over them */
static uint32_t op6b(unsigned o)
{
	unsigned a = o8(o, 0x14);
	if (!a || !cmp_minus8(a, 0x05)) return 0x0d;
	w8(0x1e86, a - 1);
	return jump_at(o, (a - 1) * 3 + 1);
}

/* $6D ($9B29): +00 bit 4 */
static uint32_t op6d(unsigned o) { oset(o, O_FLAGS, 0x10); return 1; }

/* $7B ($9CD8): +B2 bit 5 from the script byte */
static uint32_t op7b(unsigned o)
{
	if (sb(o, 1)) oset(o, 0xb2, 0x20);
	else oclr(o, 0xb2, 0x20);
	return 2;
}

/* $10 ($81E1): +3E from the script, +07 bit 3 (keep it) */
static uint32_t op10(unsigned o)
{
	so16(o, O_BOX_H, sb16(o, 1));
	oset(o, O_STATE07, 0x08);
	return 3;
}

/* $2F ($89BA): grab an enemy in reach (on the ground; reach / depth from the script, $C0:6920): both hold states
 * set (+80 = $F0), the enemy's animation from the script (+6 from the front, +8 from behind) and o's (+5 / +7) */
static uint32_t op2f(unsigned o)
{
	if (o16(o, 0x38)) return 9;
	w16(0x0000, sb16(o, 1));
	w16(0x0002, sb16(o, 3));
	unsigned x;
	for (x = 0x0700; x <= 0x0a00; x += 0x100)
		if (grab_reach(o, x)) break;
	if (x > 0x0a00) return 9;
	unsigned y = ((r8(x) ^ o8(o, O_FLAGS)) & 0x80) ? 5 : 7;
	so16(o, O_HOLDER, x);
	so8(o, O_HOLD_TIMER, 0xf0);
	oset(o, O_HELD, 0x01);
	w16(x + O_HOLDER, o);
	w8(0x0000, sb(o, y + 1));
	so8(x, O_ANIM_REQ, r8(0x0000));
	anim_boxes(x);
	anim_start(x);
	clr8(x + O_FLAGS, 0x20);
	set8(x + O_HELD, 0x02);
	so8(o, O_ANIM_REQ, sb(o, y));
	so8(o, O_ANIM, sb(o, y));
	anim_boxes(o);
	anim_start(o);
	clr8(o + O_FLAGS, 0x20);
	return 0;
}

/* $43 ($8CB6): $0420 from the script */
static uint32_t op43(unsigned o) { w8(0x0420, sb(o, 1)); return 2; }

/* $45 ($8CE1): +07 bit 7 on / off */
static uint32_t op45(unsigned o) { if (sb(o, 1)) set8(o + O_STATE07, 0x80); else clr8(o + O_STATE07, 0x80); return 2; }
/* $53 ($93A5): $041B bit 4 on / off (the stage's enemies held back) */
static uint32_t op53(unsigned o) { if (sb(o, 1)) set8(0x041b, 0x10); else clr8(0x041b, 0x10); return 2; }
/* $65 ($9A27): a byte into +97 + n */
static uint32_t op65(unsigned o) { so8(o, 0x97 + sb(o, 1), sb(o, 2)); return 3; }
/* $72 ($9BBD): the slow motion ($0470 frames, the main loop's): 0 stops it; else only while o's health is 0 */
static uint32_t op72(unsigned o)
{
	unsigned n = sb16(o, 1);
	if (!n) w16(0x0470, 0);
	else if (!o16(o, 0x58)) w16(0x0470, n);
	return 3;
}
/* $2C ($890D): the screen's pause / flash ($0472 bits 2-5, by $0474's object for $0473 frames): 0 ends it; $FF the
 * boss down (the stage's other enemies' health to 0, $041B = 8); else n frames (1: 0) */
static uint32_t op2c(unsigned o)
{
	if (sb(o, 1)) {                                    /* $8916: the other pause ($0472 bits 0, 1, 7) */
		unsigned n = sb(o, 2);
		if (n) { w8(0x0473, n); set8(0x0472, 0x83); w16(0x0474, o); }
		else clr8(0x0472, 0x83);
		return 3;
	}
	unsigned b = sb(o, 2);
	if (!b) { clr8(0x0472, 0x3c); return 3; }           /* $897C */
	if (b != 0xff) {                                   /* $8964 */
		w8(0x0473, b == 1 ? 0 : b);
		w16(0x0474, o);
		set8(0x0472, 0x3c);
		return 3;
	}
	w8(0x041b, 0x08);
	w8(0x0472, 0x3c);
	w16(0x0474, o);
	w16(0x0758, 0); w16(0x0858, 0); w16(0x0958, 0); w16(0x0a58, 0);
	w8(0x0473, 0);
	set8(0x0472, 0x3c);
	return 3;
}
/* $C0:EB4D: x / d signed (the SNES divider: x / 0 = $FFFF) */
static unsigned sdiv(unsigned x, unsigned d)
{
	x &= 0xFFFF;
	if (!x) return 0;
	if (!(x & 0x8000)) return d ? x / d : 0xFFFF;
	unsigned q = d ? ((0x10000 - x) & 0xFFFF) / d : 0xFFFF;
	return (0x10000 - q) & 0xFFFF;
}
/* $69 ($9A83): speeds to reach a point in n frames: +3A = (word 2 - x) / n, +3C = (word 4 - depth) / n (n byte 1;
 * the test is on bytes 1-2); facing the way unless +B2 bit 4 */
static uint32_t op69(unsigned o)
{
	if (!sb16(o, 1)) return 6;
	unsigned d = sb(o, 1);
	unsigned q = sdiv(sb16(o, 2) - o16(o, O_X), d);
	if (!(o8(o, 0xb2) & 0x10)) {
		if (q & 0x8000) set8(o + 0x00, 0x80);
		else clr8(o + 0x00, 0x80);
	}
	so16(o, 0x3a, q);
	so16(o, 0x3c, sdiv(sb16(o, 4) - o16(o, O_Y), d));
	return 6;
}
/* $6F ($9B42): +B2 bit 2 */
static uint32_t op6f(unsigned o) { if (sb(o, 1)) set8(o + 0xb2, 0x04); else clr8(o + 0xb2, 0x04); return 2; }
/* $7C ($9CF0): +B2 bit 6 */
static uint32_t op7c(unsigned o) { if (sb(o, 1)) set8(o + 0xb2, 0x40); else clr8(o + 0xb2, 0x40); return 2; }
/* $5B ($97F3): +1E = the script's word */
static uint32_t op5b(unsigned o) { so16(o, 0x1e, sb16(o, 1)); return 3; }
/* $5C ($9803): +0E = the script's byte */
static uint32_t op5c(unsigned o) { so8(o, 0x0e, sb(o, 1)); return 2; }
/* $5A ($97D7): +E7-E9 = the script's 3 bytes (a 24-bit pointer), +06 bit 2 */
static uint32_t op5a(unsigned o)
{
	so8(o, 0xe7, sb(o, 1)); so8(o, 0xe8, sb(o, 2)); so8(o, 0xe9, sb(o, 3));
	set8(o + 0x06, 0x04);
	return 4;
}
/* $58 ($9783): +08 bit 2 set (byte nonzero) or cleared */
static uint32_t op58(unsigned o)
{
	if (sb(o, 1)) set8(o + 0x08, 0x04);
	else clr8(o + 0x08, 0x04);
	return 2;
}
/* $36 ($8AD9): +06 bit 4 set (byte nonzero) or cleared */
static uint32_t op36(unsigned o)
{
	if (sb(o, 1)) set8(o + 0x06, 0x10);
	else clr8(o + 0x06, 0x10);
	return 2;
}
/* $42 ($8C9E): $0428 = the script's word; nonzero also sets $042A */
static uint32_t op42(unsigned o)
{
	unsigned v = sb16(o, 1);
	w16(0x0428, v);
	if (v) w8(0x042a, 1);
	return 3;
}
/* $4B ($8EE4): $041F = the object's +04 (with its partner's [+82] +04) ^ $3F when the script's byte is set, else 0 */
static uint32_t op4b(unsigned o)
{
	if (sb(o, 1)) {
		unsigned a = o8(o, 0x04), x = o16(o, 0x82);
		if (x) a |= r8(x + 0x04);
		w8(0x041f, (a ^ 0x3f) & 0xff);
	} else
		w8(0x041f, 0);
	return 2;
}
/* $66 ($9A3E): a loop: counter +97 + n (the script's byte) not 0: one less and jump to the address at byte 2;
 * else go on (5 bytes) */
static uint32_t op66(unsigned o)
{
	unsigned c = 0x97 + sb(o, 1);
	if (o8(o, c)) { so8(o, c, o8(o, c) - 1); return jump_at(o, 2); }
	return 5;
}
/* $41 ($8C8A): +16 = $03AD - the script's word */
static uint32_t op41(unsigned o) { so16(o, 0x16, (0x03ad - sb16(o, 1)) & 0xFFFF); return 3; }
/* $29 ($88DF): +20 from the script (a word) */
static uint32_t op29(unsigned o) { so16(o, 0x20, sb16(o, 1)); return 3; }
/* $25 ($869E): a player down: a life spent (unless $046F bit 0) and the health refill (+07 bit 5); with no life
 * left the slot leaves (+00 = 0; a player slot, +04 bits 0-1, gets +92 = 1: its continue) and the script ends */
static uint32_t op25(unsigned o)
{
	if (!(r8(0x046f) & 0x01)) {
		if (!o8(o, 0x15)) {                       /* $86B7 */
			so8(o, 0x00, 0);
			if (o8(o, 0x04) & 0x03) so8(o, 0x92, 1);
			return 0;
		}
		so8(o, 0x15, o8(o, 0x15) - 1);
	}
	set8(o + 0x07, 0x20);
	return 1;
}
/* $47 ($8D89): the stage clock back to 99 after a player's loss (unless $046F bit 0) */
static uint32_t op47(unsigned o)
{
	(void)o;
	if (!(r8(0x046f) & 0x01)) { w8(0x0405, 0x63); w8(0x0404, 0); }
	return 1;
}
/* $63 ($9919): a jump's speeds toward the target (+A5): its x / y distance over the script's frame count d,
 * kept within the script's limits (+3A from +2, +3C from +4; a negative limit is a fixed speed, its sign by the
 * facing (+00 bit 7) across and by the target's side in depth); across only the way it faces (else 0) */
static unsigned neg(unsigned v) { return (0x10000 - v) & 0xFFFF; }
static unsigned capped(unsigned q, unsigned lim)       /* q within +/- lim (lim >= 0) */
{
	if (q & 0x8000) return cmp_minus(neg(q), lim) ? q : neg(lim);
	return cmp_minus(q, lim) ? q : lim;
}
static uint32_t op63(unsigned o)
{
	unsigned t = o16(o, 0xa5);
	if (!t) return 6;                                  /* no target: the speeds as they are */
	unsigned d = sb(o, 1);
	unsigned lim = sb16(o, 2), v;
	int left = (o16(o, 0x00) & 0x0080) != 0;
	if (lim & 0x8000) v = left ? lim : neg(lim);
	else {
		unsigned q = sdiv(r16(t + 0x34) - o16(o, 0x34), d);
		v = ((q & 0x8000) != 0) == left ? capped(q, lim) : 0;
	}
	so16(o, 0x3a, v);
	lim = sb16(o, 4);
	unsigned dy = (r16(t + 0x36) - o16(o, 0x36)) & 0xFFFF;
	if (lim & 0x8000) v = (dy & 0x8000) ? lim : neg(lim);
	else v = capped(sdiv(dy, d), lim);
	so16(o, 0x3c, v);
	return 6;
}

/* $1B ($832A): the animation at script byte 1 when the object at +82 faces the other way (+00 bit 7), else at byte 2
 * (unverified: met on CPS-2 only) */
static uint32_t op1b(unsigned o)
{
	unsigned x = o16(o, 0x82);
	so8(o, O_ANIM_REQ, sb(o, ((r8(x) ^ o8(o, 0x00)) & 0x80) ? 1 : 2));
	anim_boxes(o);
	anim_start(o);
	clr8(o + O_FLAGS, 0x20);
	return 0;
}
/* $33 ($8AA8): +07 bit 2 on (unverified: met on CPS-2 only) */
static uint32_t op33(unsigned o) { set8(o + O_STATE07, 0x04); return 1; }
/* $39 ($8B81): +06 bit 5 on (unverified: met on CPS-2 only) */
static uint32_t op39(unsigned o) { set8(o + 0x06, 0x20); return 1; }
/* $16 ($8245): the second sprite's offsets +6A / +6C / +6E (unverified: met on CPS-2 only) */
static uint32_t op16(unsigned o)
{
	so16(o, 0x6a, sb16(o, 1));
	so16(o, 0x6c, sb16(o, 3));
	so16(o, 0x6e, sb16(o, 5));
	return 7;
}

/* The ops no recording met (docs/m2.md "M2 remainder"; tools/rom/ff3_anim.py lists every script that uses one). */
/* $00 ($7C33): the table's entry 0 is the interpreter's error text ("Seqence Command Un-..."): its first bytes run as
 * BRK, whose vector ($FE37) is BRA to itself: the cart hangs, as for an op >= $7D. No script has it. */
static uint32_t op00(unsigned o) { (void)o; not_ported(0xc07c33); return 0; }
/* $0B ($8166) / $2B ($8906) / $3B ($8BAD): nothing, 2 / 1 / 6 bytes (no script has them) */
static uint32_t op0b(unsigned o) { (void)o; return 2; }
static uint32_t op2b(unsigned o) { (void)o; return 1; }
static uint32_t op3b(unsigned o) { (void)o; return 6; }
/* $3A ($8B8C): unless +09 bit 0, the animation at byte 1 (no script has it) */
static uint32_t op3a(unsigned o)
{
	if (o8(o, 0x09) & 0x01) return 2;
	so8(o, O_ANIM_REQ, sb(o, 1));
	anim_boxes(o);
	anim_start(o);
	clr8(o + O_FLAGS, 0x20);
	return 0;
}
/* $46 ($8CF9): the held object's offsets (+74 / +76 / +78, +0C bit 2 while any is set) and its facing (byte 8, as
 * op $1F's); Haggar's animation $D0 (his super from a hold). Byte 7 other than $FF would start an animation with D
 * left at (A's high byte) << 8 | $8C (the dispatch's X): a cart bug no script reaches (both uses have $FF). */
static uint32_t op46(unsigned o)
{
	so16(o, 0x74, sb16(o, 1));
	so16(o, 0x76, sb16(o, 3));
	so16(o, 0x78, sb16(o, 5));
	if (!(o16(o, 0x74) | o16(o, 0x76) | o16(o, 0x78))) {
		clr8(o + 0x0c, 0x04);
		return 9;
	}
	set8(o + 0x0c, 0x04);
	if (sb(o, 7) != 0xff) not_ported(0xc08d2c);
	unsigned x = o16(o, O_HOLDER);
	switch (sb(o, 8)) {
	case 0: break;
	case 1:
		w8(0x0000, o8(o, O_FLAGS) & 0x80);
		w8(x, (r8(x) & 0x7f) | r8(0x0000));
		break;
	case 2:
		w8(0x0000, (o8(o, O_FLAGS) & 0x80) ^ 0x80);
		w8(x, (r8(x) & 0x7f) | r8(0x0000));
		break;
	default:
		w8(x, r8(x) ^ 0x80);
	}
	return 9;
}
/* $4C ($8F05): unless +09 bit 1, the script goes on at bytes 1-3 (no script has it) */
static uint32_t op4c(unsigned o) { return (o8(o, 0x09) & 0x02) ? 4 : jump_at(o, 1); }
/* $60 ($9880): +BA-+BC from bytes 1-3, +09 bit 6 on; 3 bytes (sic: the 65816 steps over 3) (no script has it) */
static uint32_t op60(unsigned o)
{
	so8(o, 0xba, sb(o, 1));
	so8(o, 0xbb, sb(o, 2));
	so8(o, 0xbc, sb(o, 3));
	set8(o + 0x09, 0x40);
	return 3;
}
/* $6E ($9B34): +1D (not grabbed while it counts) from byte 1: every fighter's animation 1 */
static uint32_t op6e(unsigned o) { so8(o, 0x1d, sb(o, 1)); return 2; }
/* $78 ($9CA2): $041B bit 1 (the stage clock held) from byte 1: id $29's end (area $12), id $2C's hit (area $23) */
static uint32_t op78(unsigned o)
{
	if (sb(o, 1)) set8(0x041b, 0x02);
	else clr8(0x041b, 0x02);
	return 2;
}
/* $7A ($9CCB): sound command 8 (the music fades out) (no script has it) */
static uint32_t op7a(unsigned o) { (void)o; snd_command(0x08, 0); return 1; }

/* the opcodes' ports by number (a table: the compare chain a switch makes without jump tables cost each op's
 * dispatch; 0: not ported) */
/* (256 entries, those past $7C none: script_ops' 68000 loop indexes it by any op byte; the C tests op * 2 >= $FA
 * first, as the 65816 code) */
static const Op op_table[0x100] = {
	[0x01] = op01, [0x02] = op02, [0x03] = op03, [0x04] = op04, [0x05] = op05, [0x06] = op06, [0x07] = op07,
	[0x08] = op08, [0x09] = op09, [0x0a] = op0a, [0x0c] = op0c, [0x0d] = op0d, [0x0e] = op0e, [0x0f] = op0f,
	[0x10] = op10, [0x11] = op11, [0x12] = op12, [0x13] = op13, [0x14] = op14, [0x15] = op15, [0x16] = op16,
	[0x17] = op17, [0x18] = op18, [0x19] = op19, [0x1a] = op1a, [0x1b] = op1b, [0x1c] = op1c, [0x1d] = op1d,
	[0x1e] = op1e, [0x1f] = op1f, [0x20] = op20, [0x21] = op21, [0x22] = op22, [0x23] = op23, [0x24] = op24,
	[0x25] = op25, [0x26] = op26, [0x27] = op27, [0x28] = op28, [0x29] = op29, [0x2a] = op2a, [0x2c] = op2c,
	[0x2d] = op2d, [0x2e] = op2e, [0x2f] = op2f, [0x30] = op30, [0x31] = op31, [0x32] = op32, [0x33] = op33,
	[0x34] = op34, [0x35] = op35, [0x36] = op36, [0x37] = op37, [0x38] = op38, [0x39] = op39, [0x3c] = op3c,
	[0x3d] = op3d, [0x3e] = op3e, [0x3f] = op3f, [0x40] = op40, [0x41] = op41, [0x42] = op42, [0x43] = op43,
	[0x44] = op44, [0x45] = op45, [0x47] = op47, [0x48] = op48, [0x49] = op49, [0x4a] = op4a, [0x4b] = op4b,
	[0x4d] = op4d, [0x4e] = op4e, [0x4f] = op4f, [0x50] = op50, [0x51] = op51, [0x52] = op52, [0x53] = op53,
	[0x54] = op54, [0x55] = op55, [0x56] = op56, [0x57] = op57, [0x58] = op58, [0x59] = op59, [0x5a] = op5a,
	[0x5b] = op5b, [0x5c] = op5c, [0x5d] = op70, [0x5e] = op5e, [0x5f] = op5f, [0x61] = op61, [0x62] = op62,
	[0x63] = op63, [0x64] = op64, [0x65] = op65, [0x66] = op66, [0x67] = op67, [0x68] = op68, [0x69] = op69,
	[0x6a] = op6a, [0x6b] = op6b, [0x6c] = op6c, [0x6d] = op6d, [0x6f] = op6f, [0x70] = op70, [0x71] = op71,
	[0x72] = op72, [0x73] = op73, [0x74] = op74, [0x75] = op75, [0x76] = op76, [0x77] = op77, [0x79] = op79,
	[0x7b] = op7b, [0x7c] = op7c,
	/* the ops no recording met (docs/m2.md "M2 remainder") */
	[0x00] = op00, [0x0b] = op0b, [0x2b] = op2b, [0x3a] = op3a, [0x3b] = op3b, [0x46] = op46, [0x4c] = op4c,
	[0x60] = op60, [0x6e] = op6e, [0x78] = op78, [0x7a] = op7a
};
static __attribute__((unused)) Op op_of(unsigned op) { return op < sizeof op_table / sizeof op_table[0] ? op_table[op] : 0; }

/* $C0:7AEA: one slice of an object's script task, from the resume point the scheduler returns to. Most slices
 * resume in the frame wait ($7D0F) and wait on: that path first, before the call that saves the op loop's
 * registers */
static uint32_t __attribute__((noinline)) script_slice(unsigned o, uint32_t resume);
static uint32_t __attribute__((noinline)) script_ops(unsigned o, uint32_t r);
uint32_t anim_script_task(uint32_t resume)
{
	unsigned o = task_obj();
	if (resume == 0xc07d0f) {
		int k = frame_over(o);
		if (k == 0) return frame_wait(o);
		return script_ops(o, k == 1 ? 5 : 0);
	}
	return script_slice(o, resume);
}
static uint32_t __attribute__((noinline)) script_slice(unsigned o, uint32_t resume)
{
	uint32_t r;
	switch (resume) {
	case 0xc07aea: case 0xc07b14: case 0xc07b20: r = 0; break;   /* the task's start, its loop top */
	case 0xc07d0f: {
		int k = frame_over(o);
		r = k == 0 ? frame_wait(o) : k == 1 ? 5 : 0;
		break;
	}
	case 0xc0814a: {                              /* op $0A's wait */
		int k = frame_over(o);
		r = k == 0 ? wait_frame(o) : k == 1 ? 2 : 0;
		break;
	}
	case 0xc08bcd: r = op3c_resume(o); break;   /* op $3C's wait */
	case 0xc097bc: r = op59_resume(o); break;   /* op $59's wait */
	default: not_ported(resume); return 0;
	}
	return script_ops(o, r);
}
/* the op loop from r (a yield point: return it; else the bytes to step over) */
#if NATIVE_WORDS && defined(__mc68000__) && !defined(SCRIPT_C)
/* (the speed pass 7: the loop in 68000, ~470 -> ~300 cycles an op: the pointer, its step and the op's byte in
 * registers, the op's call from the table; a hit's frame runs ~35 ops. The loop's values in d6-d7 / a4-a5, which
 * the ops keep (build_game.sh's -fcall-used flags: d0-d5 / a0-a3 theirs); its rare paths are the C's: a byte not
 * in the cart (long8), an op past the table or without a port (not_ported)) */
static unsigned __attribute__((noinline, used)) script_byte(uint32_t a) { return long8(a); }
static void __attribute__((noinline, used, noreturn)) script_bad(unsigned op)
{
	if (op * 2 >= 0xfa) not_ported(0xc07c33);        /* "Sequence Command Un-..." */
	not_ported(cart16(0xc07b39 + op * 2) | 0xc00000);
	for (;;) ;
}
static uint32_t __attribute__((noinline)) script_ops(unsigned o, uint32_t r)
{
	register unsigned ro asm("d6") = o;
	register uint32_t rr asm("d7") = r;
	register uint8_t *sl asm("a4") = slot_at(o);
	register const Op *tab asm("a5") = op_table;
	__asm__ volatile(
		"	cmp.l #0xc00000,%[r]\n"
		"	jcc 9f\n"
		"1:	moveq #0,%%d0\n"                       /* a = +C6-+C8 (the byte +C8 at +C9: RAM_XOR) */
		"	move.b 0xc9(%[s]),%%d0\n"
		"	swap %%d0\n"
		"	move.w 0xc6(%[s]),%%d0\n"
		"	tst.l %[r]\n"
		"	beq.s 2f\n"
		"	add.l %[r],%%d0\n"                       /* ($7AF5: + r, 24 bits, back to the slot) */
		"	and.l #0xffffff,%%d0\n"
		"	move.w %%d0,0xc6(%[s])\n"
		"	swap %%d0\n"
		"	move.b %%d0,0xc9(%[s])\n"
		"	swap %%d0\n"
		"2:	btst #0,1(%[s])\n"                       /* +00 bit 0 */
		"	jeq 7f\n"
		"	btst #1,13(%[s])\n"                      /* +0C bit 1 */
		"	jne 8f\n"
		"	move.l %%d0,%%d1\n"                      /* the op: a cart byte (bank $C0 on), else long8 */
		"	swap %%d1\n"
		"	cmp.w #0xc0,%%d1\n"
		"	jcs 5f\n"
		"	and.w #0x3f,%%d1\n"
		"	add.w %%d1,%%d1\n"
		"	add.w %%d1,%%d1\n"
		"	lea %c[bb],%%a1\n"
		"	move.l (%%a1,%%d1.w),%%a1\n"
		"	clr.w %%d1\n"
		"	swap %%d1\n"
		"	moveq #0,%%d0\n"
		"	move.b (%%a1,%%d1.l),%%d0\n"
		"3:	move.l %%d0,%%d2\n"                      /* (the op kept for script_bad) */
		"	add.w %%d0,%%d0\n"                      /* (an op past $7C has no port either: script_bad) */
		"	add.w %%d0,%%d0\n"
		"	move.l (%[tab],%%d0.w),%%d0\n"
		"	jeq 6f\n"
		"	move.l %%d0,%%a0\n"
		"	move.l %[o],-(%%sp)\n"
		"	jsr (%%a0)\n"
		"	addq.l #4,%%sp\n"
		"	move.l %%d0,%[r]\n"
		"	cmp.l #0xc00000,%[r]\n"
		"	jcs 1b\n"
		"	bra.s 9f\n"
		"5:	move.l %%d0,-(%%sp)\n"
		"	jsr %c[lb]\n"
		"	addq.l #4,%%sp\n"
		"	bra.s 3b\n"
		"6:	move.l %%d2,-(%%sp)\n"                   /* (op in d2) */
		"	jsr %c[bad]\n"
		"7:	move.l #0xc07b14,%[r]\n"                 /* $7B08 */
		"	bra.s 9f\n"
		"8:	move.l #0xc07b20,%[r]\n"
		"9:\n"
		: [r] "+d"(rr)
		: [o] "d"(ro), [s] "a"(sl), [tab] "a"(tab), [bb] "i"(bank_base), [lb] "i"(script_byte), [bad] "i"(script_bad)
		: "d0", "d1", "d2", "d3", "d4", "d5", "a0", "a1", "a2", "a3", "cc", "memory");
	return rr;
}
#else
static uint32_t __attribute__((noinline)) script_ops(unsigned o, uint32_t r)
{
	for (;;) {
		if (r >= 0xc00000) return r;
		uint32_t a = o24(o, O_SCRIPT);
		if (r) {                                  /* $7AF5: step over r bytes (the 65816's 8-bit adds with carry: the
			                                       * 24-bit pointer + r; the speed pass 5: as one add) */
			a = (a + r) & 0xFFFFFF;
			so16(o, O_SCRIPT, a);
			so8(o, O_SCRIPT + 2, a >> 16);
		}
		if (!(o8(o, O_FLAGS) & 0x01)) return 0xc07b14;   /* $7B08 */
		if (o8(o, O_HELD) & 0x02) return 0xc07b20;
		unsigned op = long8(a);                   /* (sb(o, 0)) */
		if (op * 2 >= 0xfa) not_ported(0xc07c33);         /* "Sequence Command Un-..." */
		Op f = op_of(op);
		if (!f) not_ported(cart16(0xc07b39 + op * 2) | 0xc00000);
		r = f(o);
	}
}
#endif

#if defined(FBOX_TEST) && NATIVE_WORDS && defined(__mc68000__) && !defined(FBOX_C)
/* (a test build: frame_boxes' 68000 against its C on random slots: the box lists at random cart places, the array at a
 * random even base in the work RAM, both mirror states; the array's 1 KB, $0000-$0003 and the slot after each; checks /
 * misses at $FFF8F4 / $FFF8F6) */
void fbox_test(void)
{
	uint32_t x = 31415926u;
	static const unsigned o = 0x0800;
	uint8_t keep[0x400], after[0x400], sl[0x100], sa[0x100], sc[4], sca[4];
	for (unsigned n = 0; n < 3000; n++) {
		for (unsigned k = 0; k < 0x100; k++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; ram[o + k] = (uint8_t)x; }
		x ^= x << 13; x ^= x >> 17; x ^= x << 5;
		unsigned base = 0x1000 + (x & 0x5ffe);               /* (even, 0x1000-0x6ffe: below the slots' end 0x8000 - 0x400) */
		so16(o, 0xbd, base);
		so8(o, 0xbf, 0x7e);
		so16(o, 0xd2, x >> 16);
		so8(o, 0xd4, 0xc0 + (x >> 8 & 0x3f));
		for (unsigned k = 0; k < 0x400; k++) keep[k] = ram[base + k];
		for (unsigned k = 0; k < 0x100; k++) sl[k] = ram[o + k];
		for (unsigned k = 0; k < 4; k++) sc[k] = ram[k];
		fbox_force_c = 0;
		frame_boxes(o);
		for (unsigned k = 0; k < 0x400; k++) { after[k] = ram[base + k]; ram[base + k] = keep[k]; }
		for (unsigned k = 0; k < 0x100; k++) { sa[k] = ram[o + k]; ram[o + k] = sl[k]; }
		for (unsigned k = 0; k < 4; k++) { sca[k] = ram[k]; ram[k] = sc[k]; }
		fbox_force_c = 1;
		frame_boxes(o);
		unsigned bad = 0;
		for (unsigned k = 0; k < 0x400; k++) bad |= after[k] != ram[base + k];
		for (unsigned k = 0; k < 0x100; k++) bad |= sa[k] != ram[o + k];
		for (unsigned k = 0; k < 4; k++) bad |= sca[k] != ram[k];
		for (unsigned k = 0; k < 0x400; k++) ram[base + k] = keep[k];
		if (bad) (*(volatile uint16_t *)0xFFF8F6)++;
		(*(volatile uint16_t *)0xFFF8F4)++;
	}
	fbox_force_c = 0;
	for (unsigned k = 0; k < 0x100; k++) ram[o + k] = 0;
}
#endif
