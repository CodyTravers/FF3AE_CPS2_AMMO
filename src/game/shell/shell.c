/* The SNES's shell (bank $EC): its own frame loop ($EC:0279), which plays the cutscenes between stages (and on the
 * SNES the title, the select and the continue, which FF2AE's arcade shell replaces here). Read from the 65816 code
 * (tools/re/dis65816.py, coverage captures/scene/s20r/exec.tsv) and matched frame by frame against Mesen2
 * recordings (session.lua SHELL=1: one slice per pass of the loop top $EC:027F; tools/harness/ff3_check.c).
 *
 * A scene is a step number in $0429 ($EC:1B99's table): every scene uses three steps, the same three routines
 * ($305D set up, $31E2 run, $3248 end); the set-up puts the scene ($A000 + n) in $05A4, which the loop's other
 * parts play. */
#include "shell.h"
#include "../engine/mem.h"
#include "../engine/stage.h"

/* $EC:023B: wait for the vertical blank ($1FFE, set by the NMI) */
void shell_vblank(void)
{
	w16(0x1ffe, 0);
	shell_wait_frame();
	w16(0x1ffe, 0);
}
/* $EC:038E: fade out from brightness a, y frames a step ($0424 the brightness; it is left at 1 from a > 0) */
void shell_fade_out(unsigned a, unsigned y)
{
	for (;;) {
		w8(0x0424, a);
		shell_brightness(a);
		for (unsigned x = y; x; x--) shell_vblank();
		if (!r8(0x0424) || !(a = (a - 1) & 0xff)) break;
	}
	shell_brightness(0);
	w8(0x05b2, 0);
}
/* $EC:0FA6 / $EC:0FBB: clear $046F-$048A and $05BD-$05DC, $077D / $077E */
void shell_0fa6(void) { for (unsigned y = 0; y < 0x1c; y += 2) w16(0x046f + y, 0); }
void shell_0fbb(void)
{
	for (unsigned y = 0; y < 0x20; y += 2) w16(0x05bd + y, 0);
	w8(0x077d, 0); w8(0x077e, 0);
}
/* $EC:0604 / $EC:0618: the SNES's multiplier and divider (8-bit A x 8-bit Y; 16-bit A / 8-bit Y: x / 0 = $FFFF) */
unsigned shell_mul8(unsigned a, unsigned y) { return ((a & 0xff) * (y & 0xff)) & 0xffff; }
unsigned shell_div(unsigned a, unsigned y, unsigned *rem)
{
	a &= 0xffff; y &= 0xff;
	if (!y) { *rem = a; return 0xffff; }
	*rem = a % y;
	return a / y;
}
/* $C0:E024 (= $E81D): unpack the block at src into dst (through $1E04-$1E09). On CPS-2 (work RAM up to $8000) the
 * platform's shell_unpack instead: the blocks for $7F are pre-unpacked in ROM, those for $7E:2000 go only to VRAM */
void shell_unpack_to(uint32_t src, uint32_t dst)
{
#if RAM_SIZE > 0x10000u
	w8(0x1e04, src); w8(0x1e05, src >> 8); w8(0x1e06, src >> 16);
	w8(0x1e07, dst); w8(0x1e08, dst >> 8); w8(0x1e09, dst >> 16);
	unpack();
#else
	shell_unpack(src, dst);
#endif
}
/* the DMA routines' parameters in the direct page ($18 VRAM / CGRAM address, $1A source, $1C its bank, $1E size) */
void shell_dma_params(unsigned a, unsigned src, unsigned bank, unsigned n)
{
	w16(0x18, a); w16(0x1a, src); w16(0x1c, bank); w16(0x1e, n);
}

/* step $2D / $30 / $33 / $36 ($EC:305D): a scene's set-up: the screen off, the scene ($A000 + 2..5) into $05A4,
 * its music (sound command 1, $2E; not with $1F0A bit 4), the work areas cleared, its graphics, palette, map and
 * script blocks unpacked and sent, the next step */
static void scene_setup(void)
{
	w8(0x05b2, 0x80);
	shell_brightness(0x80);
	unsigned s = r16(0x0429);
	static const struct { uint16_t step, scene; uint8_t music; } T[4] = {
		{ 0x2d, 0xa002, 1 }, { 0x30, 0xa003, 1 }, { 0x33, 0xa004, 1 }, { 0x36, 0xa005, 0 } };
	for (unsigned k = 0; k < 4; k++) {
		if (s != T[k].step) continue;
		w16(0x05a4, T[k].scene);
		if (T[k].music && !(r8(0x1f0a) & 0x10)) snd_command(0x01, 0x2e);
		if (s == 0x33) w16(0x0798, 0x8001);
	}
	shell_0fa6();
	shell_0fbb();
	w16(0x05aa, 0); w16(0x05ac, 0); w16(0x05bb, 0);
	w16(0x05a6, 1);
	w16(0x05ae, 0); w16(0x05b0, 0); w16(0x045c, 0);
	shell_unpack_to(0xef3a2a, 0x7e2000);
	shell_dma_params(0x7000, 0x2000, 0x007e, 0x1000);
	shell_vram_dma(0x7000, 0x7e2000, 0x1000);
	shell_dma_params(0x0000, 0xb9c9, 0x00ed, 0x0020);
	shell_cgram_dma(0x00, 0xedb9c9, 0x20);
	shell_unpack_to(0xed0000, 0x7e2000);
	shell_unpack_to(0xed7294, 0x7f0000);
	shell_unpack_to(0xef2330, 0x7fce00);
	w16(0x0429, r16(0x0429) + 1);
	w16(0x0425, 0);
	shell_brightness(0);
	w8(0x05b2, 0);
}
/* the scene's end ($EC:31F2 on Start, $EC:3248 when it is over): fade out (a frame a step on Start, two at the
 * end), the shell's exit ($0427), the work areas and the scene cleared, the sound stopped */
