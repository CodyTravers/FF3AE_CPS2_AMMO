/* The shell's frame loop's other parts ($EC:027F's calls after the script and the effects), read from the 65816
 * code and matched against Mesen2 recordings as shell.c. */
#include "shell.h"
#include "../engine/mem.h"

static void ppu(unsigned reg, unsigned v) { shell_ppu(reg, v & 0xff); }
static void ppu16(unsigned reg, unsigned v) { ppu(reg, v); ppu(reg + 1, v >> 8); }   /* a 16-bit store */

/* $EC:AB84: the nine timers $079E-$07AE (bit 15: running, by $07B0's routine) */
void shell_ab84(void)
{
	for (unsigned y = 0; y < 0x12; y += 2)
		if (r16(0x079e + y) & 0x8000) not_ported(0xecab96);
}

/* $EC:0B9C: the sprite list ($0100: the OAM copy, $0300 its high table) with no pictures (scene's $05A4 bit 13
 * clear); $0A the OAM place, $0C the high table's, $0E its bits, $02 the picture slot */
static void oam_fill(void)                         /* $EC:0C7D / $EC:0E0D: the rest hidden, the high table cleared */
{
	unsigned x = r16(0x0a);
	if (x < 0x200) {
		if (x & 1) for (; x < 0x200; x += 2) w16(0x0100 + x, 0xe001);
		else {                                     /* (the usual: whole words; on the 68000 two at a time) */
#if NATIVE_WORDS
			typedef uint32_t __attribute__((may_alias)) u32a;
			if (x & 2) { w16e(0x0100 + x, 0xe001); x += 2; }
			for (u32a *p = (u32a *)&ram[0x0100 + x]; x < 0x200; x += 4) *p++ = 0xe001e001u;
#endif
			for (; x < 0x200; x += 2) w16e(0x0100 + x, 0xe001);
		}
	}
	w16(0x0c, r16(0x0c) + 2);
	x = r16(0x0c);
	if (x < 0x220) {
		if (x & 1) for (; x < 0x220; x += 2) w16(0x0100 + x, 0);
		else for (; x < 0x220; x += 2) w16e(0x0100 + x, 0);
	}
}
/* $EC:0B9C: the sprite list from the slots $046F + 2n set (the intro's crawl): each its sprites from the table
 * $EC:1259 by $04C3 (a count, then x, y, the tile and attribute word, the size) at $048B y, $04A7 x, $04DF added to
 * the tile word */
void shell_0b9c(void)
{
	/* (the direct page's scratch in locals, written back as the 65816 leaves it: $02 the last slot, $04-$08 the last
	 * slot set's, $00 the last size byte, $10 the count run down, $0A counted 8-bit then 16-bit as the 65816's) */
	unsigned d0a = 0, d0c = 0x01fe, d0e = 0, d00 = 0, d04 = 0, d06 = 0, d08 = 0, any = 0, recs = 0;
	const uint8_t *hbit = cart_ptr(0xec1229);       /* (the high table's size bits by entry: one decode, not two cart
	                                                 * reads an entry; the speed pass 6) */
	for (unsigned s = 0; s < 0x10; s += 2) {
		if (!r16(0x046f + s)) continue;
		d04 = r16(0x048b + s); d06 = r16(0x04a7 + s); d08 = r16(0x04df + s); any = 1;
		const uint8_t *p = cart_ptr(0xec0000u | cart16(0xec1259 + r16(0x04c3 + s) * 2));
		unsigned n = *p++;
		if (!n) continue;
		recs = 1;
		unsigned x = d0a;                          /* (even, as d0a and d0c: whole words) */
		do {
			w16e(0x0100 + x, ((p[0] + d06) & 0xff) | ((p[1] + d04) & 0xff) << 8);   /* (x, then y) */
			d0a = (d0a & 0xff00) | ((d0a + 2) & 0xff);
			w16e(0x0102 + x, (p16(p + 2) + d08) & 0xffff); x += 4;
			d0a = (d0a + 2) & 0xffff;
			d00 = p[4];
			unsigned k = (x - 4) >> 2;
			if (!(k & 7)) { d0e = 0; d0c = (d0c + 2) & 0xffff; }
			if (d00) d0e |= p16(hbit + (k & 7) * 2);
			w16e(0x0100 + d0c, d0e);
			p += 5;
		} while (--n);
	}
	w16(0x02, 0x0e);
	if (any) { w16(0x04, d04); w16(0x06, d06); w16(0x08, d08); }
	if (recs) { w8(0x00, d00); w8(0x01, 0); w16(0x10, 0); }
	w16(0x0a, d0a); w16(0x0c, d0c); w16(0x0e, d0e);
	oam_fill();
}

