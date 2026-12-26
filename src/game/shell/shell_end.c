/* The ending's steps of the shell ($0429 $39-$42, $EC:3293-$EC:38C0: the game enters them with $1F00 = $30), read
 * from the 65816 code and matched against Mesen2 recordings as shell.c (docs/endings.md: what plays for which
 * difficulty $1F11, route $1F74 and character $1F75).
 *
 *   $39  page 1, the character's and route's ($A006-$A00B; Easy goes straight to $3E), its music
 *   $3A  it plays (the script; its end op moves on)
 *   $3B  Normal and Easy go to $3E; Hard and Expert: page 2, the route's epilogue ($A00C / $A00D, with END)
 *   $3C  it plays
 *   $3D  a fade out
 *   $3E  CONGRATULATIONS / THANKS FOR PLAYING (and LET'S PLAY NEXT LEVEL. but on Expert) on BG3, the character's
 *        page ($B004-$B007) from the second script block $EF:35AB
 *   $3F  it plays
 *   $40  PRESENTED BY and the CAPCOM picture, faded in
 *   $41  nothing: the SNES stays on it (the platform leaves it)
 *   $42  the shell's exit */
#include "shell.h"
#include "../engine/mem.h"
#include "../engine/stage.h"

static void ppu(unsigned reg, unsigned v) { shell_ppu(reg, v & 0xff); }
static void blank(void) { ppu(0x2100, 0x80); w8(0x05b2, 0x80); ppu(0x4200, 0); }
static void lift(void) { ppu(0x2100, 0); w8(0x05b2, 0); ppu(0x4200, 0x81); }
/* $EC:16EF: VRAM from $00 filled with zeros, $02 bytes ($00 cleared) */
void shell_vram_fill_p(unsigned v, unsigned n)
{
	w16(0x00, v); w16(0x02, n);
	w16(0x00, 0);
	shell_vram_fill(v, n);
}
/* $EC:1687 / $EC:16BE: a DMA to VRAM / CGRAM now ($18 the address, $1A / $1C the source, $1E the size) */
void shell_vram_dma_p(unsigned v, uint32_t src, unsigned n)
{
	shell_dma_params(v, src & 0xffff, src >> 16, n);
	shell_vram_dma(v, src, n);
}
void shell_cgram_dma_p(unsigned c, uint32_t src, unsigned n)
{
	shell_dma_params(c, src & 0xffff, src >> 16, n);
	shell_cgram_dma(c, src, n);
}
/* the scene's counters cleared for a page ($EC:33B1's and the like) */
static void page_reset(void)
{
	w16(0x05aa, 0); w16(0x05ac, 0); w16(0x05bb, 0);
	w16(0x05a6, 1);
	w16(0x05ae, 0); w16(0x05b0, 0); w16(0x045c, 0);
}
/* $EC:1D6B: the BG registers of the menus' screens (mode 1, BG1-3 maps $5000 / $5400 / $5800, BG1-2 tiles at 0 /
 * $2000, BG3's at $4000, the sprites' at $6000, no colour math, BG1-3 and the sprites on), the scrolls at 0 */
void shell_regs_1d6b(void)
{
	static const uint8_t r[] = { 0x05, 0x09, 0x07, 0x50, 0x08, 0x54, 0x09, 0x58, 0x0b, 0x20, 0x0c, 0x04, 0x01, 0x63,
		0x03, 0x80, 0x30, 0x00, 0x31, 0x00, 0x32, 0x00, 0x33, 0x00, 0x2c, 0x17 };
	for (unsigned k = 0; k < sizeof r; k += 2) ppu(0x2100 | r[k], r[k + 1]);
	for (unsigned g = 0x0d; g <= 0x12; g++) { ppu(0x2100 | g, 0); ppu(0x2100 | g, 0); }
	static const uint16_t sc[] = { 0x0404, 0x0414, 0x0406, 0x0416, 0x0408, 0x0418 };
	for (unsigned k = 0; k < 6; k++) w16(sc[k], 0);
}
/* $EC:1783: a line of text ($5C ends it) from $04:$02 to the map at $00, palette $06 ($06 becomes the attribute byte:
 * palette << 2 | priority | the tiles' $100); $08 nonzero: big letters' top halves (not used here) */