static void scene_end(unsigned frames)
{
	shell_fade_out(r8(0x0424), frames);
	w16(0x0427, 0x8000);
	shell_0fa6();
	shell_0fbb();
	w16(0x05a4, 0);
	w16(0x05a6, 1);
	w16(0x05aa, 0); w16(0x05ac, 0); w16(0x045c, 0); w16(0x0798, 0);
	snd_command(0x00, 0x00);
	w8(0x1eaa, 0); w8(0x1eab, 0);                  /* (command 0, $C0:EDDF: the effects' ring emptied too) */
}

/* ---------------------------------------------------------------- the scene script ($EC:5CA1)
 * The script: the block unpacked to $7F:CE00 (from $EF:2330), a table of each scene's start then the scenes'
 * opcodes; $05AA the place, $05A6 the frames still to wait. Opcodes below $80 by the table $EC:5D21, from $80 by
 * $EC:5DB2; each goes on to the next (JMP $5D00) or ends the frame's run (RTS: a wait, the end). */
static unsigned sb(unsigned x) { return r7f(0xce00 + (x & 0xffff)); }          /* $7F:CE00 + x */
static unsigned sw(unsigned x) { return sb(x) | sb(x + 1) << 8; }
static void ppu(unsigned reg, unsigned v) { shell_ppu(reg, v & 0xff); }
/* $EC:5FE5: the window's HDMA tables ($0564 left edges, $056D right edges: line counts and edges) for the
 * rectangle x0 $00, y0 $02, x1 $04, y1 $06 ($08 the scratch); channels 4 / 5 to $2126 / $2127, $05B6 bits 4-5 */
void shell_window_tables(void)
{
	/* (a run of more than 127 lines: 127 of them, then the rest, the HDMA's line count being 7 bits) */
	unsigned y = 0, a = r8(0x02);
#define RUN(n, l, r) do { unsigned n_ = (n); \
		if (n_ >= 0x80) { w8(0x0564 + y, 0x7f); w8(0x056d + y, 0x7f); y++; \
			w8(0x0564 + y, l); w8(0x056d + y, r); y++; n_ = (n_ - 0x7f) & 0xff; } \
		w8(0x0564 + y, n_); w8(0x056d + y, n_); y++; \
		w8(0x0564 + y, l); w8(0x056d + y, r); y++; } while (0)
	if (a) RUN(a, 0xff, 0x00);
	a = (r8(0x06) - r8(0x02)) & 0xff;
	w8(0x08, a);
	RUN(a, r8(0x00), r8(0x04));
	a = (0xe0 - r8(0x06)) & 0xff;
	w8(0x08, a);
	RUN(a, 0xff, 0x00);
#undef RUN
	w8(0x0564 + y, 0); w8(0x056d + y, 0);
	static const uint8_t dma[] = { 0x40, 0x00, 0x41, 0x26, 0x42, 0x64, 0x45, 0x64, 0x48, 0x64, 0x43, 0x05, 0x46, 0x05,
		0x49, 0x05, 0x44, 0x00, 0x47, 0x00, 0x50, 0x00, 0x51, 0x27, 0x52, 0x6d, 0x55, 0x6d, 0x58, 0x6d, 0x53, 0x05,
		0x56, 0x05, 0x59, 0x05, 0x54, 0x00, 0x57, 0x00 };
	for (unsigned k = 0; k < sizeof dma; k += 2) ppu(0x4300 | dma[k], dma[k + 1]);
	w8(0x05b6, r8(0x05b6) | 0x30);
	ppu(0x420c, r8(0x05b6));
}
/* $EC:60F1: the colour window's HDMA (channel 6 from a table in the cart to $2132): scenes 2, $0C, $0D the table
 * $EC:6197 with $2131 = $20, scene 4 the same table, the others $EC:617A */