/* $EC:0CB0: the sprite list from the eight pictures ($046F + 2n set: its sprites at [$04FB / $0517], 6 bytes each
 * (tile, attribute, y, x) to $FF; at $048B y, $04A7 x, $04DF the attribute bits, bit 14 the x flip) */
void shell_0cb0(void)
{
	/* (the scratch kept in locals, each written back at the end as the loop leaves it: $00 the size, $02 the slot,
	 * $04 / $06 / $08 / $30 / $32 the slot's, $10 the x off the screen, $12 the record's attribute bits, $14 its y,
	 * $16 its attribute; an entry's x and y in one word, as the SNES's overlapping stores leave them) */
	unsigned d00 = r16(0x00), d04 = r16(0x04), d06 = r16(0x06), d08 = r16(0x08), d10 = r16(0x10), d12 = r16(0x12);
	unsigned d14 = r16(0x14), d16 = r16(0x16), d30 = r16(0x30), d32 = r16(0x32);
	unsigned x = 0, c = 0x01fe, hb = 0;
	uint16_t xbit[8], sbit[8];                     /* (the high table's bits by entry: x, size) */
	for (unsigned k = 0; k < 8; k++) { xbit[k] = (uint16_t)cart16(0xec1239 + k * 2); sbit[k] = (uint16_t)cart16(0xec1249 + k * 2); }
	for (unsigned s = 0; s < 0x10; s += 2) {
		if (!r16(0x046f + s)) continue;
		d32 = r16(0x0517 + s);
		d30 = r16(0x04fb + s);
		d04 = r16(0x048b + s);
		d06 = r16(0x04a7 + s);
		d08 = r16(0x04df + s);
		uint32_t p = d30 | (uint32_t)(d32 & 0xff) << 16;
		const uint8_t *run = 0;                    /* (the records where the platform has them in one place) */
		unsigned left = 0;
		for (unsigned y = 0;; y += 6) {
			uint8_t buf[6];
			const uint8_t *q;
			if (left < 6) run = shell_span((p + y) & 0xffffff, &left);
			if (run && left >= 6) { q = run; run += 6; left -= 6; }
			else { q = sl_run((p + y) & 0xffffff, 6, buf); left = 0; }
			if (q[0] == 0xff) break;
			d12 = q[1];
			d00 = d12 & 0x02 ? 0x20 : 0x10;           /* (a 32 x 32 sprite: the high table's size bit) */
			d10 = 0;
			unsigned a = q[4] | q[5] << 8;
			if (d08 & 0x4000) a = (~a + 1 - d00) & 0xffff;
			a = (a + d06) & 0xffff;
			if ((a & 0x8000) || a >= 0x100) { d10 = a; a &= 0xff; }   /* (off the left or the right: the high
			                                                         * table's x bit) */
			d14 = ((q[2] | q[3] << 8) - 0x40) & 0xffff;
			if (d08 & 0x8000) d14 = (~d14 + 1 + d00) & 0xffff;
			unsigned v = (d04 - d14) & 0xffff;
			if (v & 0x8000) v = v >= 0xffe0 ? v & 0xff : 0xe0;   /* (above the top: hidden unless partly in) */
			else if (v >= 0xe0) v = 0xe0;
			d16 = ((d12 << 8) & 0xc000) ^ d08;
			w16e(0x0100 + x, a | v << 8);
			w16e(0x0102 + x, (q[0] + d16) & 0xffff);
			x += 4;
			unsigned t = (x - 4) >> 2;
			if (!(t & 7)) { hb = 0; c += 2; }
			if (d10) hb |= xbit[t & 7];
			if (d12 & 0x02) hb |= sbit[t & 7];
			w16e(0x0100 + c, hb);
		}
	}
	w16(0x00, d00); w16(0x02, 0x0e); w16(0x04, d04); w16(0x06, d06); w16(0x08, d08);
	w16(0x0a, x); w16(0x0c, c); w16(0x0e, hb); w16(0x10, d10); w16(0x12, d12); w16(0x14, d14); w16(0x16, d16);
	w16(0x30, d30); w16(0x32, d32);
	oam_fill();
}