void shell_text_line(unsigned at, unsigned src, unsigned pal)
{
	w16(0x00, at); w16(0x02, src); w16(0x04, 0xec); w16(0x06, pal); w16(0x08, 0);
	w16(0x06, ((r16(0x06) << 2) | 0x21) & 0xffff);
	ppu(0x2115, 0x80);
	for (unsigned x = src, v = at;; x++, v++) {
		unsigned c = cart8(0xec0000 | x);
		if (c == 0x5c) break;
		shell_vram_word(v, c | r8(0x06) << 8);
	}
}
/* $EC:17DC: a line of big letters (2 x 2 tiles: (c - $40) x 4 + $80 on) from $04:$02 to the map at $00, palette $06 */
static void text_big(unsigned at, unsigned src, unsigned pal)
{
	w16(0x00, at); w16(0x02, src); w16(0x04, 0xec); w16(0x06, pal);
	w16(0x06, ((r16(0x06) << 2) | 0x21) & 0xffff);
	for (unsigned x = src;; x++) {
		ppu(0x2115, 0x80);
		unsigned c = cart8(0xec0000 | x), v = r16(0x00), a = r8(0x06) << 8;
		if (c == 0x5c) break;
		unsigned t = ((c - 0x40) * 4 + 0x80) & 0xff;
		w8(0x08, t);
		shell_vram_word(v, t | a);
		w8(0x08, r8(0x08) + 1);
		shell_vram_word(v + 1, r8(0x08) | a);
		w8(0x08, r8(0x08) + 1);
		shell_vram_word(v + 0x20, r8(0x08) | a);
		w8(0x08, r8(0x08) + 1);
		shell_vram_word(v + 0x21, r8(0x08) | a);
		w16(0x00, v + 2);
	}
}
/* $EC:1B49: a VRAM queue entry ($0360 + $03D0: address $00, size $02, source $04, bank $06) */
static void vram_queue(void)
{
	unsigned x = r16(0x03d0);
	w16(0x0360 + x, r16(0x00)); w16(0x0362 + x, r16(0x02)); w16(0x0364 + x, r16(0x04));
	w8(0x0366 + x, r8(0x06));
	w16(0x03d0, x + 7);
}
/* $EC:19AB: the picture unpacked at $7F:0000 placed as op $8D (its palette and tiles queued, its map words on BG1 /
 * BG2 by $0934 at ($0936, $0938)) */