static void color_hdma(void)
{
	unsigned sc = r16(0x05a4) & 0xff, t = 0x617a;
	if (sc == 2 || sc == 0x0c || sc == 0x0d) ppu(0x2131, 0x20);
	if (sc == 2 || sc == 0x0c || sc == 0x0d || sc == 4) t = 0x6197;
	const uint8_t dma[] = { 0x60, 0x00, 0x61, 0x32, 0x62, t & 0xff, 0x65, t & 0xff, 0x68, t & 0xff, 0x63, t >> 8,
		0x66, t >> 8, 0x69, t >> 8, 0x64, 0xec, 0x67, 0xec };
	for (unsigned k = 0; k < sizeof dma; k += 2) ppu(0x4300 | dma[k], dma[k + 1]);
	w8(0x05b6, r8(0x05b6) | 0x40);
	ppu(0x420c, r8(0x05b6));
}
/* $EC:5D2D (opcodes $00 / $01): the scene is over: the next step, the shell's scene state cleared */
static void op_end(void)
{
	w16(0x0429, r16(0x0429) + 1);
	w16(0x042d, 0); w16(0x042f, 0); w16(0x0431, 0);
	w16(0x05a4, 0);
	w16(0x05a6, 1);
	w16(0x05aa, 0); w16(0x05ac, 0); w16(0x045c, 0);
	shell_0fa6();
	shell_0fbb();
}
/* the opcodes from $80 (the table $EC:5DB2); 1: go on, 0: the frame's run ends */
static int op_hi(unsigned op, unsigned x)
{
	switch (op) {
	case 0x80:                                         /* $5DEA: the screen off */
		ppu(0x2100, 0x80); w8(0x05b2, 0x80); w8(0x0424, 0x80); ppu(0x4200, 0);
		w16(0x05aa, x + 1);
		return 1;
	case 0x81:                                         /* $5E04: the screen on */
		ppu(0x2100, 0); w8(0x05b2, 0); w8(0x0424, 0); ppu(0x4200, 0x81);
		w16(0x05aa, x + 1);
		return 1;
	case 0x82:                                         /* $5E20: the BG mode ($2105, BG3 priority on) */
		ppu(0x2105, sb(x + 1) | 0x08);
		w16(0x05aa, x + 2);
		return 1;
	case 0x83: {                                       /* $5E3B: a BG's scroll ($0404 / $0414 + 2 n), sent now
		                                                * while the screen is off */
		x++;
		unsigned y = sb(x) * 2;
		w16(0x0404 + y, sw(x + 1));
		w16(0x0414 + y, sw(x + 3));
		w16(0x05aa, x + 5);
		if (r8(0x05b2) & 0x80) shell_scroll();
		return 1;
	}
	case 0x84: {                                       /* $5E6F: window 1's rectangle on a BG (byte 1: which), 0: off */
		x++;
		w16(0x05aa, x);                                /* (INC $05AA) */
		if (!(sb(x + 1) | sb(x + 2) | sb(x + 3) | sb(x + 4))) {
			w8(0x05b3, 0); w8(0x05b4, 0); w8(0x05b5, 0); w8(0x05b6, 0);
			ppu(0x2123, 0); ppu(0x2124, 0); ppu(0x212e, 0); ppu(0x420c, 0);
			w16(0x05aa, x + 5);
			return 1;
		}
		w8(0x00, sb(x + 1)); w8(0x02, sb(x + 2)); w8(0x04, sb(x + 3)); w8(0x06, sb(x + 4));
		unsigned k = sb(x);
		if (k >= 2) not_ported(0xec5eeb);
		static const uint8_t sel[4] = { 0x03, 0x30, 0x03, 0x30 }, main_[4] = { 0x01, 0x02, 0x04, 0x08 };
		w8(0x05b4, r8(0x05b4) | sel[k]); ppu(0x2123, r8(0x05b4));
		w8(0x05b3, r8(0x05b3) | main_[k]); ppu(0x212e, r8(0x05b3));
		shell_window_tables();
		w16(0x05aa, r16(0x05aa) + 5);
		return 1;
	}
	case 0x85: {                                       /* $5F1F: the colour window's rectangle (colour math), 0: off */
		x++;
		w16(0x05aa, x);
		if (!(sb(x) | sb(x + 1) | sb(x + 2) | sb(x + 3))) {
			w8(0x05b3, 0); w8(0x05b4, 0); w8(0x05b5, 0); w8(0x05b6, 0);
			ppu(0x2125, 0); ppu(0x212e, 0); ppu(0x420c, 0); ppu(0x2130, 0); ppu(0x2131, 0);
			w8(0x043f, 0); ppu(0x2132, 0);
			w16(0x05aa, x + 4);
			return 1;
		}
		w8(0x00, sb(x)); w8(0x02, sb(x + 1)); w8(0x04, sb(x + 2)); w8(0x06, sb(x + 3));
		ppu(0x2125, 0xc3);
		w8(0x05b3, r8(0x05b3) | 0x10); ppu(0x212e, r8(0x05b3));
		shell_window_tables();
		unsigned sc = r16(0x05a4) & 0xff;
		if (sc != 4 && sc != 0x0c && sc != 0x0d) {
			ppu(0x2130, 0x20); ppu(0x2131, 0x60);
			w8(0x043f, 0xe0); ppu(0x2132, 0xe0);
			ppu(0x2128, 0x20); ppu(0x2129, 0xdf);
			color_hdma();
		}
		w16(0x05aa, r16(0x05aa) + 4);
		return 1;
	}
	case 0x86:                                         /* $61B4: the main screen's layers ($212C) */
		ppu(0x212c, sb(x + 1));
		w16(0x05aa, x + 2);
		return 1;
	case 0x88: {                                       /* $61D5: a line of dialogue: its text (+$CE00 in the script
		                                                * block), its place on BG3's map; waits while one types */
		if (r16(0x045c) & 0x8000) return 0;
		x++;
		w16(0x05aa, x);
		if (r16(0x05a4) & 0x1000) not_ported(0xec6235);
		x++;
		w16(0x00, sb(x) >> 1);
		w16(0x046a, r16(0x00));
		w16(0x0468, 1);
		x++;
		unsigned v = ((sb(x) << 4) + r16(0x00) + 0x5c00) & 0xffff;
		w16(0x0464, v); w16(0x0466, v);
		x++;
		w16(0x0460, (sw(x) + 0xce00) & 0xffff);
		w16(0x05aa, x + 2);
		w16(0x045c, 0x8000);
		return 0;
	}
	case 0x89: {                                       /* $627B: a BG's scroll moving: frames, BG, start, speeds */
		w16(0x00, sb(x)); w16(0x02, sw(x + 1)); w16(0x04, sb(x + 3));
		unsigned y = shell_fx_alloc(r16(0x00));
		w16(0x05fd + y, r16(0x02));
		w16(0x063d + y, r16(0x04));
		unsigned b = r16(0x04) * 2;
		x += 4;
		w16(0x0404 + b, sw(x)); x += 2;
		w16(0x0414 + b, sw(x)); x += 2;
		y = r16(0x05bb);
		w16(0x065d + y, sw(x)); x += 2;
		w16(0x067d + y, sw(x));
		w16(0x069d + y, 0); w16(0x06bd + y, 0);
		w16(0x05aa, x + 2);
		return 1;
	}
	case 0x8a: {                                       /* $62E3: a brightness fade: frames, from, to */
		unsigned y = shell_fx_alloc(sb(x));
		x++;
		w16(0x05aa, x);
		w16(0x05fd + y, sb(x)); w16(0x00, sb(x));
		w16(0x02, sb(x + 1)); w16(0x063d + y, sb(x + 1));
		w16(0x04, sb(x + 2)); w16(0x065d + y, sb(x + 2));
		unsigned d = (r16(0x02) - r16(0x04)) & 0xffff, rem, q;
		if (d & 0x8000) {
			d = (((d ^ 0xffff) + 1) & 0xff) << 8;
			q = shell_div(d, r16(0x00), &rem);
			unsigned s2 = r16(0x05bb);
			w16(0x067d + s2, q); w16(0x069d + s2, 0); w16(0x06bd + s2, 0);
		} else {
			d = ((d & 0xff) << 8 | d >> 8) & 0xffff;
			q = shell_div(d, r16(0x00), &rem);
			unsigned s2 = r16(0x05bb);
			w16(0x067d + s2, q); w16(0x069d + s2, 0); w16(0x06bd + s2, 0xffff);
		}
		w16(0x05aa, r16(0x05aa) + 3);
		return 1;
	}
	case 0x8b:                                         /* $6368: the pictures' screen: BG modes, maps, VRAM cleared */
		w16(0x05aa, x + 1);
		ppu(0x210b, 0x00); ppu(0x210c, 0x06); ppu(0x2101, 0x62);
		ppu(0x2107, 0x31); ppu(0x2108, 0x39); ppu(0x2109, 0x5e);
		w16(0x082e, 0x8000); w16(0x081e, 0x0010); w16(0x0820, 0x3000); w16(0x0822, 0x3800);
		w16(0x0824, 0x0010); w16(0x0826, 0); w16(0x0828, 1); w16(0x082a, 0); w16(0x082c, 0);
		w16(0x00, 0x0000); w16(0x02, 0x8000);
		shell_vram_fill(r16(0x00), r16(0x02)); w16(0x00, 0);      /* $EC:16EF */
		if ((r16(0x05a4) & 0xff) >= 0x0c) ppu(0x2108, 0x3a);    /* (scenes $0C on: BG2's map 32 x 64) */
		if (r16(0x05a4) & 0x1000) {
			ppu(0x210b, 0x06);
			w16(0x00, 0x4000); w16(0x02, 0x4000);
		} else {
			ppu(0x210c, 0x07);
			w16(0x00, 0x4000); w16(0x02, 0x6000);
		}
		shell_vram_fill(r16(0x00), r16(0x02)); w16(0x00, 0);
		return 1;
	case 0x8c: {                                       /* $6423: load picture n ($EE:0000's table) into $7F at
		                                                * $082E, which moves past it */
		x++;
		w16(0x05aa, x);
		unsigned n = sw(x);
		uint32_t bank = n < 0x18 ? 0xee0000 : 0xef0000;    /* (pictures $18 on: the table $EF:0000) */
		w16(0x00, cart16(bank + (n < 0x18 ? n : n - 0x18) * 2));
		w16(0x02, r16(0x082e));
		w16(0x0830 + n * 2, r16(0x082e));
		shell_unpack_to(bank | r16(0x00), 0x7f0000 | r16(0x02));
		unsigned p = r16(0x082e);
		w16(0x00, shell_mul8(r7f(p + 1), r7f(p) * 2));
		w16(0x02, (r7f(p + 2) << 5) & 0xffff);
		unsigned len = r7f(p + 3) | r7f(p + 4) << 8;
		w16(0x082e, (len + r16(0x00) + r16(0x02) + 0x0b + p) & 0xffff);
		w16(0x05aa, r16(0x05aa) + 2);
		return 1;
	}
	case 0x8d: {                                       /* $64FD: place picture n: its palette, tiles and map on BG1 / BG2 */
		x++;
		w16(0x0932, sw(x)); x += 2;
		w16(0x0934, sb(x)); x++;
		w16(0x0936, sb(x)); x++;
		w16(0x0938, sb(x)); x++;
		w16(0x05aa, x);
		unsigned p = r16(0x0830 + r16(0x0932) * 2);
		w16(0x00, p);
		#define B7F(o) r7f(p + (o))
		#define W7F(o) (B7F(o) | B7F((o) + 1) << 8)
		w16(0x093a, B7F(0)); w16(0x093c, B7F(1)); w16(0x093e, B7F(2));
		w16(0x02, (r16(0x093e) << 5) & 0xffff);
		w16(0x0940, W7F(3));
		w16(0x0942, (W7F(5) + p) & 0xffff);
		w16(0x0944, (W7F(7) + p) & 0xffff);
		w16(0x0946, (W7F(9) + p) & 0xffff);
		#undef B7F
		#undef W7F
		w16(0x082a, r16(0x0826));
		unsigned v = r16(0x0828);
		w16(0x082c, (((v & 0xff) << 8 | v >> 8) << 2) & 0xffff);
		shell_dma_params(r16(0x0824), r16(0x0944), 0x007f, r16(0x02));
		shell_cgram_dma(r16(0x0824) & 0xff, 0x7f0000 | r16(0x0944), r16(0x02));
		w16(0x0824, ((r16(0x02) >> 1) + r16(0x0824)) & 0xffff);
		w16(0x0828, (r16(0x093e) + r16(0x0828)) & 0xffff);
		shell_dma_params(r16(0x081e), r16(0x0946), 0x007f, r16(0x0940));
		shell_vram_dma(r16(0x081e), 0x7f0000 | r16(0x0946), r16(0x0940));
		w16(0x081e, ((r16(0x0940) >> 1) + r16(0x081e)) & 0xffff);
		w16(0x0826, ((r16(0x0940) >> 5) + r16(0x0826)) & 0xffff);
		w16(0x00, 0);
		{                                              /* (x / y past 31: the map's second screen across / down) */
			unsigned c = r16(0x0936), r = r16(0x0938);
			w16(0x00, c >= 0x20 ? (c - 0x20 + 0x400) & 0xffff : c);
			r = r >= 0x20 ? ((r - 0x20) << 5) + 0x400 : r << 5;
			w16(0x00, (r + r16(0x00)) & 0xffff);
		}
		w16(0x0c, 0);
		unsigned a;
		if (!r16(0x0934)) { w16(0x0c, 0x2000); a = r16(0x0820) + r16(0x00); }
		else a = r16(0x0822) + r16(0x00);
		w16(0x00, a & 0xffff); w16(0x0a, a & 0xffff);
		unsigned y = r16(0x0942);
		ppu(0x2115, 0x80);
		w16(0x02, r16(0x093c)); w16(0x04, r16(0x0938));
		for (;;) {                                     /* the map: rows of the picture's words ($7F, by Y) */
			w16(0x06, r16(0x093a)); w16(0x08, r16(0x0936));
			for (;;) {
				unsigned m = r7f(y) | r7f(y + 1) << 8;
				if (m & 0x03ff) shell_vram_word(r16(0x00), (m + r16(0x082a) + r16(0x082c) + r16(0x0c)) & 0xffff);
				y = (y + 2) & 0xffff;
				w16(0x06, r16(0x06) - 1);
				if (!r16(0x06)) break;
				w16(0x08, r16(0x08) + 1);
				w16(0x00, r16(0x00) + (r16(0x08) == 0x20 ? 0x03e1 : 1));   /* (column 32: the second screen) */
			}
			w16(0x02, r16(0x02) - 1);
			if (!r16(0x02)) break;
			w16(0x04, r16(0x04) + 1);
			w16(0x00, (r16(0x0a) + (r16(0x04) == 0x20 ? 0x0420 : 0x20)) & 0xffff);
			w16(0x0a, r16(0x00));
		}
		return 1;
	}
	case 0x8f: {                                       /* $6874: a sprite animation (the effect $8F): its set, frame
		                                                * table entry, BG, place and timing */
		unsigned y = shell_fx_alloc(sb(x));
		x++;
		w8(0x067e + y, sb(x));
		w16(0x00, (cart16(0xec690d + sb(x) * 2) - 0xd247) & 0xffff);
		unsigned f = sw(x + 1);
		w16(0x065d + y, f);
		unsigned t = (f * 2 + r16(0x00)) & 0xffff;
		w16(0x063d + y, (cart16(0xedd247 + t) + r16(0x00)) & 0xffff);
		x = r16(0x05aa) + 1;
		w8(0x067d + y, sb(x + 3));
		unsigned e = r16(0x063d + y);
		w16(0x06dd + y, cart16(0xedd247 + e)); e += 2;
		w16(0x06fd + y, cart16(0xedd247 + e)); e += 2;
		w16(0x063d + y, e); w16(0x06bd + y, e);
		w16(0x061d + y, 1);
		x = r16(0x05aa) + 1;
		w16(0x069d + y, sb(x + 4));
		w16(0x05fd + y, sb(x + 5));
		w16(0x05aa, r16(0x05aa) + 7);
		return 1;
	}
	case 0x96: {                                       /* $79A9: a rectangle of a BG map mirrored across: read back
		                                                * (into $0948) and written right to left, x flip turned */
		x++;
		w16(0x00, sb(x) ? r16(0x0822) : r16(0x0820));
		w16(0x00, (sb(x + 1) + r16(0x00)) & 0xffff);
		w16(0x00, ((sb(x + 2) << 5) + r16(0x00)) & 0xffff);
		w16(0x02, r16(0x00));
		w16(0x04, (sb(x + 3) - sb(x + 1)) & 0xff); w16(0x06, r16(0x04));
		w16(0x08, (sb(x + 4) - sb(x + 2)) & 0xff); w16(0x0a, r16(0x08));
		unsigned y = 0;
		ppu(0x2115, 0x80);
		for (;;) {
			w16(0x06, r16(0x04));
			unsigned va = r16(0x02);                   /* (the dummy read of $213A moves the address on, but the read
			                                            * latch is refilled before the step: the reads start at it) */
			do {
				unsigned m = shell_vram_read(va++);
				w8(0x0948 + y, m); w8(0x0949 + y, (m >> 8) ^ 0x40);
				y += 2;
				w16(0x06, r16(0x06) - 1);
			} while (r16(0x06));
			unsigned a = r16(0x0a);
			if (!a || !(a - 1)) break;
			w16(0x0a, a - 1);
			w16(0x02, (r16(0x02) + 0x20) & 0xffff);
		}
		y -= 2;
		unsigned a = r16(0x08);
		if (a) a--;
		w16(0x02, ((a << 5) + r16(0x00)) & 0xffff);
		ppu(0x2115, 0x80);
		for (;;) {
			unsigned va = r16(0x02);
			w16(0x06, r16(0x04));
			for (;;) {
				shell_vram_word(va++, r8(0x0948 + y) | r8(0x0949 + y) << 8);
				y = (y - 2) & 0xffff;
				if (y & 0x8000) goto done96;
				w16(0x06, r16(0x06) - 1);
				if (!r16(0x06)) break;
			}
			w16(0x02, (r16(0x02) - 0x20) & 0xffff);
		}
	done96:
		w16(0x05aa, r16(0x05aa) + 6);
		return 1;
	}
	case 0x93: {                                       /* $6B94: a BG's scroll moving with an acceleration (the
		                                                * effect $93): frames, BG, speeds, accelerations */
		unsigned y = shell_fx_alloc(sb(x));
		x++;
		w16(0x05fd + y, sw(x));
		w16(0x063d + y, sb(x + 2));
		w16(0x065d + y, sw(x + 3));
		w16(0x067d + y, sw(x + 5));
		w16(0x069d + y, 0); w16(0x06bd + y, 0);
		w16(0x06dd + y, sw(x + 7));
		w16(0x06fd + y, sw(x + 9));
		w16(0x071d + y, 0); w16(0x073d + y, 0);
		w16(0x05aa, x + 0x0b);
		return 1;
	}
	case 0x99: {                                       /* $6DAF: BG1 added to BG2 (colour math: BG1 on the sub
		                                                * screen), its palette 1 stepped by the effect $99 */
		ppu(0x212c, 0x16); ppu(0x212d, 0x00);
		ppu(0x2130, 0x02); ppu(0x2131, 0x02);
		ppu(0x2132, 0xe0); w8(0x043f, 0xe0);
		unsigned y = shell_fx_alloc(sb(x));
		w16(0x05dd + y, 0); w16(0x05fd + y, 0); w16(0x061d + y, 0);
		w16(0x00, 0x10); w16(0x04, 0xff55); w16(0x02, 0x20); w16(0x06, 0xeb);
		shell_cgram_queue();                           /* $EC:1B71 */
		w16(0x05aa, r16(0x05aa) + 1);
		return 1;
	}
	case 0x8e: {                                       /* $66E9: a rectangle of a BG map copied to a BG (read back,
		                                                * the priority cleared, BG1's set): from BG, x, y; to BG, x,
		                                                * y; columns, rows (past 31: the map's second screen) */
		x++;
		w16(0x00, sb(x) ? r16(0x0822) : r16(0x0820));
		unsigned a = sb(x + 1);
		w16(0x02, a);
		if (a >= 0x20) a = a - 0x20 + 0x400;
		w16(0x00, (a + r16(0x00)) & 0xffff);
		a = sb(x + 2);
		w16(0x04, a);
		a = a >= 0x20 ? ((a - 0x20) << 5) + 0x400 : a << 5;
		w16(0x00, (a + r16(0x00)) & 0xffff);
		w16(0x12, r16(0x00));
		if (!sb(x + 3)) { w16(0x06, r16(0x0820)); w16(0x10, 0x2000); }
		else { w16(0x06, r16(0x0822)); w16(0x10, 0); }
		a = sb(x + 4);
		w16(0x08, a);
		if (a >= 0x20) a = a - 0x20 + 0x400;
		w16(0x06, (a + r16(0x06)) & 0xffff);
		a = sb(x + 5);
		w16(0x0a, a);
		a = a >= 0x20 ? ((a - 0x20) << 5) + 0x400 : a << 5;
		w16(0x06, (a + r16(0x06)) & 0xffff);
		w16(0x14, r16(0x06));
		ppu(0x2115, 0x80);
		w16(0x0e, sb(x + 7));
		for (;;) {
			w16(0x0c, sb(x + 6)); w16(0x02, sb(x + 1)); w16(0x08, sb(x + 4));
			for (;;) {
				unsigned m = (shell_vram_read(r16(0x00)) & 0xdfff) | r16(0x10);
				shell_vram_word(r16(0x06), m);
				w16(0x0c, r16(0x0c) - 1);
				if (!r16(0x0c)) break;
				w16(0x02, r16(0x02) + 1);
				w16(0x00, r16(0x00) + (r16(0x02) == 0x20 ? 0x03e1 : 1));
				w16(0x08, r16(0x08) + 1);
				w16(0x06, r16(0x06) + (r16(0x08) == 0x20 ? 0x03e1 : 1));
			}
			w16(0x0e, r16(0x0e) - 1);
			if (!r16(0x0e)) break;
			w16(0x04, r16(0x04) + 1);
			w16(0x12, r16(0x12) + 0x20); w16(0x00, r16(0x12));
			w16(0x0a, r16(0x0a) + 1);
			w16(0x14, r16(0x14) + 0x20); w16(0x06, r16(0x14));
		}
		w16(0x05aa, r16(0x05aa) + 9);
		return 1;
	}
	case 0x92: {                                       /* $6B39: a sprite animation (the effect $92) from frames the
		                                                * script lists: its set, the list (+$05AC), BG, palette, loops */
		unsigned y = shell_fx_alloc(sb(x));
		x++;
		w8(0x067e + y, sb(x));
		unsigned a = (sw(x + 1) + r16(0x05ac)) & 0xffff;
		w16(0x075d + y, a); w16(0x06bd + y, a);
		w8(0x067d + y, sb(x + 3));
		w16(0x069d + y, sb(x + 4));
		w16(0x05fd + y, sb(x + 5));
		w16(0x061d + y, 1);
		w16(0x05aa, r16(0x05aa) + 7);
		return 1;
	}
	case 0x94: {                                       /* $6BF1: a flash (the effect $94: frames): the fixed colour
		                                                * ($043F, sent by $EC:03DB) added to every layer */
		unsigned y = shell_fx_alloc(sb(x));
		w16(0x05fd + y, sb(x + 1));
		w8(0x043f, sb(x + 2));
		ppu(0x2130, 0); ppu(0x2131, 0x37);
		w16(0x05aa, x + 4);
		return 1;
	}
	case 0x95: {                                       /* $6C2E: a sound command (command 3 not with $1F0A bit 4) */
		x++;
		if (!(r8(0x1f0a) & 0x10) || sb(x) != 3) snd_command(sb(x), sb(x + 1));
		w16(0x05aa, r16(0x05aa) + 3);
		return 1;
	}
	case 0x97: {                                       /* $6C6F: window 1's and 2's right edges by HDMA (channels 5 / 7:
		                                                * tables $0576 / $0583), closed a line at a time from the top and
		                                                * the bottom by the effect $97: frames each, steps */
		unsigned y = shell_fx_alloc(sb(x));
		x++;
		w16(0x05fd + y, sb(x));
		w16(0x063d + y, sb(x + 1)); w16(0x065d + y, sb(x + 1));
		static const uint8_t tab[13] = { 0x28, 0x00, 0x08, 0x00, 0x30, 0xdf, 0x30, 0xdf, 0x08, 0x00, 0x48, 0x00, 0x00 };
		for (unsigned k = 0; k < 13; k++) w8(0x0576 + k, tab[k]);
		ppu(0x4352, 0x76); ppu(0x4355, 0x76); ppu(0x4358, 0x76);
		ppu(0x4353, 0x05); ppu(0x4356, 0x05); ppu(0x4359, 0x05);
		ppu(0x4354, 0x00); ppu(0x4357, 0x00);
		for (unsigned k = 0; k < 13; k++) w8(0x0583 + k, tab[k]);
		ppu(0x4370, 0x00); ppu(0x4371, 0x29);
		ppu(0x4372, 0x83); ppu(0x4375, 0x83); ppu(0x4378, 0x83);
		ppu(0x4373, 0x05); ppu(0x4376, 0x05); ppu(0x4379, 0x05);
		ppu(0x4374, 0x00); ppu(0x4377, 0x00);
		w8(0x05b6, r8(0x05b6) | 0x80);
		ppu(0x420c, r8(0x05b6));
		w16(0x05aa, r16(0x05aa) + 3);
		return 1;
	}
	case 0x98: {                                       /* $6D76: sprite slot n cleared */
		x++;
		w16(0x05aa, x);
		unsigned k = sb(x);
		w8(0x077d, r8(0x077d) & cart8(0xec7110 + k));
		w16(0x05bd + 2 * k, 0); w16(0x046f + 2 * k, 0);
		w16(0x05aa, x + 1);
		return 1;
	}
	case 0x9a: {                                       /* $6E07: the effect $9A (BG2's palette 3 stepped) */
		unsigned y = shell_fx_alloc(sb(x));
		w16(0x05dd + y, 0); w16(0x05fd + y, 0); w16(0x061d + y, 0);
		w16(0x05aa, r16(0x05aa) + 1);
		return 1;
	}
	case 0x9b: {                                       /* $6E28: place picture n as $8D, each map word keeping the
		                                                * palette of the word it covers */
		x++;
		w16(0x05aa, x);
		w16(0x0932, sw(x)); x += 2;
		w16(0x0934, sb(x)); x++;
		w16(0x0936, sb(x)); x++;
		w16(0x0938, sb(x)); x++;
		w16(0x05aa, x);
		unsigned p = r16(0x0830 + r16(0x0932) * 2);
		w16(0x00, p);
		#define B7F(o) r7f(p + (o))
		#define W7F(o) (B7F(o) | B7F((o) + 1) << 8)
		w16(0x093a, B7F(0)); w16(0x093c, B7F(1)); w16(0x093e, B7F(2));
		w16(0x02, (r16(0x093e) << 5) & 0xffff);
		w16(0x0940, W7F(3));
		w16(0x0942, (W7F(5) + p) & 0xffff);
		w16(0x0944, (W7F(7) + p) & 0xffff);
		w16(0x0946, (W7F(9) + p) & 0xffff);
		#undef B7F
		#undef W7F
		w16(0x082a, r16(0x0826));
		unsigned v = r16(0x0828);
		w16(0x082c, (((v & 0xff) << 8 | v >> 8) << 2) & 0xffff);
		shell_dma_params(r16(0x0824), r16(0x0944), 0x007f, r16(0x02));
		shell_cgram_dma(r16(0x0824) & 0xff, 0x7f0000 | r16(0x0944), r16(0x02));
		w16(0x0824, ((r16(0x02) >> 1) + r16(0x0824)) & 0xffff);
		w16(0x0828, (r16(0x093e) + r16(0x0828)) & 0xffff);
		shell_dma_params(r16(0x081e), r16(0x0946), 0x007f, r16(0x0940));
		shell_vram_dma(r16(0x081e), 0x7f0000 | r16(0x0946), r16(0x0940));
		w16(0x081e, ((r16(0x0940) >> 1) + r16(0x081e)) & 0xffff);
		w16(0x0826, ((r16(0x0940) >> 5) + r16(0x0826)) & 0xffff);
		w16(0x00, 0);
		unsigned a = r16(0x0936);
		if (a >= 0x20) a = a - 0x20 + 0x400;
		w16(0x00, a);
		a = r16(0x0938);
		a = a >= 0x20 ? ((a - 0x20) << 5) + 0x400 : a << 5;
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
				w16(0x14, shell_vram_read(r16(0x00)) & 0x1c00);
				unsigned m = r7f(y) | r7f(y + 1) << 8;
				if (m & 0x03ff) shell_vram_word(r16(0x00), ((m & 0xe3ff) + r16(0x082a) + r16(0x14) + r16(0x0c)) & 0xffff);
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
		return 1;
	}
	case 0x90:                                         /* $695B: every sprite slot cleared */
		w8(0x077d, 0);
		for (unsigned y = 0; y < 0x10; y += 2) { w16(0x05bd + y, 0); w16(0x046f + y, 0); }
		w16(0x05aa, x + 1);
		return 1;
	default: not_ported(0xec0000 | cart16(0xec5db2 + (op & 0x7f) * 2));
	}
	return 0;
}
static void script(void)
{
	if (!(r16(0x05a4) & 0x8000)) return;
	unsigned w = (r16(0x05a6) - 1) & 0xffff;
	if (w) { w16(0x05a6, w); return; }
	if (!(r16(0x05a4) & 0x4000)) {                    /* the scene's start: its place from the script's table */
		w16(0x05a4, r16(0x05a4) | 0x4000);
		unsigned x = r16(0x05aa);
		w16(0x05a8, sb(x));
		unsigned sc = r16(0x05a4) & 0xff;
		w16(0x00, sc);
		x = (sc * 2 + 1 + r16(0x05aa)) & 0xffff;
		w16(0x05aa, (sw(x) + r16(0x05aa)) & 0xffff);
		w16(0x045c, 0); w16(0x046e, 0); w16(0x077f, 0);
		w8(0x05b3, 0); w8(0x05b4, 0); w8(0x05b5, 0); w8(0x05b6, 0);
	}
	for (;;) {
		unsigned x = r16(0x05aa), op = sb(x);
		if (op & 0x80) { if (!op_hi(op, x)) return; continue; }
		switch (op) {
		case 0x00: case 0x01: op_end(); return;          /* $5D2D */
		case 0x02:                                     /* $5D57: a loop's start: its count ($05AE), its place ($05B0) */
			w16(0x05aa, x + 1);
			w8(0x05ae, sb(x + 1)); w8(0x05af, 0);
			w16(0x05aa, x + 2);
			w16(0x05b0, x + 2);
			continue;
		case 0x03:                                     /* $5D79: a loop's end: back to its start while the count runs */
			if (r16(0x05ae)) {
				w16(0x05ae, r16(0x05ae) - 1);
				if (r16(0x05ae)) { w16(0x05aa, r16(0x05b0)); continue; }
			}
			w16(0x05aa, x + 1);
			continue;
		case 0x04: w16(0x05aa, x + 1); continue;       /* $5D94 */
		case 0x05:                                     /* $5D9C: wait n frames */
			w16(0x05aa, x + 1);
			w16(0x05a6, sw(x + 1));
			w16(0x05aa, x + 3);
			return;
		default: not_ported(0xec0000 | cart16(0xec5d21 + op * 2));
		}
	}
}

