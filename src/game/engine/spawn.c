/* The stage's enemy script (FF3 $C0:6F63, a task on the script pointer at its D, $0E50) and the character init
 * ($C0:1DF4). The script is a list of 17-byte entries: difficulty, a condition (the camera past a point, a
 * flag, now), then the enemy: id, AI level, health, its AI start, the position (absolute, or from the camera);
 * $FF entries are commands (wait for the wave to be cleared, jump when the camera is past a point, a flag, a small
 * object, the end). Read from the 65816 code (captures/re/spawn.txt, c1df4.txt), matched slice by slice against
 * Mesen2 recordings (tools/harness/ff3_check.c). */
#include "p3.h"
#include "spawn.h"
#include "small.h"
#include "obj.h"
#include "script.h"

static inline int cmp_minus(unsigned a, unsigned m) { return ((a - m) & 0x8000) != 0; }
static inline int cmp_minus8(unsigned a, unsigned m) { return ((a - m) & 0x80) != 0; }

/* $C0:1DF4: a character slot made new: its state cleared, its data by id (+01, $C1:0000: command patterns +D8,
 * move table +C0, animations +DB, box index +DE, boxes +E1, AI +ED, +B4), the first animation's script, its
 * palette into the palette buffer ($1800, by +0D; variants by id and +01 bits 6-7 from $C0:206C) */
