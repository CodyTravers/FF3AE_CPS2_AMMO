/* The intro's steps of the shell (M4: the attract's intro), read from the 65816 code and matched against a Mesen2
 * recording from power-on (captures/intro/i1) as shell.c. The game enters the shell three times from power-on
 * ($C0:0000): $1F00 = $40, 0, 1.
 *
 *   $43  ($1F00 = $40) the copyright and licence lines (BG3, the font $ED:BA31), faded in
 *   $44  150 frames, faded out, the shell's exit
 *   0    ($1F00 = 0) CAPCOM: the picture $EB:ECC1 ($EC:19AB), the music (set 1)
 *   1    its fixed colour subtracted from white to none, seven palettes from $EC:FC88 stepped, then subtracted to
 *        black; the exit
 *   $0C  ($1F00 = 1) the story's crawl: a mode-7 plane (the map $EF:BDBB of the tiles $EB:DB30) seen in perspective
 *        (each line its own scale: the HDMA tables $1000-$15FF, $EC:554A), ten lines of text from the script's scene
 *        0 ($7F:CE00 + $17AE) as 32 x 32 sprites rising over it (slots $046F-$0477), the sprites dimmed at the top and
 *        bottom by colour math (HDMA to $2131 / $2132)
 *   $0D  2,048 frames the plane coming nearer ($053C from $0A00 down to $0180 by 2), its palette cycled ($EE:F79F),
 *        then a fade
 *   $0E  the story's pictures: scene 1 ($A001) by the script (shell.c), its set loaded (sound command 2, $31)
 *   $0F  it plays; its end op moves to $10 (the SNES's title: the platform leaves the shell there)
 * Start ($20 / $22 bit 12) skips to the SNES's menu (step 2) in $0D / $0F: the platform feeds the shell no pads. */
#include "shell.h"
#include "../engine/mem.h"
#include "../engine/stage.h"

static void ppu(unsigned reg, unsigned v) { shell_ppu(reg, v & 0xff); }
static void blank(void) { ppu(0x2100, 0x80); w8(0x05b2, 0x80); ppu(0x4200, 0); }
static void lift(void) { ppu(0x2100, 0); w8(0x05b2, 0); ppu(0x4200, 0x81); }
static unsigned pads(void) { return r16(0x20) | r16(0x22); }      /* (held, both pads) */
static unsigned pressed(void) { return r16(0x24) | r16(0x26); }   /* (new presses) */

/* $EC:00AD: the PPU's registers at power-on ($EC:0000 with $1F00 = 0 or $40), then $EC:01BE (the OAM hidden),
 * $EC:020B (CGRAM cleared), $EC:018D (VRAM cleared) */
void shell_power_on(void)
{
	ppu(0x2100, 0x80); w8(0x05b2, 0x80);
	ppu(0x2130, 0x30); ppu(0x2132, 0xe0); ppu(0x4201, 0xff);
	static const uint16_t z[] = { 0x210d, 0x210d, 0x210e, 0x210e, 0x210f, 0x210f, 0x2110, 0x2110, 0x2111, 0x2111,
		0x2112, 0x2112, 0x2113, 0x2113, 0x2114, 0x2114, 0x2123, 0x2124, 0x2125, 0x2126, 0x2127, 0x2128, 0x2129,
		0x212a, 0x212b, 0x212d, 0x212e, 0x212f, 0x2130, 0x2131, 0x2106, 0x4201, 0x4213, 0x2133, 0x420b, 0x420c };
	for (unsigned k = 0; k < sizeof z / sizeof z[0]; k++) ppu(z[k], 0);
	ppu(0x420d, 1); ppu(0x2115, 0x80);
	ppu(0x4207, 0); ppu(0x4208, 0); ppu(0x4209, 0); ppu(0x420a, 0);
	w16(0x00, 0xe000);                                 /* ($EC:01BE: $E001, then STZ $00 8-bit; the others STZ $00) */
	shell_cgram_fill(0x00, 0x200);
	shell_vram_fill(0x0000, 0x10000);
}