/* $EC:1B99: the step's routine ($0429, the table $EC:1BA3) */
static void step(void)
{
	unsigned at = cart16(0xec1ba3 + r16(0x0429) * 2);
	switch (at) {
	case 0x305d: scene_setup(); return;
	case 0x31e2:                                       /* a scene runs: Start ends it (not scene 5) */
		if (((r16(0x20) | r16(0x22)) & 0x1000) && (r16(0x05a4) & 0xff) != 5) scene_end(1);
		return;
	case 0x3248: scene_end(2); return;
	default: if (!shell_end_step(at) && !shell_intro_step(at) && !shell_cont_step(at)) not_ported(0xec0000 | at);
	}
}

/* $EC:0F1A: the shell's work areas cleared (the sprites, the queues, the menus' states, the timers $EC:AB63, the
 * scrolls, the text, the palette cycle) */
void shell_0f1a(void)
{
	shell_0fa6();
	shell_0fbb();
	w16(0x03d0, 0); w16(0x0402, 0);
	static const uint16_t z[] = { 0x0433, 0x0435, 0x0437, 0x0439, 0x042b, 0x042d, 0x042f, 0x0431, 0x0444, 0x0440,
		0x0442, 0x0446, 0x0448, 0x044a, 0x044c, 0x0404, 0x0414, 0x0406, 0x0416, 0x0408, 0x0418, 0x045c, 0x045e };
	for (unsigned i = 0; i < sizeof z / sizeof z[0]; i++) w16(z[i], 0);
	w16(0x046e, 1);
	w16(0x05a4, 0);
	for (unsigned y = 0; y < 0x12; y += 2) {         /* $EC:AB63 */
		w16(0x079e + y, 0); w16(0x07b0 + y, 0); w16(0x07e8 + y, 0); w16(0x07fa + y, 0); w16(0x080c + y, 0);
	}
	w16(0x0798, 0); w16(0x079a, 0); w16(0x079c, 0);
	w8(0x0546, 0); w8(0x043f, 0);
}