void chr_init(unsigned x)
{
	/* (the field lists unrolled: each store at a constant offset from the slot) */
	static const uint8_t zero[] = {
		0x02, 0x03, 0x12, 0x05, 0x06, 0x07, 0x08, 0x09, 0xb2, 0x0a, 0x60, 0x61, 0x4a, 0xa9, 0xab, 0xac, 0xad, 0xae,
		0x26, 0x27, 0x24, 0x25, 0x10, 0x11, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f, 0x99, 0x9a, 0x46, 0x47, 0x1e, 0x1f,
		0x54, 0x55, 0x56, 0x57, 0x30, 0x31, 0x32, 0x33, 0xc9, 0xca, 0xcb, 0xd2, 0xd3, 0xd4, 0x0b, 0x50, 0x51, 0x52,
		0x53, 0x73, 0x0c, 0x7a, 0x7b, 0x7c, 0x7d, 0x7e, 0x7f, 0x80, 0x81, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0xb0,
		0x1d };
#pragma GCC unroll 128
	for (unsigned i = 0; i < sizeof zero; i++) so8(x, zero[i], 0);
	so8(x, 0x94, 0xff);
	so8(x, 0x95, 0xff);
	static const uint8_t zero2[] = {
		0xf6, 0xf7, 0xf8, 0xe4, 0xe5, 0xe6, 0x97, 0x98, 0x93, 0x82, 0x83, 0x20, 0x21, 0x68, 0x4c, 0x4d, 0x4e, 0x4f,
		0x69, 0x48, 0x88, 0x89, 0xb1, 0xf9, 0xfa, 0xfb };
#pragma GCC unroll 128
	for (unsigned i = 0; i < sizeof zero2; i++) so8(x, zero2[i], 0);
	so8(x, 0x90, 0xff);
	so8(x, 0x8e, 0);
	so8(x, 0x8c, 0xff);
	so8(x, 0x8d, 0xff);
	so8(x, 0x8f, 0xff);
	so8(x, 0x91, 0xff);
	static const uint8_t zero3[] = {
		0x5c, 0x5d, 0x5e, 0x5f, 0x62, 0x63, 0x64, 0x65, 0x67, 0x13, 0x14, 0x9f, 0xa0, 0xa1, 0xa3, 0xa7, 0xab, 0xac,
		0x92 };
#pragma GCC unroll 128
	for (unsigned i = 0; i < sizeof zero3; i++) so8(x, zero3[i], 0);
	so8(x, 0x48, 0x80);
	so8(x, 0x0e, r8(0x041c));
	unsigned id = o16(x, 0x01) & 0x003f;
	if (!id) return;
	unsigned i = ((id - 1) * 2) & 0xFFFF;
	w16(0x0000, i);
	i = (i * 3) & 0xFFFF;
	uint32_t d = cart16(0xc10000 + i) | (uint32_t)cart8(0xc10002 + i) << 16;
	so8(x, 0xea, cart8(0xc10003 + i));
	so8(x, 0xeb, cart8(0xc10004 + i));
	so8(x, 0xec, cart8(0xc10005 + i));
	static const uint8_t fields[20] = { 0xd8, 0xd9, 0xda, 0xc0, 0xc1, 0xc2, 0xdb, 0xdc, 0xdd, 0xde, 0xdf, 0xe0,
	                                    0xe1, 0xe2, 0xe3, 0xed, 0xee, 0xef, 0xb4, 0xb5 };
	const uint8_t *rec = cart_run(d, 20);               /* (the id's record: cart data, one decode) */
#pragma GCC unroll 20
	for (unsigned k = 0; k < 20; k++) so8(x, fields[k], rec ? rec[k] : long8(d + k));
	for (unsigned f = 0xf0; f <= 0xf5; f++) so8(x, f, 0);
	uint32_t a = o24(x, 0xdb);
	so8(x, 0xc6, long8(a));
	so8(x, 0xc7, long8(a + 1));
	so8(x, 0xc8, long8(a + 2));
	if (!(o8(x, 0xea) | o8(x, 0xeb) | o8(x, 0xec))) {
		so8(x, 0xcf, 0); so8(x, 0xd0, 0); so8(x, 0xd1, 0);
		return;
	}
	uint32_t g = o24(x, 0xea);
	w8(0x0000, long8(g)); w8(0x0001, long8(g + 1)); w8(0x0002, long8(g + 2));
	unsigned c = o8(x, 0xea) + r8(0x0000);
	so8(x, 0xcf, c);
	c = o8(x, 0xeb) + r8(0x0001) + (c >> 8);
	so8(x, 0xd0, c);
	so8(x, 0xd1, o8(x, 0xec) + r8(0x0002) + (c >> 8));
	w8(0x0000, 0);
	w8(0x0001, 0);
	/* $2001: the palette (32 bytes) into the buffer (+0D's line); variants for ids $05-$13 */
	unsigned y = 0, k = o8(x, 0x01) & 0x3f;
	if (!cmp_minus8(k, 0x14) || cmp_minus8(k, 0x05)) y = 0;
	else {
		if (cart8(0xc0ffd9)) w8(0x0000, 8);
		w8(0x0000, ((o8(x, 0x01) & 0xc0) >> 5) + r8(0x0000));
		y = cart16(0xc0206c + (((k - 5) << 4) & 0xFFFF) + r16(0x0000));
	}
	unsigned to = 0x0100 | ((o8(x, 0x0d) << 5) & 0xff);
	uint32_t pal = o24(x, 0xcf);
#if ARCADE_3P
	if (x == P3) {                                /* (arcade) P3's palette into its own buffer (CPS palette 16) */
		for (unsigned i = 0; i < 0x20; i++) w8(P3_PAL + i, long8((pal + y + i) & 0xFFFFFF));
		w8(P3_PAL_N, r8(P3_PAL_N) + 1);
		return;
	}
#endif
	const uint8_t *src = cart_run((pal + y) & 0xFFFFFF, 0x20);
	if (src) {                                    /* (cart data in one bank: the 32 bytes by one pointer; the
	                                               * buffer at $1900-$19FF is clear of the counter $0000) */
		for (unsigned i = 0; i < 0x20; i++) w8(0x1800 + to + i, src[i]);
		w8(0x0000, 0);
	} else {
		w8(0x0000, 0x20);
		do {
			w8(0x1800 + to, long8((pal + y) & 0xFFFFFF));
			y++;
			to++;
			w8(0x0000, r8(0x0000) - 1);
		} while (r8(0x0000));
	}
	w8(0x049b, r8(0x049b) + 1);
}

/* the script pointer (24-bit at the task's D) and its bytes */
static uint32_t sp(unsigned s) { return r24(s); }
static unsigned sb(unsigned s, unsigned i) { return long8((sp(s) + i) & 0xFFFFFF); }
static unsigned sw(unsigned s, unsigned i) { return long16((sp(s) + i) & 0xFFFFFF); }
static void advance(unsigned s, unsigned n)
{
	unsigned c = r8(s) + n;
	w8(s, c);
	c = r8(s + 1) + (c >> 8);
	w8(s + 1, c);
	w8(s + 2, r8(s + 2) + (c >> 8));
}