/* ---------------------------------------------------------------- $43 / $44: the licence lines */
static void licence(void)
{
	ppu(0x2100, 0x80); w8(0x05b2, 0x80); ppu(0x4200, 0);
	shell_regs_1d6b();
	ppu(0x212c, 0x04); ppu(0x420b, 0); ppu(0x420c, 0);
	shell_cgram_dma_p(0x00, 0xecfc08, 0x40);
	shell_unpack_to(0xedba31, 0x7f4000);
	shell_vram_dma_p(0x4800, 0x7f4000, 0x1000);
	shell_text_line(0x5944, 0x39d5, 1);                /* (c) CAPCOM CO., LTD. 1995 */
	shell_text_line(0x5983, 0x39ed, 1);                /* (c) CAPCOM U.S.A., INC. 1995 */
	shell_text_line(0x59c6, 0x3a08, 1);                /* ALL RIGHTS RESERVED. */
	shell_text_line(0x5a26, 0x3a1d, 1);                /* LICENSED BY NINTENDO */
	w16(0x0425, 0);
	w16(0x0429, r16(0x0429) + 1);
	w16(0x0444, 0x0096);
	lift();
	shell_fade_in(2);
}

/* ---------------------------------------------------------------- 0 / 1: CAPCOM */
static void capcom(void)
{
	blank();
	shell_regs_1d6b();
	w16(0x081e, 0x0010); w16(0x0820, 0x5000); w16(0x0822, 0x5400); w16(0x0824, 0);
	w16(0x0826, 0); w16(0x0828, 0); w16(0x082a, 0); w16(0x082c, 0);
	w16(0x0934, 0); w16(0x0936, 0x0a); w16(0x0938, 0x0c);
	shell_unpack_to(0xebecc1, 0x7f0000);
	shell_picture_0();
	w16(0x0429, r16(0x0429) + 1);
	w16(0x0425, 0);
	w16(0x0444, 0);
	shell_0e74();
	shell_0eca();
	snd_command(0x01, 0x01);
	ppu(0x2100, 0); w8(0x05b2, 0); ppu(0x4200, 0x81);
}
/* step 1 ($EC:1DEA): $042D the phase, $0444 its frames (the table $EC:1E37: the palette's index, its frames) */
static void capcom_run(void)
{
	if (r16(0x042d)) {
		if (pressed() & 0x1000) { w16(0x042d, 8); w16(0x0444, 0); }
		else if (r16(0x0444)) { w16(0x0444, r16(0x0444) - 1); return; }
	}
	unsigned ph = r16(0x042d);
	w16(0x0444, cart16(0xec1e37 + ph * 2));
	if (ph == 0) {                                     /* $1E49: white subtracted, less each 2 frames */
		ppu(0x2130, 0); ppu(0x2131, 0x81); ppu(0x2132, 0xff);
		ppu(0x2100, 0x0f); w8(0x05b2, 0x0f);
		for (unsigned a = 0xff;; ) {
			w8(0x043f, a);
			for (unsigned x = 2; x; x--) {
				shell_vblank();
				shell_02f0();
				shell_scroll();
				if (pressed() & 0x1000) w16(0x042d, 7);
			}
			a = (r8(0x043f) - 1) & 0xff;
			if (a < 0xe0) break;
		}
		w8(0x043f, 0xe0);
		w16(0x042d, r16(0x042d) + 1);
		return;
	}
	if (ph < 8) {                                      /* $1EA6: the next palette */
		if (pressed() & 0x1000) { w16(0x042d, 8); w16(0x0444, 0); return; }
		unsigned a = cart16(0xec1f3a + (r16(0x0444) & 0xff) * 2);
		w16(0x08, a);
		shell_cgram_dma_p(0x00, 0xec0000 | a, 0x20);
		w16(0x042d, r16(0x042d) + 1);
		w16(0x0444, r16(0x0444) >> 8);
		return;
	}
	w16(0x0427, 0x8000);                               /* $1EF8: black subtracted more each frame, the exit */
	for (unsigned a = r8(0x043f);; a++) {
		w8(0x043f, a);
		shell_vblank();
		shell_scroll();
		if (a == 0xff) break;
	}
	ppu(0x2100, 0); w8(0x05b2, 0);
	ppu(0x2130, 0); ppu(0x2131, 0); ppu(0x2132, 0);
	w8(0x043f, 0);
}