/* $EC:0E40: the sprite list to OAM (DMA channel 0: $0220 bytes from $00:0100) */
void shell_0e40(void)
{
	ppu16(0x2102, 0x0000);
	ppu16(0x4302, 0x0100);
	ppu16(0x4305, 0x0220);
	ppu(0x4304, 0x00);
	ppu(0x4300, 0x00);
	ppu(0x4301, 0x04);
	ppu(0x420b, 0x01);
}

/* $EC:0E74: the VRAM queue ($0360: 7 bytes an entry, VRAM address, size, source; $03D0 its length), sent from the
 * last by DMA channel 1 */
void shell_0e74(void)
{
	unsigned n = r16(0x03d0);
	if (!n) return;
	for (unsigned x = (n - 7) & 0xffff;; ) {
		/* ($2116 the address, $4315 the size, $4312 / $4314 the source; channel 1 to $2118, word steps) */
		shell_vram_dma(r16(0x0360 + x), (uint32_t)r8(0x0366 + x) << 16 | r16(0x0364 + x), r16(0x0362 + x));
		x = (x - 7) & 0xffff;
		if (x & 0x8000) break;
	}
	w16(0x03d0, 0);
}

/* $EC:0ECA: the CGRAM queue ($03D2: 6 bytes an entry, colour, size, source; $0402 its length) by DMA channel 2 */
void shell_0eca(void)
{
	unsigned n = r16(0x0402);
	if (!n) return;
	/* (each entry from the last: $2121 the colour, $4325 the size, $4322 / $4324 the source; channel 2 to $2122) */
	for (unsigned x = (n - 6) & 0xffff; !(x & 0x8000); x = (x - 6) & 0xffff)
		shell_cgram_dma(r8(0x03d2 + x), (uint32_t)r8(0x03d7 + x) << 16 | r16(0x03d5 + x), r16(0x03d3 + x));
	w16(0x0402, 0);
}

/* $EC:02F0: the pads (after the auto-read, $4212 bit 0): per byte of $4218-$421B, $20 held, $24 pressed, $28
 * pressed or repeated (6 frames apart, the first after 15), $2C the repeat's count.
 * The hardware read $4218 + x: the platform's shell_joy. */
static unsigned joy(unsigned x) { return shell_joy(x) & 0xff; }
void shell_02f0(void)
{
	for (unsigned x = 0; x < 4; x++) {
		unsigned v = joy(x);
		unsigned a = (v ^ r8(0x20 + x)) & v, y = 0x0f;
		w8(0x20 + x, v);
		w8(0x24 + x, a);
		if (!a) {
			y = (r8(0x2c + x) - 1) & 0xff;
			if (!y) { y = 6; a = r8(0x20 + x); }
		}
		w8(0x28 + x, a);
		w8(0x2c + x, y);
	}
}

/* $EC:04AA: the select's / continue's letters ($0433 bit 15; step 5's $0437) */
void shell_04aa(void)
{
	if (r16(0x0433) & 0x8000) not_ported(0xec04b5);
	if (r16(0x0429) == 5) not_ported(0xec0562);
}

/* $EC:0635 / $EC:06F7: ($0446 / $0448 bit 15) */
void shell_0635(void) { if (r16(0x0446) & 0x8000) not_ported(0xec063f); }
void shell_06f7(void) { if (r16(0x0448) & 0x8000) not_ported(0xec0701); }


/* $EC:16EF: VRAM from $00 filled with the word $0000 ($00, cleared), $02 bytes (DMA channel 0, fixed source) */
static void vram_clear(void)
{
	unsigned v = r16(0x00);
	w16(0x00, 0);
	shell_vram_fill(v, r16(0x02));
}
/* $EC:091B: the text ($045C bit 15): the string at $7F:($0460), a character every $045C frames ($046E the count)
 * to the BG3 map at $0464 (two rows: the top half, the bottom); $FF n: 1-7 the palette ($045D), 8 a new line
 * ($0468 the line, $046A the left edge), 9 n the speed, $0A the box cleared (from $0466), $0B n a pause; 0 the end */
