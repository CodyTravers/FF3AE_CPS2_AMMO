/* The stage's breakable scenery and floor triggers ($C0:BBCC, a task): at an area's start the area's table
 * (pointer $0FAF, from the area header) is loaded: the item table's pointer into $0FB2 and up to 8 entries of 8
 * bytes into $0F60 (+0 a BG patch, +2 / +4 its VRAM address and size, +5 / +6 the x range (in 128 px) in which it
 * counts, +7 a sound effect; a negative first word ends the list). Then each frame it waits for $0FA3 = n (set by
 * the ground check $C0:AB26 when an object stands on trigger tile $80 + n, or by an AI-script op): when the BG
 * queues are free, entry n's patch goes to the SNES main loop ($0FA7 / $0FA9 / $0FAB, sent by $C0:BE9C), the
 * entry is used up, its sound plays, the item table's entry n drops its pieces as small objects ($C0:BCC5), and
 * the object that set it off ($0FA4) gets a hit stop. */
#include "scenery.h"
#include "mem.h"
#include "obj.h"
#include "small.h"
#include "sys.h"

static unsigned lw(uint32_t p, unsigned y) { return long16((p + y) & 0xFFFFFF); }
static unsigned lb(uint32_t p, unsigned y) { return long8((p + y) & 0xFFFFFF); }

/* $C0:BCC5: the pieces from the item table's entry n (15 bytes: kind, two bytes for $0008 / $0009, the x base,
 * a depth, then x / depth / speed words for up to four pieces, mirrored across) */
static void drop_items(void)
{
	uint32_t p = r24(0x0fb2);
	if (!p) return;
	unsigned n = ((r8(0x0fa3) & 0xff) - 1) & 0xFFFF;
	w16(0x1e86, n);
	unsigned y = (n * 16 - n) & 0xFFFF;
	unsigned kind = lb(p, y);
	if (!kind) return;
	if (kind == 1) not_ported(0xc0be18);
	unsigned s = small_find();
	if (!s) return;                                      /* (no free slot) */
	w8(0x0006, 0x02);
	w8(0x0007, 0x86);
	y++; w8(0x0008, lb(p, y));
	y++; w8(0x0009, lb(p, y));
	y++; w16(0x001e, lw(p, y));
	y += 2; w16(0x1d00, lw(p, y));
	y += 2;
	unsigned ys = y;                                     /* (PHY) */
	w16(0x000a, lw(p, y) + r16(0x001e));
	y += 2;
	unsigned h = r16(0x0fa4);
	w16(0x000c, r16(h + 0x36));
	w16(0x1d00, r16(h + 0x36) - r16(0x1d00));
	w16(0x000e, r16(0x1d00) - lw(p, y));
	y += 2; w16(0x0010, lw(p, y));
	y += 2; w16(0x0012, lw(p, y));
	w8(0x0014, r8(h + 0x0e) << 4);
	w8(0x0015, 0);
	w8(0x0016, 0);
	w16(0x0018, h);
	w8(0x001a, 0); w8(0x001c, 0); w8(0x001d, 0);
	small_create(s);
	/* the second piece: mirrored across (from here the clears are 16-bit: $1D's clears $1E's low byte too) */
	if (!(s = small_find())) return;
	w16(0x000a, r16(0x001e) - lw(p, ys));
	w16(0x0010, -r16(0x0010));
	w16(0x001a, 0); w16(0x001c, 0); w16(0x001d, 0);
	small_create(s);
	/* the third: its own x / depth / speed */
	if (!(s = small_find())) return;
	y = ys;
	w16(0x000a, r16(0x001e) + lw(p, y));
	y += 2; w16(0x000e, r16(0x1d00) + lw(p, y));
	y += 2; w16(0x0010, lw(p, y));
	w16(0x0012, 0);
	w16(0x001a, 0); w16(0x001c, 0); w16(0x001d, 0);
	small_create(s);
	/* the fourth: the third mirrored */
	if (!(s = small_find())) return;
	w16(0x000a, r16(0x001e) + lw(p, ys));
	w16(0x0010, -r16(0x0010));
	w16(0x001c, 0); w16(0x001d, 0);
	small_create(s);
}

uint32_t scenery_task(uint32_t resume)
{
	switch (resume) {
	case 0xc0bbcc: {                                     /* the area's table */
		uint32_t p = r24(0x0faf);
		if (!p) return 0;
		w8(0x0fb2, lb(p, 0));
		w8(0x0fb3, lb(p, 1));
		w8(0x0fb4, lb(p, 2));
		unsigned y = 3;
		for (unsigned x = 0x0f60; x < 0x0fa0; x += 8) {
			unsigned w = lw(p, y);
			w16(x, w);
			if (w & 0x8000) break;
			w16(x + 2, lw(p, y + 2));
			w16(x + 4, lw(p, y + 4));
			w16(x + 6, lw(p, y + 6));
			y += 8;
		}
		break;
	}
	case 0xc0bc33: case 0xc0bc47: case 0xc0bcc2: break;
	default: not_ported(resume);
	}
	/* $BC28 */
	if (!r8(0x0fa3)) return 0xc0bc33;
	if (r8(0x1e4a) | r8(0x1e53) | r8(0x0fc0) | r8(0x0fa7)) return 0xc0bc47;
	unsigned x = ((r8(0x0fa3) - 1) & 0xff) * 8;
	if (r16(0x0f60 + x)) {
		unsigned lo = ((r8(0x0f65 + x) << 7) - 0x1000) & 0xFFFF;
		unsigned hi = (r8(0x0f66 + x) << 7) & 0xFFFF;
		if (((lo - r16(0x0d84)) & 0x8000) && !((hi - r16(0x0d84)) & 0x8000)) {
			w16(0x0fa7, r16(0x0f60 + x));
			w16(0x0f60 + x, 0);
			w16(0x0fa9, r16(0x0f62 + x));
			w8(0x0fab, r8(0x0f64 + x));
			unsigned e = r8(0x0f67 + x);
			if (e) { w8(0x0000, e); w8(0x0001, 0); sfx_push(); }
			if (r16(0x0fa4)) drop_items();
			unsigned h = r16(0x0fa4);
			if (h && !(r8(h + 0x06) & 0x20)) w8(h + 0x68, 0x08);
		}
	}
	w8(0x0fa3, 0);
	return 0xc0bcc2;
}