/* ---------------------------------------------------------------- the crawl's mode 7 */
/* $C0:E8C7 / $C0:E8D1 (cos / sin of a 16-bit angle): the table $C0:E8EB's magnitude, $1E00 the sign */
static unsigned sine(unsigned a)
{
	a &= 0xffff;
	w16(0x1e00, a & 0x8000 ? 1 : 0);
	return cart16(0xc0e8eb + ((a & 0x7f00) >> 8) * 2);
}
static unsigned xba(unsigned a) { return (a >> 8 | a << 8) & 0xffff; }
/* $EC:5809: ($01-$02) = A's low byte x $10 >> 8 by the multiplier; the high byte of the last read ($4218: pad 1's
 * low byte) lands in $03 */
static void mul5809(unsigned a)
{
	unsigned s = r16(0x10), p1 = (a & 0xff) * (s & 0xff), p2 = (a & 0xff) * (s >> 8);
	unsigned lo = (p1 >> 8) + (p2 & 0xff);
	w8(0x01, lo);
	w16(0x02, (p2 >> 8 | (shell_joy(0) & 0xff) << 8) + (lo >> 8));
}
static unsigned neg16(unsigned a) { return (0u - a) & 0xffff; }
/* $EC:554A: the HDMA tables of the plane's matrix for the next frame ($0546: which half), one value each two lines:
 * A = D ($1000) = cos x the line's scale, B / C ($1200 / $1400) = +- sin x it; the scale from $053C down by the
 * table $EC:5723 a line pair. Every third call the text's slots move up a line ($048B) and the next one starts. */
#if RAM_SIZE > 0x10000u
static unsigned table_rows(unsigned y, unsigned end, unsigned *x)
{
	do {
		mul5809(r16(0x08));
		if (r16(0x0c)) w16(0x01, neg16(r16(0x01)));
		w16(0x1000 + y, r16(0x01)); w16(0x1002 + y, r16(0x01));
		mul5809(r16(0x0a));
		w16(0x12, neg16(r16(0x01)));
		if (r16(0x0e)) {
			w16(0x1200 + y, r16(0x12)); w16(0x1202 + y, r16(0x12));
			w16(0x1400 + y, r16(0x01)); w16(0x1402 + y, r16(0x01));
		} else {
			w16(0x1200 + y, r16(0x01)); w16(0x1202 + y, r16(0x01));
			w16(0x1400 + y, r16(0x12)); w16(0x1402 + y, r16(0x12));
		}
		w16(0x10, r16(0x10) - cart16(0xec5723 + *x));
		*x += 2;
		y += 4;
	} while (y < end);
	return y;
}
#endif
static void m7_tables(void)
{
	w16(0x08, xba(sine(r16(0x053a) + 0x4000)));
	w16(0x0c, r16(0x1e00));
	w16(0x0a, xba(sine(r16(0x053a))));
	w16(0x0e, r16(0x1e00));
	w16(0x10, r16(0x053c));
	unsigned half = r8(0x0546) ? 0x600 : 0, y = half;
	w16(0x04, 0x00ff + half);
	w8(0x1000 + y, 0xff); w8(0x1200 + y, 0xff); w8(0x1400 + y, 0xff);
	y++;
	unsigned x = cart16(0xec5803 + r16(0x0544) * 2);
#if RAM_SIZE > 0x10000u                                 /* (the tables feed the SNES's HDMA only: CPS-2 draws the plane
	                                                 * from $053C, scene.c, and has no frame to spare for them) */
	table_rows(y, 0x00ff + half, &x);
	w16(0x04, 0x01c2 + half);
	y = 0x00ff + half;
	w8(0x1000 + y, 0xe1); w8(0x1200 + y, 0xe1); w8(0x1400 + y, 0xe1);
	y++;
	y = table_rows(y, 0x01c2 + half, &x);
	w8(0x1000 + y, 0); w8(0x1200 + y, 0); w8(0x1400 + y, 0);
#else
	(void)y; (void)x;
#endif
	if (r16(0x0431) < 2) { w16(0x0431, r16(0x0431) + 1); return; }
	w16(0x0431, 0);
	for (unsigned s = 0; s < 0x0a; s += 2) {           /* the text's five slots */
		if (!r16(0x046f + s)) continue;
		unsigned yy = r16(0x048b + s);
		if (!yy) {
			if (r16(0x046c) >= 2) { w16(0x046f + s, 0); continue; }
			w16(0x048b + s, 0xc0);
			w16(0x045e, 0x8000);
			yy = 0xc0;
		} else if (yy == 0x10) {
			w16(0x045e, 0x8000);
			w16(0x048b + s, yy - 1);
			continue;
		}
		if (yy == 0xc0) {
			if (s + 2 >= 0x0a) { w16(0x048b + s, yy - 1); return; }
			w16(0x046f + s + 2, 1);
		}
		w16(0x048b + s, r16(0x048b + s) - 1);
	}
}
/* $EC:5834: the HDMA channels of the matrix (4-7: $211B-$211E from the half $0546 just filled) and of the colour
 * math (2: $2132 from $EC:592B, 3: $2131 from $EC:595D), on; the halves swapped */