void shell_091b(void)
{
	if (!(r16(0x045c) & 0x8000)) return;
	if (r8(0x046e)) { w8(0x046e, r8(0x046e) - 1); return; }
	for (;;) {
		unsigned x = r16(0x0460), c = r7f(x);
		if (!c) { w16(0x045c, r16(0x045c) & 0x7fff); return; }
		if (c != 0xff) {                           /* $EC:0ACC: a character */
			w8(0x02, c); w8(0x03, 0);
			w8(0x046e, r8(0x045c));
			w16(0x00, r16(0x0464));
			if (r16(0x05a4) & 0x1000) not_ported(0xec0ae6);
			w16(0x04, r16(0x02) & 0x0f);
			w16(0x02, ((((r16(0x02) & 0xf0) << 1) + r16(0x04)) | 0x2000) & 0xffff);
			w8(0x03, (r8(0x045d) & 0x0f) << 2 | r8(0x03) | 0x20);
			shell_vram_word(r16(0x00), r16(0x02));  /* ($2116 / $2118, word steps) */
			if (r16(0x05a4) & 0x1000) not_ported(0xec0b2f);
			w16(0x00, r16(0x00) + 0x20);
			w16(0x02, r16(0x02) + 0x10);
			shell_vram_word(r16(0x00), r16(0x02));
			w16(0x0464, r16(0x0464) + 1);
			w16(0x0460, r16(0x0460) + 1);
			return;
		}
		x = (x + 1) & 0xffff;
		c = r7f(x);
		if (c < 0x08) {                            /* the palette */
			w8(0x00, c - 1);
			w8(0x045d, (r8(0x045d) & 0xf0) | r8(0x00));
			w16(0x0460, x + 1);
		} else if (c == 0x08) {                    /* a new line */
			if (r16(0x05a4) & 0x1000) not_ported(0xec09a5);
			w16(0x0464, (((r16(0x0464) + 0x40) & 0xffe0) + r16(0x046a)) & 0xffff);
			w16(0x0468, r16(0x0468) + 1);
			w16(0x0460, x + 1);
		} else if (c == 0x09) {                    /* the speed */
			x++;
			w8(0x045c, r7f(x));
			w16(0x0460, x + 1);
		} else if (c == 0x0a) {                    /* the box cleared */
			w16(0x0460, x + 1);
			unsigned l = r16(0x0468);
			w16(0x02, ((l >> 8 | l << 8) & 0xffff) >> 1);
			w16(0x00, ((l - 1) << 6) & 0xffff);
			w16(0x00, r16(0x0466));
			w16(0x0464, r16(0x0466));
			vram_clear();
		} else if (c == 0x0b) {                    /* a pause */
			x++;
			w8(0x046e, r7f(x));
			w16(0x0460, x + 1);
			return;
		} else not_ported(0xec0a34);
	}
}

/* $EC:0FDA: ($0798 bit 15: scene 4's, by the table $EC:0FEE) */
/* $EC:0FDA: a palette cycle ($0798 bit 15 on, its routine by the low bits: the table $EC:0FEE); scene 4's ($EC:1107,
 * $0798 = $8001 from its set-up): the sprites' palette 7 (CGRAM $F0) stepped through four of the cart's ($EB:F318 +
 * $20 n: 0 1 2 3 2 1) every 17 frames; $079A the step, $079C the frames left, bit 14 started */
void shell_0fda(void)
{
	unsigned v = r16(0x0798);
	if (!(v & 0x8000)) return;
	if ((v & 0x3fff) != 1) not_ported(0xec0000 | cart16(0xec0fee + (v & 0x3fff) * 2));
	if (!(v & 0x4000)) { w16(0x0798, v | 0x4000); w16(0x079c, 0); }
	unsigned n = r16(0x079c);
	if (n) { w16(0x079c, n - 1); return; }
	static const uint16_t src[6] = { 0xf318, 0xf338, 0xf358, 0xf378, 0xf358, 0xf338 };
	unsigned k = r16(0x079a);
	if (k > 5) not_ported(0xec112c);
	w16(0x18, 0x00f0); w16(0x1a, src[k]); w16(0x1c, 0x00eb); w16(0x1e, 0x0020);
	shell_cgram_dma(0xf0, 0xeb0000u | src[k], 0x20);        /* $EC:16BE */
	w16(0x079c, 0x10);
	w16(0x079a, k == 5 ? 0 : k + 1);
}

/* $EC:047D: the brightness ($05B2) while a scene plays; $05B3 bit 7 the window's rectangle from $05A0-$05A3 */
void shell_047d(void)
{
	if (!(r16(0x05a4) & 0x8000)) return;
	shell_brightness(r8(0x05b2));
	if (r8(0x05b3) & 0x80) not_ported(0xec0492);
}