/* $C0:73AF: no enemy left standing in $0700-$0A00 (+00 bit 0 without bit 4)? Then $0E37 (the wave's count) = 0 */
static void wave_check(void)
{
	for (unsigned x = 0x0700; x <= 0x0a00; x += 0x100)
		if ((r8(x) & 0x01) && !(r8(x) & 0x10)) return;
	w8(0x0e37, 0);
}

/* $C0:71F9: the entry's enemy into slot x (the slot's index in $0006) */
static void spawn_enemy(unsigned s, unsigned x)
{
	w8(0x0e37, r8(0x0e37) + 1);
	w8(x + 0x8a, r8(0x0002));
	w8(x + 0x8b, r8(0x0004));
	w16(x + 0x22, r16(0x0000));
	w16(x + 0xa5, 0x0500);
	w16(x + 0x9b, 0);
	w8(x + 0x01, sb(s, 4));
	w8(x + 0x8e, 0);
	unsigned b = sb(s, 6);
	if (b & 0x80) {
		b = ((b & 0x7f) + r8(0x1f36)) & 0xff;
		if (!cmp_minus8(b, 0x1f)) b = 0x1f;
	}
	w8(x + 0x9d, b);
	w16(x + 0x58, sw(s, 7));
	w16(x + 0x5a, sw(s, 7));
	w8(x + 0x96, sb(s, 9));
	w8(x + 0x11, 0);
	if (sb(s, 10)) {
		w16(x + O_X, sw(s, 11));
		w16(0x0000, r16(x + O_X) - r16(0x0d84));
		w16(x + O_Y, sw(s, 13));
		w16(x + 0x38, sw(s, 15));
	} else {
		w16(0x0000, sw(s, 11));
		w16(x + O_X, r16(0x0000) + r16(0x0d84));
		w16(x + O_Y, sw(s, 13) + r16(0x0d90));
		w16(x + 0x38, sw(s, 15));
	}
	w8(x, cmp_minus8(r8(0x0001), 0x08) ? 0x05 : 0x85);       /* facing left when it comes in on the right */
	unsigned i = (r8(0x0006) & 0xff) << 4;                 /* the slot's display blocks and box array */
	so8(x, 0xcc, cart8(0xc073e1 + i)); so8(x, 0xcd, cart8(0xc073e2 + i)); so8(x, 0xce, cart8(0xc073e3 + i));
	so8(x, 0xfc, cart8(0xc073e4 + i)); so8(x, 0xfd, cart8(0xc073e5 + i)); so8(x, 0xfe, cart8(0xc073e6 + i));
	so8(x, 0x0d, cart8(0xc073e7 + i)); so8(x, 0x72, cart8(0xc073e7 + i));
	so8(x, 0x04, cart8(0xc073e8 + i));
	so8(x, 0xbd, cart8(0xc073e9 + i)); so8(x, 0xbe, cart8(0xc073ea + i)); so8(x, 0xbf, cart8(0xc073eb + i));
	so16(x, 0x24, cart16(0xc073ec + i));
	so16(x, 0x28, 0x4000);
	so16(x, 0x2a, 0x8000);
	so16(x, 0x2c, 0x0020);
	chr_init(x);
	if (o16(x, 0x01) & 0x003f) so16(x, 0x5e, cart16(0xc07421 + ((o16(x, 0x01) & 0x003f) - 1) * 2));
	so8(x, O_ANIM_REQ, 0);
	so8(x, O_ANIM_CMD, 0);
	set8(x + 0x06, 0x40);
	if (o8(x, 0xed) | o8(x, 0xee) | o8(x, 0xef)) {           /* the AI level's data */
		unsigned k = (o8(x, 0x01) >> 6) & 3;
		w8(0x1e86, k);
		unsigned y = k * 3;
		uint32_t p = o24(x, 0xed);
		w8(0x0000, long8(p + y)); w8(0x0001, long8(p + y + 1)); w8(0x0002, long8(p + y + 2));
		so8(x, 0xed, r8(0x0000)); so8(x, 0xee, r8(0x0001)); so8(x, 0xef, r8(0x0002));
	}
}