static void m7_hdma(void)
{
	w16(0x00, 0);
	ppu(0x420c, 0);
	if (r8(0x0546)) w16(0x00, 0x0600);
#if RAM_SIZE > 0x10000u                                 /* (the registers: the SNES's; CPS-2 ignores them) */
	unsigned o = r16(0x00), a = 0x1000 + o, b = 0x1200 + o, c = 0x1400 + o;
	static const uint8_t ch[4] = { 0x40, 0x70, 0x50, 0x60 };
	const unsigned t[4] = { a, a, b, c };
	for (unsigned k = 0; k < 4; k++) {
		ppu(0x4302 | ch[k], t[k]); ppu(0x4303 | ch[k], t[k] >> 8);
		ppu(0x4305 | ch[k], t[k]); ppu(0x4306 | ch[k], t[k] >> 8);
		ppu(0x4308 | ch[k], t[k]); ppu(0x4309 | ch[k], t[k] >> 8);
	}
	static const uint8_t r[] = { 0x40, 0x02, 0x41, 0x1b, 0x44, 0x00, 0x47, 0x00, 0x50, 0x02, 0x51, 0x1c, 0x54, 0x00,
		0x57, 0x00, 0x60, 0x02, 0x61, 0x1d, 0x64, 0x00, 0x67, 0x00, 0x70, 0x02, 0x71, 0x1e, 0x74, 0x00, 0x77, 0x00,
		0x30, 0x00, 0x31, 0x31, 0x32, 0x5d, 0x35, 0x5d, 0x38, 0x5d, 0x33, 0x59, 0x36, 0x59, 0x39, 0x59, 0x34, 0xec,
		0x37, 0xec, 0x20, 0x00, 0x21, 0x32, 0x22, 0x2b, 0x25, 0x2b, 0x28, 0x2b, 0x23, 0x59, 0x26, 0x59, 0x29, 0x59,
		0x24, 0xec, 0x27, 0xec };
	for (unsigned k = 0; k < sizeof r; k += 2) ppu(0x4300 | r[k], r[k + 1]);
	ppu(0x420c, 0xfc);
#endif
	w8(0x0546, r8(0x0546) ^ 1);
}
/* $EC:5B4C: the crawl's next two letters (the script's bytes from $0460, a nonzero one first) into the sprites'
 * tiles at $0464 (each letter two 8x8s of the font made by $EC:5ACD at $7F:4000, a column apart: 16 rows); twelve
 * a line, ten lines, then $046C */
static unsigned sw7f(unsigned x) { return r7f(0xce00 + x) | r7f(0xce00 + x + 1) << 8; }
static unsigned glyph(unsigned c) { return ((((c & 0xf0) << 1) + (c & 0x0f)) << 5) + 0x4000; }
static void glyph_dma(void)
{
	shell_dma_params(r16(0x00), r16(0x02), 0x7f, 0x20);
	shell_vram_dma(r16(0x00), 0x7f0000u | r16(0x02), 0x20);
}
static void letters(void)
{
	unsigned c;
	for (;;) {
		w16(0x00, r16(0x0464));
		c = r7f(0xce00 + r16(0x0460));
		if (c) break;
		w16(0x0460, r16(0x0460) + 1);
	}
	for (int k = 0; k < 2; k++) {
		if (k) {
			w16(0x00, r16(0x0464) + 0x10);
			w16(0x0460, r16(0x0460) + 1);
			c = r7f(0xce00 + r16(0x0460));
		}
		w16(0x02, glyph(c));
		glyph_dma();
		w16(0x00, r16(0x00) + 0x100);
		w16(0x02, r16(0x02) + 0x200);
		glyph_dma();
	}
	w16(0x0460, r16(0x0460) + 1);
	w16(0x046a, r16(0x046a) + 1);
	if (r16(0x046a) >= 0x0c) {
		w16(0x046a, 0);
		w16(0x0468, r16(0x0468) + 1);
		w16(0x045e, 0);
		unsigned n = r16(0x0468);
		if (n >= 0x0a) {
			w16(0x0464, 0x6000);
			w16(0x046a, 0);
			w16(0x046c, r16(0x046c) + 1);
			return;
		}
		w16(0x0464, r16(0x0464) + cart16(0xec5c8d + n * 2));
		return;
	}
	unsigned a = (r16(0x0464) + 0x20) & 0xffff;
	if (a & 0x100) a = (a + 0x300) & 0xffff;
	w16(0x0464, a);
}
/* $EC:543A ($0429 = $0D): the matrix's centre, the fixed colour, the HDMA, the letters when a line starts, the
 * plane's palette (the cycle $0560 bit 15: every 9 frames the next of 14, $EE:F79F + the table $EC:552E) */