/* $EC:0000: the shell entered from the game with $1F00 the request ($20-$23 the scenes after stages 1-3 and the
 * last one, $30 / $40 the endings' steps by the table $EC:006C): $EC:0F1A's work areas cleared (and $EC:AB63's
 * timers), the OAM hidden ($EC:01BE: the platform's), the step into $0429, $0427 = 0 ($EC:0279); then shell_frame
 * each frame until it returns 0 ($EC:024B: the NMI off, the screen blanked: the platform's) */
void shell_enter(void)
{
	unsigned q = r8(0x1f00);
	if (q >= 0x41) not_ported(0xec0049);
	if (!q || q == 0x40) {                             /* (power-on's $40 and 0: the PPU set up, the screen cleared) */
		w16(0x0429, 0);
		shell_power_on();
		shell_0f1a();
	} else {
		shell_0f1a();
		w16(0x00, 0xe000);                             /* ($EC:01BE's scratch: $E001, then STZ $00 8-bit) */
	}
	w16(0x0429, cart8(0xec006c + q));
	w16(0x0427, 0);
}

uint32_t shell_frame(uint32_t resume)
{
	(void)resume;
	w16(0x0425, r16(0x0425) & 0x00ff);
	step();
	w16(0x0425, r16(0x0425) | 0x0100);
	if (r16(0x042b) & 0x8000) not_ported(0xec1c96);      /* $EC:1C90 */
	script();                                          /* $EC:5CA1 */
	shell_effects();                                   /* $EC:7024 */
	shell_ab84();
	if (r16(0x05a4) & 0x2000) shell_0cb0(); else shell_0b9c();
	shell_vblank();                                     /* $EC:023B */
	shell_0e40();
	shell_0e74();
	shell_0eca();
	shell_02f0();
	shell_04aa();
	shell_0635();
	shell_06f7();
	shell_543a();
	shell_091b();
	shell_0fda();
	shell_scroll();                                    /* $EC:03DB: the BG scrolls (the platform's) */
	shell_047d();
	return r16(0x0427) ? 0 : 0xec027f;
}