/* one slice of the stage's enemy script task */
uint32_t spawn_task(uint32_t resume)
{
	unsigned s = task_obj();
	if (resume == 0xc06fc3) goto wave_wait;
	if (resume == 0xc073a9) goto end_wait;
	for (;;) {
		if (r8(0x041b) & 0x10) return 0xc06f70;
		if (sb(s, 0) == 0xff) {                                 /* a command */
			unsigned c = sb(s, 1);
			if (c == 0xff) goto end_wait;
			if (c == 0xfe) {                                    /* jump unless the camera is past a point */
				if (!cmp_minus(r16(0x0d84), sw(s, 2))) { advance(s, 7); continue; }
				w8(0x0000, sb(s, 4)); w8(0x0001, sb(s, 5)); w8(0x0002, sb(s, 6));
				w8(s, r8(0x0000)); w8(s + 1, r8(0x0001)); w8(s + 2, r8(0x0002));
				continue;
			}
			if (c == 0xfd) {                                    /* $041B bit 5: four enemies at once */
				if (sb(s, 2)) set8(0x041b, 0x20);
				else clr8(0x041b, 0x20);
				advance(s, 3);
				continue;
			}
			if (c == 0xfc) {                                    /* an item (a small object) at x / depth */
				unsigned o = small_find();
				if (o) {
					w8(0x0008, sb(s, 6));
					w8(0x0006, 0x01);
					w8(0x0007, 0x10);
					w8(0x0009, 0);
					w8(0x0014, r8(0x041c) << 4);
					w8(0x0015, 0); w8(0x0016, 0); w8(0x001a, 0);
					w16(0x000a, sw(s, 2));
					w16(0x000c, sw(s, 4));
					w16(0x000e, 0); w16(0x0010, 0); w16(0x0012, 0); w16(0x0018, 0);
					w16(0x001c, 0); w16(0x001d, 0);
					small_create(o);
				}
				advance(s, 7);
				continue;
			}
			w8(0x0e26, c);                                      /* wait for the wave to be cleared */
			advance(s, 2);
		wave_wait:
			wave_check();
			if (!r8(0x0e37)) continue;
			return 0xc06fc3;
		}
		/* an enemy entry */
		if (sb(s, 0) && !r8(0x1f11)) goto next;                 /* not on the easiest setting */
		{
			unsigned c = sb(s, 1);
			int now;
			if (c == 0x09) now = sw(s, 2) == r16(0x0dbe);
			else if (c == 0x08) now = 1;
			else {
				unsigned x = (c & 0x04) ? 0x0d98 : 0x0d80, v = sw(s, 2);
				switch (c & 0x03) {
				case 0: now = v == r16(x + 4) || cmp_minus(v, r16(x + 4)); break;
				case 1: now = !cmp_minus(v, r16(x + 4)); break;
				case 2: now = !cmp_minus(v, r16(x + 6)); break;
				default: now = v == r16(x + 6) || cmp_minus(v, r16(x + 6)); break;
				}
			}
			if (!now) return 0xc071f6;
		}
		if ((r8(0x041b) & 0x08) || (r8(0x1f0a) & 0x01)) goto next;
		if (r8(0x041b) & 0x20) {
			if (r8(0x0700) & r8(0x0800) & r8(0x0900) & r8(0x0a00) & 0x01) return 0xc071f6;
		} else if (r8(0x0700) & r8(0x0800) & r8(0x0900) & 0x01) return 0xc071f6;
		w8(0x0002, r8(0x0e25) + 1);
		w8(0x0004, (sb(s, 5) << 1) & 0xff);
		vram_slot();
		if (r8(0x0000) == 0xff) return 0xc071f6;
		{
			unsigned x;
			w8(0x0006, 0);
			if (!(r8(0x0700) & 0x01)) x = 0x0700;
			else {
				w8(0x0006, 1);
				if (!(r8(0x0800) & 0x01)) x = 0x0800;
				else {
					w8(0x0006, 2);
					if (!r8(0x0900)) x = 0x0900;
					else { x = 0x0a00; w8(0x0006, 3); }
				}
			}
			spawn_enemy(s, x);
		}
	next:
		advance(s, 0x11);
		w8(0x0e25, r8(0x0e25) + 1);
		return 0xc07398;
	}
end_wait:
	wave_check();
	if (r8(0x0e37)) return 0xc073a9;
	return 0;                                                  /* the task ends ($C0:E093) */
}