void shell_picture_0(void)
{
	#define B7F(o) r7f(o)
	#define W7F(o) (B7F(o) | B7F((o) + 1) << 8)
	w16(0x093a, B7F(0)); w16(0x093c, B7F(1)); w16(0x093e, B7F(2));
	w16(0x00, (r16(0x093e) << 5) & 0xffff);
	w16(0x0940, W7F(3)); w16(0x0942, W7F(5)); w16(0x0944, W7F(7)); w16(0x0946, W7F(9));
	#undef B7F
	#undef W7F
	w16(0x082a, r16(0x0826));
	w16(0x02, r16(0x00)); w16(0x00, r16(0x0824)); w16(0x04, r16(0x0944)); w16(0x06, 0x7f);
	shell_cgram_queue();                               /* $EC:1B71 */
	w16(0x0824, ((r16(0x02) >> 1) + r16(0x0824)) & 0xffff);
	w16(0x0828, (r16(0x093e) + r16(0x0828)) & 0xffff);
	w16(0x00, r16(0x081e)); w16(0x02, r16(0x0940)); w16(0x04, r16(0x0946)); w16(0x06, 0x7f);
	vram_queue();
	w16(0x081e, ((r16(0x0940) >> 1) + r16(0x081e)) & 0xffff);
	w16(0x0826, ((r16(0x0940) >> 5) + r16(0x0826)) & 0xffff);
	w16(0x00, 0);
	unsigned a = r16(0x0936);
	if (a >= 0x20) a = a - 0x20 + 0x400;
	w16(0x00, a);
	a = r16(0x0938);
	a = a >= 0x20 ? ((a - 0x20) << 5) + 0x800 : a << 5;
	w16(0x00, (a + r16(0x00)) & 0xffff);
	w16(0x0c, 0);
	if (!r16(0x0934)) { w16(0x0c, 0x2000); a = r16(0x0820) + r16(0x00); }
	else a = r16(0x0822) + r16(0x00);
	w16(0x00, a & 0xffff); w16(0x0a, a & 0xffff);
	unsigned y = r16(0x0942);
	ppu(0x2115, 0x80);
	w16(0x02, r16(0x093c)); w16(0x04, r16(0x0938));
	for (;;) {
		w16(0x06, r16(0x093a)); w16(0x08, r16(0x0936));
		for (;;) {
			unsigned m = r7f(y) | r7f(y + 1) << 8;
			if (m & 0x03ff) shell_vram_word(r16(0x00), (m + r16(0x082a) + r16(0x082c) + r16(0x0c)) & 0xffff);
			y = (y + 2) & 0xffff;
			w16(0x06, r16(0x06) - 1);
			if (!r16(0x06)) break;
			w16(0x08, r16(0x08) + 1);
			w16(0x00, r16(0x00) + (r16(0x08) == 0x20 ? 0x03e1 : 1));
		}
		w16(0x02, r16(0x02) - 1);
		if (!r16(0x02)) break;
		w16(0x04, r16(0x04) + 1);
		w16(0x00, (r16(0x0a) + (r16(0x04) == 0x20 ? 0x0420 : 0x20)) & 0xffff);
		w16(0x0a, r16(0x00));
	}
}
/* $EC:0321: a fade in, y frames a step ($0424 the brightness, 0 to 15) */
void shell_fade_in(unsigned y)
{
	for (unsigned a = 0; a < 0x10; a++) {
		w8(0x0424, a);
		ppu(0x2100, a);
		for (unsigned x = y; x; x--) shell_vblank();
	}
	ppu(0x2100, 0x0f); w8(0x05b2, 0x0f);
}
/* the music of the page ($1F0A bit 4: off) */
static void music(unsigned song) { if (!(r8(0x1f0a) & 0x10)) snd_command(0x01, song); }

/* $EC:359B: CONGRATULATIONS: the screen (BG3's text in the font $ED:BA31, its palettes $EC:FC08), the character's
 * page $B004-$B007 from the script block $EF:35AB, the next step */
static void congratulations(void)
{
	shell_regs_1d6b();
	ppu(0x212c, 0x17); ppu(0x2101, 0x62); ppu(0x210c, 0x06); ppu(0x2105, 0x01);
	shell_vram_fill_p(0x0000, 0x8000);
	shell_vram_fill_p(0x4000, 0x8000);
	shell_0f1a();
	shell_unpack_to(0xedba31, 0x7e2000);
	shell_vram_dma_p(0x6800, 0x7e2000, 0x1000);
	shell_cgram_dma_p(0x00, 0xecfc08, 0x40);
	text_big(0x5921, 0x371c, 3);                       /* CONGRATULATIONS */
	shell_text_line(0x59a7, 0x372c, 1);                      /* THANKS FOR PLAYING. */
	if (r8(0x1f11) != 3) shell_text_line(0x5a05, 0x374d, 1); /* LET'S PLAY NEXT LEVEL. */
	w16(0x0425, 0);
	w16(0x0429, r16(0x0429) + 1);
	w16(0x0444, 0x01e0);
	static const uint16_t page[4] = { 0xb004, 0xb005, 0xb006, 0xb007 };
	unsigned c = r16(0x1f75) & 0xff;
	w16(0x05a4, page[c >= 1 && c <= 3 ? c - 1 : 3]);
	page_reset();
	shell_unpack_to(0xef35ab, 0x7fce00);
	shell_0e74();
	shell_0eca();
	lift();
}