void shell_543a(void)
{
	unsigned s = r16(0x0429);
	if (s == 0x11) not_ported(0xec544c);
	if (s != 0x0d) return;
	ppu(0x211f, r8(0x0540)); ppu(0x211f, r8(0x0541));
	ppu(0x2120, r8(0x0542)); ppu(0x2120, r8(0x0543));
	ppu(0x2132, r8(0x043f));
	m7_hdma();
	if (r16(0x045e)) {
		letters();
		if (r16(0x0468) >= 0x0a) w16(0x0468, 0);
	}
	if (!(r16(0x0560) & 0x8000)) return;
	if (r16(0x0562) == 9) {
		w16(0x0562, 0);
		unsigned k = r16(0x0560) & 0x7fff;
		if (k >= 0x0e) { w16(0x0560, 0x8000); k = 0; }
		shell_cgram_dma(0x00, 0xee0000u | ((cart16(0xec552e + k * 2) + 0xf79f) & 0xffff), 0x20);
		w16(0x0560, r16(0x0560) + 1);
	}
	w16(0x0562, r16(0x0562) + 1);
}
/* $EC:5ACD: the font at $7F:0000 (2 bpp) made 4 bpp at $7F:4000 (each tile's 16 bytes, then 16 zeros); the crawl's
 * text from the script's scene 0 (its first op's string); its first ten lines' letters */
static void crawl_font(void)
{
#if RAM_SIZE > 0x10000u                                 /* (CPS-2: the converted font is in ROM, scene_assets) */
	for (unsigned x = 0, y = 0; x < 0x8000; ) {
		for (int k = 0; k < 8; k++, x += 2, y += 2) w16(0x14000 + x, r16(0x10000 + y));
		for (int k = 0; k < 8; k++, x += 2) w16(0x14000 + x, 0);
	}
	w16(0x00, 0);
#else
	w16(0x00, 0);
#endif
	w16(0x045e, 0x8000);
	w16(0x0460, sw7f(sw7f(1) + 4));
	w16(0x0464, 0x6000);
	w16(0x046a, 0);
	w16(0x0468, 0);
	do letters(); while (r16(0x0468) < 0x0a);
	w16(0x0468, 0);
}
/* $EC:5968 (A = 0) / $EC:5A29: the plane's 4 bpp tiles at $7E:6000 made 8 bpp (a byte a pixel) at $7E:2000, sent to
 * VRAM's high bytes; the map ($7E:8010: 32 x 32 tiles, every other byte) to the low bytes of its top left corner.
 * CPS-2: the plane is drawn from frames converted at build time (scene_assets), so neither runs there. */