/* the platform's view of the SNES's sprite DMA queue (sys.h; the CPS-2 build's in game/cps2/main.c) */
__attribute__((weak)) void sprite_queue_note(void) {}
__attribute__((weak)) int sprite_queue_busy(void) { return 0; }

/* $C0:BA9F: the BG animation task. At an area's start the area's table (pointer $0FAC, from the area header) is
 * loaded into $0F40: up to 4 entries of 6 bytes (+0 a flag, 0: always, else the entry runs only while $0FA2 (anim
 * op $79) has one of its bits; +1 / +2 the x range in 128 px, as the scenery's; +3 a script's pointer; a negative
 * first word ends the list), kept as 8 (+6 a frame count). Each frame, for each entry in range: its count down,
 * or at 0 the script's next record: a time (0: a jump to the pointer after it; a pointer 0 stops the entry: a count
 * of $7F, again and again), then a BG patch (VRAM word, data pointer) for the SNES main loop ($0FA7 / $0FA9 /
 * $0FAB, sent by $C0:BE9C) once the BG queues are free, as the scenery's; one patch a frame: after it the slice
 * ends. On CPS-2 the patch is drawn from its converted overlays (game/cps2/main.c bg_patch_take). */
uint32_t bg_anim_task(uint32_t resume)
{
	unsigned d;
	switch (resume) {
	case 0xc0ba9f: {
		if (!(r8(0x0fac) | r8(0x0fad) | r8(0x0fae))) return 0;
		uint32_t p = r24(0x0fac);
		unsigned y = 0;
		for (unsigned x = 0x0f40; ; ) {
			unsigned w = lw(p, y);
			w16(x, w);
			if (w & 0x8000) break;
			y += 2; w16(x + 2, lw(p, y));
			y += 2; w16(x + 4, lw(p, y));
			y += 2; w16(x + 6, 0);
			x += 8;
			if (!((x - 0x0f60) & 0x8000)) break;         /* (CPX #$0F60, BMI) */
		}
		d = 0x0f40;
		break;
	}
	case 0xc0bbc9: d = 0x0f40; break;
	case 0xc0bb7d: d = r16e(0x0fa0); goto wait;           /* (the queues' wait: D kept in $0FA0) */
	default: not_ported(resume); return 0;
	}
	for (;;) {                                           /* $BAE7, an entry at D */
		unsigned w = r16e(d), t;            /* (D: $0F40 + 8 n, even) */
		if (w == 0xffff) return 0xc0bbc9;
		if ((w & 0xff) && !((w & 0xff) & r16e(0x0fa2))) goto next;
		{                                                /* (+1 / +2 from the words: the 68000's hot path) */
			unsigned lo = (((w >> 8) << 7) - 0x1000) & 0xFFFF;
			unsigned cam = r16e(0x0d84);
			if (!((lo - cam) & 0x8000)) goto next;
			unsigned hi = ((r16e(d + 2) & 0xff) << 7) & 0xFFFF;
			if ((hi - cam) & 0x8000) goto next;
		}
		t = r16e(d + 6);
		if (t && !(t & 0x8000)) { w16e(d + 6, t - 1); goto next; }
		for (;;) {                                       /* $BB26: the script's record */
			const uint8_t *c = cart_ptr(r24(d + 3));     /* (a record: 7 bytes in one bank) */
			t = c[0] | c[1] << 8;
			if (t) { w16e(d + 6, t); break; }
			w8(0x0000, c[2]); w8(0x0001, c[3]); w8(0x0002, c[4]);
			if (!(r8(0x0002) | r8(0x0001) | r8(0x0000))) {   /* (the end: $7F, then the count's DEC) */
				w8(d + 6, 0x7f); w8(d + 7, 0);
				w16(d + 6, r16(d + 6) - 1);
				goto next;
			}
			w8(d + 3, r8(0x0000)); w8(d + 4, r8(0x0001)); w8(d + 5, r8(0x0002));
		}
	wait:                                                /* $BB67 (16-bit reads) */
		if (r16e(0x1e4a) | r16(0x1e53) | r16e(0x0fc0) | r16(0x0fa7) || sprite_queue_busy()) {
			w16e(0x0fa0, d);
			return 0xc0bb7d;
		}
		{
			uint32_t s = r24(d + 3);
			const uint8_t *c = cart_ptr(s);
			w16(0x0fa7, c[2] | c[3] << 8);
			w16(0x0fa9, c[4] | c[5] << 8);
			w16(0x0faa, c[5] | c[6] << 8);
			s = (s + 7) & 0xFFFFFF;
			w8(d + 3, s); w8(d + 4, s >> 8); w8(d + 5, s >> 16);
		}
		return 0xc0bbc9;
	next:                                                /* $BBB7 */
		d += 8;
		if (!((d - 0x0f60) & 0x8000)) return 0xc0bbc9;
	}
}