int shell_end_step(unsigned at)
{
	switch (at) {
	case 0x3293: {                                     /* $39: page 1 */
		blank();
		unsigned c = r8(0x1f75);
		if (!r8(0x1f11)) {                             /* Easy: straight to the congratulations */
			w16(0x0429, 0x3e);
			music(r16(0x1f75) & 1 ? 0x25 : 0x26);
			congratulations();
			return 1;
		}
		static const uint16_t pg[2][3] = { { 0xa006, 0xa008, 0xa00a }, { 0xa007, 0xa009, 0xa00b } };
		unsigned route = r8(0x1f74) ? 1 : 0;
		w16(0x05a4, pg[route][!(c & 1) ? 0 : c == 1 ? 1 : 2]);
		music(c & 1 ? 0x25 : 0x26);
		shell_0fa6();
		shell_0fbb();
		page_reset();
		shell_unpack_to(0xef3a2a, 0x7e2000);
		shell_vram_dma_p(0x7000, 0x7e2000, 0x2000);
		shell_cgram_dma_p(0x00, 0xedb9c9, 0x20);
		shell_unpack_to(0xed0000, 0x7e2000);
		shell_unpack_to(0xed7294, 0x7f0000);
		shell_unpack_to(0xef2330, 0x7fce00);
		w16(0x0429, r16(0x0429) + 1);
		w16(0x0425, 0);
		lift();
		return 1;
	}
	case 0x34b1: case 0x3764: case 0x38bd: return 1;  /* $3A / $3C, $3F, $41: the page plays (or nothing) */
	case 0x34b4:                                       /* $3B: page 2 (Hard, Expert) or the congratulations */
		blank();
		if (r8(0x1f11) < 2) {
			w16(0x0429, 0x3e);
			shell_0fa6();
			shell_0fbb();
			w16(0x05a4, 0); w16(0x05a6, 1); w16(0x05aa, 0); w16(0x05ac, 0); w16(0x045c, 0);
			ppu(0x2123, 0); ppu(0x2124, 0); ppu(0x2125, 0); ppu(0x212e, 0); ppu(0x420c, 0);
			congratulations();
			return 1;
		}
		w16(0x05a4, r8(0x1f74) ? 0xa00d : 0xa00c);
		shell_0fa6();
		shell_0fbb();
		page_reset();
		w16(0x0429, r16(0x0429) + 1);
		w16(0x0425, 0);
		lift();
		return 1;
	case 0x3551:                                       /* $3D: a fade out */
		shell_fade_out(r8(0x0424), 1);
		shell_0fa6();
		shell_0fbb();
		w16(0x0429, r16(0x0429) + 1);
		w16(0x05a4, 0); w16(0x05a6, 1); w16(0x05aa, 0); w16(0x05ac, 0); w16(0x045c, 0);
		ppu(0x2123, 0); ppu(0x2124, 0); ppu(0x2125, 0); ppu(0x212e, 0); ppu(0x420c, 0);
		return 1;
	case 0x358c:                                       /* $3E: the congratulations */
		blank();
		congratulations();
		return 1;
	case 0x3767:                                       /* $40: PRESENTED BY CAPCOM */
		blank();
		shell_regs_1d6b();
		ppu(0x212c, 0x05);
		shell_vram_fill_p(0x0000, 0x8000);
		shell_vram_fill_p(0x4000, 0x8000);
		shell_unpack_to(0xedba31, 0x7e2000);
		shell_vram_dma_p(0x4800, 0x7e2000, 0x1000);
		shell_cgram_dma_p(0x00, 0xebec81, 0x40);
		shell_text_line(0x594a, 0x3740, 1);                  /* PRESENTED BY */
		shell_0f1a();
		w16(0x081e, 0x0010); w16(0x0820, 0x5000); w16(0x0822, 0x5400); w16(0x0824, 0x0010);
		w16(0x0826, 0); w16(0x0828, 1); w16(0x082a, 0); w16(0x082c, 0x0400);
		w16(0x0934, 0); w16(0x0936, 0x0a); w16(0x0938, 0x0f);
		shell_unpack_to(0xebecc1, 0x7f0000);
		shell_picture_0();                                   /* the CAPCOM picture */
		w16(0x0425, 0);
		w16(0x0429, r16(0x0429) + 1);
		w16(0x0444, 0x012c);
		w16(0x0414, 0x0018);
		shell_0e74();
		shell_0eca();
		shell_scroll();
		lift();
		shell_fade_in(1);
		return 1;
	case 0x38c0:                                       /* $42: the shell's exit */
		w16(0x0427, 0x8000);
		return 1;
	}
	return 0;
}