static void plane_art(void)
{
	w16(0x08, 0);
#if RAM_SIZE > 0x10000u
	for (unsigned x = 0; x < 0x4000; x += 2) w16(0x2000 + x, 0);
	w16(0x00, 0); w16(0x02, 0); w16(0x04, 0x80);
	for (;;) {
		w8(0x06, 0);
		unsigned x = r16(0x00), m = r8(0x04);
		if (r8(0x6000 + x) & m) w8(0x06, r8(0x06) | 1);
		if (r8(0x6001 + x) & m) w8(0x06, r8(0x06) | 2);
		if (r8(0x6010 + x) & m) w8(0x06, r8(0x06) | 4);
		if (r8(0x6011 + x) & m) w8(0x06, r8(0x06) | 8);
		w8(0x2000 + r16(0x02), r8(0x06));
		w16(0x02, r16(0x02) + 1);
		w16(0x04, r16(0x04) >> 1);
		if (r16(0x04)) continue;
		w16(0x04, 0x80);
		w16(0x00, r16(0x00) + 2);
		if (r16(0x00) & 0x0f) continue;
		w16(0x00, r16(0x00) + 0x10);
		if (r16(0x00) >= 0x2000) break;
	}
	ppu(0x2115, 0x80);
	for (unsigned x = 0; x < 0x4000; x++) shell_vram_byte(x, r8(0x2000 + x), 1);
	ppu(0x2115, 0);
	w8(0x00, 0); w8(0x01, 0);
	unsigned v = 0;
	for (unsigned x = 0, n = 0; x < 0x800; x += 2) {
		shell_vram_byte(v++, r8(0x8010 + x), 0);
		if (++n == 0x20) { n = 0; w16(0x00, r16(0x00) + 0x80); v = r16(0x00); }
	}
#endif
}
/* step $0C ($EC:1F42): the crawl's screen */
static void crawl(void)
{
	blank();
	static const uint8_t r[] = { 0x05, 0x07, 0x1a, 0x80, 0x07, 0x58, 0x08, 0x58, 0x0b, 0x44, 0x01, 0x63, 0x2c, 0x13,
		0x30, 0x00, 0x31, 0x90, 0x32, 0xe0 };
	for (unsigned k = 0; k < sizeof r; k += 2) ppu(0x2100 | r[k], r[k + 1]);
	w8(0x043f, 0xe0);
	w16(0x053a, 0); w16(0x0544, 0); w16(0x0540, 0x80); w16(0x0542, 0x54);
	w16(0x0404, 0); w16(0x0414, 0x1ff0);
	ppu(0x210d, 0); ppu(0x210d, 0); ppu(0x210e, 0xf0); ppu(0x210e, 0x1f);
	w16(0x053c, 0x0a00); w16(0x053e, 0x0a00);
	shell_vram_fill_p(0x0000, 0x8000);
	shell_unpack_to(0xef2330, 0x7fce00);
	shell_unpack_to(0xef3a2a, 0x7f0000);
	crawl_font();
	shell_unpack_to(0xebdb30, 0x7e6000);
	shell_unpack_to(0xefbdbb, 0x7e8000);
	plane_art();
	shell_dma_params(0x0000, 0xf79f, 0x00ee, 0x0020);
	shell_cgram_dma(0x00, 0xeef79f, 0x20);
	shell_dma_params(0x00c0, 0xb9e9, 0x00ed, 0x0008);
	shell_cgram_dma(0xc0, 0xedb9e9, 0x08);
	w16(0x0464, 0x6000); w16(0x046a, 0); w16(0x0468, 0); w16(0x046c, 0);
	w16(0x0560, 0x8000); w16(0x0562, 0);
	w16(0x0429, r16(0x0429) + 1);
	w16(0x042d, 0); w16(0x042f, 0);
	w16(0x046f, 1);                                    /* the text's slots: the first on, their y, x, sprites, tiles */
	for (unsigned s = 0; s < 0x0a; s += 2) { w16(0x048b + s, 0xe0); w16(0x04a7 + s, 0x20); }
	w16(0x04c3, 0x22); w16(0x04c7, 0x22); w16(0x04cb, 0x22); w16(0x04c5, 0x23); w16(0x04c9, 0x23);
	w16(0x04df, 0); w16(0x04e1, 0); w16(0x04e3, 0xc0); w16(0x04e5, 0xc0); w16(0x04e7, 0x180);
	w8(0x0546, 0);
	m7_tables();
	shell_0b9c();
	shell_0e40();
	ppu(0x2100, 0); w8(0x05b2, 0); ppu(0x4200, 0x81);
	shell_543a();
	shell_fade_in(1);
	w8(0x0424, 0x0f);
	m7_tables();
}
/* the crawl's end (and Start's): the colour math and the slots off, the letters' state back */
static void crawl_clear(void)
{
	ppu(0x420c, 0); ppu(0x2130, 0); ppu(0x2131, 0); ppu(0x2132, 0);
	w8(0x043f, 0);
	for (unsigned s = 0; s < 0x0a; s += 2) w16(0x046f + s, 0);
	w16(0x0560, 0); w16(0x0562, 0); w16(0x045c, 0); w16(0x045e, 0);
	w16(0x0464, 0x6000); w16(0x046a, 0); w16(0x0468, 0); w16(0x046c, 0);
}
/* step $0D ($EC:2178) */
static void crawl_run(void)
{
	if (r8(0x1f0a) & 0x04) not_ported(0xec2183);
	if (pads() & 0x1000) {                             /* Start: the SNES's menu (step 2) */
		w16(0x0429, 2); w16(0x0427, 0x8000); w16(0x045c, 0);
		w8(0x1f10, 0xff);
		shell_fade_out(r8(0x0424), 1);
		crawl_clear();
		return;
	}
	switch (r16(0x042d)) {
	case 0:                                            /* the plane nearer, 2,048 frames */
		if (r16(0x042f) < 0x0800) {
			w16(0x042f, r16(0x042f) + 1);
			if (r16(0x053c) != 0x0180) w16(0x053c, r16(0x053c) - 2);
		} else {
			w16(0x0560, r16(0x0560) & 0x7fff);
			w16(0x042f, 0);
			w16(0x042d, r16(0x042d) + 1);
		}
		m7_tables();
		return;
	case 1:                                            /* a fade, a step each 8 frames */
		if (r16(0x042f) == 8) {
			w16(0x042f, 0);
			unsigned a = r8(0x0424);
			if (!a) {
				w16(0x042d, 0); w16(0x042f, 0);
				m7_tables();
				w16(0x0429, r16(0x0429) + 1);
				w8(0x0424, 0);
				crawl_clear();
				return;
			}
			a--;
			w8(0x0424, a); ppu(0x2100, a); w8(0x05b2, a);
		}
		w16(0x042f, r16(0x042f) + 1);
		m7_tables();
		return;
	case 2: m7_tables(); return;
	default: not_ported(0xec220e);
	}
}

/* ---------------------------------------------------------------- $0E / $0F: the story's pictures (scene 1) */
static void story(void)
{
	blank();
	snd_command(0x02, 0x31);
	w16(0x05a4, 0xa001);
	shell_0fa6();
	shell_0fbb();
	w16(0x05aa, 0); w16(0x05ac, 0); w16(0x05bb, 0);
	w16(0x05a6, 1);
	w16(0x05ae, 0); w16(0x05b0, 0); w16(0x045c, 0); w16(0x0793, 0);
	shell_unpack_to(0xef3a2a, 0x7e2000);
	shell_vram_dma_p(0x7000, 0x7e2000, 0x2000);
	shell_cgram_dma_p(0x00, 0xedb9c9, 0x20);
	shell_unpack_to(0xed0000, 0x7e2000);
	shell_unpack_to(0xed7294, 0x7f0000);
	shell_unpack_to(0xef2330, 0x7fce00);
	w16(0x0429, r16(0x0429) + 1);
	w16(0x0425, 0);
	lift();
}
static void story_run(void)
{
	if (r8(0x1f0a) & 0x04) not_ported(0xec2405);
	if (!(pads() & 0x1000)) return;
	w16(0x0429, 2); w16(0x0427, 0x8000);               /* Start: the SNES's menu */
	shell_0fa6();
	shell_0fbb();
	w16(0x05a4, 0); w16(0x05a6, 1); w16(0x05aa, 0); w16(0x05ac, 0); w16(0x045c, 0);
	w8(0x1f10, 0xff);
	shell_fade_out(r8(0x0424), 1);
	ppu(0x2123, 0); ppu(0x2124, 0); ppu(0x2125, 0); ppu(0x212e, 0); ppu(0x420c, 0);
}

int shell_intro_step(unsigned at)
{
	switch (at) {
	case 0x38c9: licence(); return 1;                  /* $43 */
	case 0x3a32:                                       /* $44 */
		if (r16(0x0444)) { w16(0x0444, r16(0x0444) - 1); return 1; }
		w16(0x0427, 0x8000);
		shell_fade_out(0x0f, 2);
		return 1;
	case 0x1cbc: capcom(); return 1;                   /* 0 */
	case 0x1dea: capcom_run(); return 1;               /* 1 */
	case 0x1f42: crawl(); return 1;                    /* $0C */
	case 0x2178: crawl_run(); return 1;                /* $0D */
	case 0x22d4: story(); return 1;                    /* $0E */
	case 0x23fa: story_run(); return 1;                /* $0F */
	}
	return 0;
}
