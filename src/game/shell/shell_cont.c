/* The continue's steps of the shell ($0429 $24-$2C, $EC:99C6-$EC:AB62: the game enters them with $1F00 = $10 when
 * nobody plays on, $C0:0195), read from the 65816 code and matched frame by frame against Mesen2 recordings as
 * shell.c (captures/sc/: docs/m4.md "The continue screen").
 *
 * A seat for each player the area's end kept ($1F15 / $1F16: their characters; $0785 / $0787 the seats' state:
 * the character, bit 14 paid (PLAYER SELECT), bit 15 done). The screen: black, in the middle a picture behind
 * window 1 (one seat: x $40-$BE; two: $08-$F8): the brick wall (BG2) and the press with its spikes (BG1, its y
 * scroll $0414 coming down a line every 8 frames from $80 towards $28), the seat's character lying under it (two
 * sprites of the set $EC:B800, the first animated by $EC:A405's lists); top left (seat 2: right) PRESS START and
 * CONTINUE? 10 counting to 00, a second each with a tick (sound $0A / $0B, item 3 of the continue's music $27);
 * CREDIT nn bottom right ($1F58).
 *
 *   $24  the screen; no credit ($1F58 = 0): GAME OVER at once ($2B's routine, then $2C)
 *   $25  the counts (600 frames, $042F); Start held on a counting seat's pad (pad 1 seat 1, pad 2 seat 2) pays a
 *        credit ($EC:A235 / $A31D: PLAYER SELECT, its portrait, its own count 10 to 0) and goes on to $26; the end
 *        of the 600 frames: $29
 *   $26  PLAYER SELECT's set-up (the lying characters' getting-up animation, $EC:A925's lists)
 *   $27  PLAYER SELECT: Left / Right change the character (in two seats not to the other seat's paid one), Start
 *        or the count's end takes it; a seat still counting may pay now; every seat answered: $28
 *   $28  the exit: $1F15 / $1F16 = the seats' characters (0: not taken), then $C0:01A7
 *   $29  the count ran out: the characters crushed (their frame), colour math adds the fixed colour to every layer
 *        and the backdrop
 *   $2A  the fixed colour up to white a step a frame, the screen cleared, GAME OVER (big letters), the white down
 *        to black, 300 frames, the fade out, the exit with $1F15 / $1F16 / $1F58 = 0
 *   $2B  (no credit) GAME OVER on black, 300 frames
 *   $2C  then the fade out and the exit as $2A's */
#include "shell.h"
#include "../engine/mem.h"
#include "../engine/stage.h"

static void ppu(unsigned reg, unsigned v) { shell_ppu(reg, v & 0xff); }
static unsigned c8(unsigned a) { return cart8(0xec0000 | (a & 0xffff)); }
static unsigned c16(unsigned a) { return c8(a) | c8(a + 1) << 8; }
static void inc16(unsigned a) { w16(a, r16(a) + 1); }
/* $EC:18FB: a number ($00) as Y decimal digits (the SNES's divider, a digit a pass, the last the quotient left) on
 * the BG3 map at $02, palette $04; A nonzero: leading zeros blank. Its map words are made at $0320 and sent by DMA */
static void num(unsigned v, unsigned at, unsigned pal, unsigned y, unsigned a)
{
	w16(0x00, v); w16(0x02, at); w16(0x04, pal);
	w16(0x0e, a);
	w16(0x0a, r16(0x02));
	w16(0x0c, ((r16(0x04) << 2) | 0x21) & 0xffff);
	w16(0x1e, (y << 1) & 0xffff);
	unsigned x = ((y << 1) - 2) & 0xffff;
	for (;;) {
		unsigned rem, q = shell_div(r16(0x00), 10, &rem);
		w16(0x00, q); w16(0x02, rem);
		unsigned c;
		if (r8(0x0f)) { w8(0x0f, r8(0x0f) + 1); c = r8(0x02) + 0x30; }
		else if (!r8(0x02) && !r8(0x00) && r8(0x0e)) c = r8(0x02);
		else c = r8(0x02) + 0x30;
		w8(0x0320 + x, c); w8(0x0321 + x, r8(0x0c));
		x -= 2; y--;
		if (y < 2) break;
	}
	unsigned c = !r8(0x00) && r8(0x0e) ? 0 : r8(0x00) + 0x30;
	w8(0x0320 + x, c); w8(0x0321 + x, r8(0x0c));
	shell_dma_params(r16(0x0a), 0x0320, 0x0000, r16(0x1e));
	shell_vram_dma(r16(0x0a), 0x000320, r16(0x1e));
}
static void text(unsigned at, unsigned src, unsigned pal) { shell_text_line(at, src, pal); }   /* $EC:1783 */
/* $EC:17DC: a line of big letters (2 x 2 tiles: (c - $40) x 4 + $80 on) from $EC:src to the map at, palette pal
 * (shell_end.c's text_big) */
static void big(unsigned at, unsigned src, unsigned pal)
{
	w16(0x00, at); w16(0x02, src); w16(0x04, 0xec); w16(0x06, pal);
	w16(0x06, ((r16(0x06) << 2) | 0x21) & 0xffff);
	for (unsigned x = src;; x++) {
		ppu(0x2115, 0x80);
		unsigned c = c8(x), v = r16(0x00), a = r8(0x06) << 8;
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
static void window(unsigned x0, unsigned y0, unsigned x1, unsigned y1)   /* $EC:5FE5 */
{
	w16(0x00, x0); w16(0x02, y0); w16(0x04, x1); w16(0x06, y1);
	shell_window_tables();
}
/* a sprite slot (the effect slots $046F on: on, x $04A7, y $048B, attribute $04DF) */
static void slot(unsigned s, unsigned x, unsigned y, unsigned attr)
{
	w16(0x046f + s, 1); w16(0x04a7 + s, x); w16(0x048b + s, y); w16(0x04df + s, attr);
}
/* a lying character: its palette ($EC:9D75's high byte: set 0's palettes + 32 n) to VRAM slot pal, its frame (the
 * low byte) in sprite slot s, the second part ($EC:9D7F) in slot s + 4 */
static void lying(unsigned chr, unsigned pal, unsigned s, unsigned vram, unsigned x, unsigned attr)
{
	unsigned w = c16(0x9d75 + chr * 2);
	w16(0x00, ((w >> 8) << 5) & 0xffff);
	w16(0x0533, pal);
	shell_dma_entry();                                 /* $EC:7412 */
	w16(0x05bb, s); w16(0x0534, vram);
	shell_pieces(w & 0xff);                            /* $EC:74CD */
	slot(s, x, 0xc7, attr);
	w16(0x05bb, s + 4); w16(0x0534, vram + 0x400);
	shell_pieces(c8(0x9d7f + chr));
	slot(s + 4, x, 0xc7, attr + 0x40);
}
/* $EC:9D8E: one seat: its character lying in the middle (x $80); BG1 at x -16 */
static void seat_one(void)
{
	w16(0x0785, 0); w16(0x0787, 0);
	w16(0x0785, r8(0x1f15)); w16(0x0787, r8(0x1f16));
	if (r16(0x0785)) lying(r16(0x0785), 0xc0, 0, 0x6000, 0x80, 0x3800);
	else lying(r16(0x0787), 0xd0, 2, 0x7000, 0x80, 0x3b00);
	w16(0x0404, 0xfff0); w16(0x0414, 0x0080);
}
/* $EC:9EB3: two seats: seat 1's character at x $48, seat 2's at $B8 (flipped); BG1 at x 0 */
static void seat_two(void)
{
	w16(0x0785, 0); w16(0x0787, 0);
	w16(0x0785, r8(0x1f15)); w16(0x0787, r8(0x1f16));
	lying(r16(0x0785), 0xc0, 0, 0x6000, 0x48, 0x3800);
	lying(r16(0x0787), 0xd0, 2, 0x7000, 0xb8, 0x7b00);
	w16(0x0404, 0); w16(0x0414, 0x0080);
}

/* $EC:AAB1 (step $2B's routine; step $24 jumps there with $0429 = $2B when there is no credit): GAME OVER on black
 * (BG3 alone), 300 frames ($0444) */
static void over_now(void)
{
	inc16(0x0429);
	w16(0x0444, 0x012c);
	big(0x5987, 0xab0c, 3);
	w16(0x0404, 0); w16(0x0414, 0);
	ppu(0x212c, 0x04);
	shell_scroll(); shell_0e74(); shell_0eca();        /* $EC:03DB, $0E74, $0ECA */
	ppu(0x2100, 0); w8(0x05b2, 0); ppu(0x4200, 0x81);
	shell_fade_in(1);                                  /* $EC:0321 */
}
/* step $24 ($EC:99C6): the screen */
static void setup(void)
{
	ppu(0x2100, 0x80); w8(0x05b2, 0x80); ppu(0x4200, 0);
	shell_regs_1d6b();
	ppu(0x212c, 0x17); ppu(0x2107, 0x51); ppu(0x2108, 0x5c); ppu(0x2109, 0x58);
	shell_vram_fill_p(0x5000, 0x1800);                 /* (BG1-3's maps) */
	shell_vram_fill_p(0x4000, 0x1000);                 /* (BG3's tiles) */
	w16(0x081e, 0x0010); w16(0x0820, 0x5000); w16(0x0822, 0x5400); w16(0x0824, 0x0010); w16(0x0826, 0);
	w16(0x0828, 0x0001); w16(0x082a, 0); w16(0x082c, 0x0400);
	w16(0x0934, 0); w16(0x0936, 0); w16(0x0938, 0x000c);
	shell_unpack_to(0xef5107, 0x7f0000);               /* the press: picture $EF:5107 on BG1 at (0, 12) */
	shell_picture_0();                                 /* $EC:19AB */
	shell_unpack_to(0xedba31, 0x7e2000);               /* BG3's font */
	shell_vram_dma_p(0x4800, 0x7e2000, 0x1000);
	shell_cgram_dma_p(0x00, 0xebec81, 0x40);
	shell_vram_dma_p(0x2000, 0xebd000, 0x0400);        /* the wall: BG2's tiles and map */
	shell_vram_dma_p(0x5c00, 0xebd410, 0x0700);
	shell_cgram_dma_p(0x40, 0xebdb10, 0x20);
	unsigned cr = r16(0x1f58) & 0xff;
	if (!cr) { w16(0x0429, 0x2b); over_now(); return; }
	num(cr, 0x5b5c, 1, 2, 0);                          /* CREDIT nn */
	text(0x5b55, 0x9d63, 1);                           /* CREDIT */
	snd_command(0x01, 0x27);                           /* the continue's music */
	shell_unpack_to(0xecb800, 0x7e2000);               /* the lying characters' sprite set (set 0's place) */
	w16(0x0536, 0x2000); w16(0x0538, 0x007e);
	w16(0x0781, 0); w16(0x0783, 0);
	if (r8(0x1f15)) {
		text(0x5823, 0x9d06, 1);                       /* PRESS START */
		text(0x5842, 0x9d12, 1);                       /* CONTINUE? */
		num(0x0a, 0x584c, 1, 2, 0);
		w16(0x0781, 0x0a3c);                           /* (the count: 10, 60 frames to the next) */
	}
	if (r8(0x1f16)) {
		text(0x5833, 0x9d06, 1);
		text(0x5852, 0x9d12, 1);
		num(0x0a, 0x585c, 1, 2, 0);
		w16(0x0783, 0x0a3c);
	}
	if (r8(0x1f15) && r8(0x1f16)) seat_two(); else seat_one();
	inc16(0x0429);
	w16(0x05a4, 0x2000);
	w16(0x0789, 0); w16(0x078b, 0); w16(0x078d, 0); w16(0x078f, 0);
	w16(0x042f, 0x0258);                               /* 600 frames */
	w16(0x0431, 0x0008);
	shell_scroll(); shell_0e74(); shell_0eca(); shell_0cb0(); shell_0e40();
	ppu(0x2100, 0); w8(0x05b2, 0); ppu(0x4200, 0x81);
	ppu(0x2123, 0x33); ppu(0x212e, 0x03);
	w8(0x05b6, 0);
	if (r16(0x0785) && r16(0x0787)) window(0x08, 0x30, 0xf8, 0xc7);
	else window(0x40, 0x30, 0xbe, 0xc7);
	shell_fade_in(1);
}

/* a seat's count ($EC:A03B seat 1 / $A0D1 seat 2: $0781 / $0783, the digit in the high byte, the frames to the next
 * in the low): each second the next digit and the tick; past 0 the seat's lines blank and the seat empty */
static void count(int s)
{
	unsigned c = s ? 0x0783 : 0x0781, a = r16(c);
	if (!a) return;
	a = (a - 1) & 0xffff;
	if (a & 0xff) { w16(c, a); return; }
	if (!(a & 0xff00)) {
		text(s ? 0x5833 : 0x5823, 0x9d1c, 1);
		text(s ? 0x5852 : 0x5842, 0x9d1c, 1);
		w16(c, 0);
		w16(s ? 0x0787 : 0x0785, 0);
		return;
	}
	a = (a - 0x0100) & 0xffff;
	unsigned d;
	if (!(a & 0xff00)) { w16(c, 0x001e); d = 0; }
	else { w16(c, a | 0x003c); d = a >> 8; }
	num(d, s ? 0x585c : 0x584c, 1, 2, 0);
	snd_command(s ? 0x0b : 0x0a, 3);
}
/* a seat's lying character's animation ($EC:A167 / $A1CE: the lists $EC:A405 by character, frame and frames) */
static void lie_anim(int s)
{
	unsigned seat = s ? 0x0787 : 0x0785, i = s ? 0x078b : 0x0789, t = s ? 0x078f : 0x078d;
	if (!r16(seat)) return;
	if (r16(t)) { w16(t, r16(t) - 1); return; }
	unsigned y = (r16(i) << 1) & 0xffff;
	unsigned p = c16(0xa405 + ((r16(seat) << 1) & 0xffff));
	w16(0x00, p);
	if (c8(p + y) == 0xff) { w16(i, 0); y = 0; }
	unsigned w = c16(p + y);
	w16(t, w >> 8);
	w16(0x02, w & 0xff);
	w16(0x05bb, s ? 2 : 0); w16(0x0534, s ? 0x7000 : 0x6000);
	shell_pieces(r16(0x02));
	inc16(i);
}
/* a seat's portrait ($EC:A576 / $A5CC: the character's palette $EC:A433, its frame $EC:A438, top left / right) */
static void portrait(int s)
{
	unsigned seat = s ? 0x0787 : 0x0785, x = r16(seat) & 0xff;
	w16(0x00, (c8(0xa433 + x) << 5) & 0xffff);
	w16(0x0533, s ? 0xf0 : 0xe0);
	shell_dma_entry();
	w16(0x05bb, s ? 0x0a : 0x08); w16(0x0534, s ? 0x7a00 : 0x6a00);
	shell_pieces(c8(0xa438 + x));
	slot(s ? 0x0a : 0x08, s ? 0xd0 : 0x10, 0x07, s ? 0x3fa0 : 0x3ca0);
}
/* a seat's Start ($EC:A235 / $A31D): a credit paid (none: nothing), CREDIT again, PLAYER SELECT on the seat's own
 * character (not the other seat's paid one: the next), its portrait and count */
static void pay(int s)
{
	unsigned a = r16(0x1f58) & 0xff;
	if (!a) return;
	a--;
	w8(0x1f58, a);
	num(a, 0x5b5c, 1, 2, 0);
	unsigned me = s ? 0x0787 : 0x0785, other = s ? 0x0785 : 0x0787;
	if ((r16(other) & 0x4000) && (w16(0x00, r16(other) & 0xff), r16(me) == r16(0x00))) {
		inc16(me);
		if (r16(me) >= 5) w16(me, 1);
	}
	w16(me, r16(me) | 0x4000);
	portrait(s);
	w16(s ? 0x0783 : 0x0781, 0x0a01);
	if (!s) { text(0x5823, 0x9d2a, 1); text(0x5842, 0x9d36, 1); }   /* PLAYER / SELECT */
	else { text(0x5831, 0x9d43, 1); text(0x5850, 0x9d53, 1); }
}
/* step $25 ($EC:9FD0): the counts, the press coming down; Start held: PLAYER SELECT */
static void counting(void)
{
	if ((r16(0x20) & 0x1000) && r16(0x0785)) { pay(0); w16(0x0429, 0x26); return; }
	if ((r16(0x22) & 0x1000) && r16(0x0787)) { pay(1); w16(0x0429, 0x26); return; }
	count(0);
	count(1);
	w16(0x042f, r16(0x042f) - 1);
	if (!r16(0x042f)) { w16(0x0429, 0x29); return; }
	w16(0x0431, r16(0x0431) - 1);
	if (!r16(0x0431)) {
		w16(0x0431, 0x0008);
		if (r16(0x0414) != 0x0028) w16(0x0414, r16(0x0414) - 1);
	}
	lie_anim(0);
	lie_anim(1);
}
/* PLAYER SELECT's count ($EC:A622 / $A6A7): past 0 the seat takes the character shown; every seat answered: $28 */
static void sel_count(int s)
{
	unsigned c = s ? 0x0783 : 0x0781, a = r16(c);
	unsigned me = s ? 0x0787 : 0x0785, other = s ? 0x0785 : 0x0787, at = s ? 0x5877 : 0x5862;
	if (!a) return;
	a = (a - 1) & 0xffff;
	if (a & 0xff) { w16(c, a); return; }
	if (!(a & 0xff00)) {
		text(at, 0x9d1c, 1);
		w16(c, 0);
		w16(me, r16(me) | 0x8000);
		if (!r16(other) || (r16(other) & 0x8000)) w16(0x0429, 0x28);
		return;
	}
	a = (a - 0x0100) & 0xffff;
	unsigned d;
	if (!(a & 0xff00)) { w16(c, 0x001e); d = 0; }
	else { w16(c, a | 0x003c); d = a >> 8; }
	num(d, s ? 0x5877 : 0x586c, 1, 2, 0);
}
/* a seat in PLAYER SELECT ($EC:A480 / $A72C; pads' new presses $24 / $26) */
static void select_seat(int s)
{
	unsigned me = s ? 0x0787 : 0x0785, other = s ? 0x0785 : 0x0787, pad = r16(s ? 0x26 : 0x24);
	if (!(r16(me) & 0x4000)) {                         /* (still counting: Start pays) */
		if (pad & 0x1000) { pay(s); return; }
		count(s);
		if (!r16(me) && (r16(other) & 0x8000)) w16(0x0429, 0x28);
		return;
	}
	sel_count(s);
	if (pad & 0x0100) {                                /* Right: the next (the other's paid one passed) */
		unsigned n = (r16(me) & 0xff) + 1;
		if (n >= 5) n = 1;
		w16(0x00, n);
		if ((r16(other) & 0x4000) && (r16(other) & 0xff) == n) {
			inc16(0x00);
			if (r16(0x00) >= 5) w16(0x00, 1);
		}
		w16(me, r16(0x00) | 0x4000);
		portrait(s);
		return;
	}
	if (pad & 0x0200) {                                /* Left */
		unsigned n = ((r16(me) & 0xff) - 1) & 0xffff;
		if (!n) n = 4;
		for (;;) {
			w16(0x00, n);
			if (!(r16(other) & 0x4000) || (r16(other) & 0xff) != n) break;
			n = (r16(0x00) - 1) & 0xffff;
			w16(0x00, n);
			if (!n) { w16(0x00, 4); break; }
		}
		w16(me, r16(0x00) | 0x4000);
		portrait(s);
		return;
	}
	if (pad & 0x1000) {                                /* Start: taken (not the other's taken one) */
		unsigned o = r16(other);
		if (o) {
			if (!(o & 0x8000)) goto done;
			if ((o & 0xff) == (r16(me) & 0xff)) return;
		}
		w16(0x0429, 0x28);
	done:
		w16(me, r16(me) | 0x8000);
		text(s ? 0x5877 : 0x5862, 0x9d1c, 1);
	}
}
/* the lying characters getting up ($EC:A820 / $A888: the lists $EC:A925 by character, to their end) */
static void rise(int s)
{
	unsigned i = s ? 0x078b : 0x0789, t = s ? 0x078f : 0x078d;
	if (r16(t)) { w16(t, r16(t) - 1); return; }
	unsigned y = ((r16(i) & 0xff) << 1) & 0xffff;
	unsigned p = c16(0xa925 + ((r16(i) >> 8) << 1));
	w16(0x00, p);
	if (c8(p + y) == 0xff) return;
	unsigned w = c16(p + y);
	w16(t, w >> 8);
	w16(0x02, w & 0xff);
	w16(0x05bb, s ? 2 : 0); w16(0x0534, s ? 0x7000 : 0x6000);
	shell_pieces(r16(0x02));
	inc16(i);
}
/* the exits ($EC:A8F0, $AA6D, $AB22): the screen faded out from brightness a a frame a step ($EC:038E; $AB22's
 * $EC:0346 is the same from 15), the windows (and after GAME OVER colour math) off, the slots cleared */
static void leave(int over, unsigned a)
{
	shell_fade_out(a, 1);
	ppu(0x2123, 0); ppu(0x2124, 0); ppu(0x2125, 0); ppu(0x212e, 0); ppu(0x420c, 0);
	if (over) { ppu(0x2130, 0); ppu(0x2131, 0); ppu(0x2132, 0); w8(0x043f, 0); }
	shell_0fa6();
	w16(0x0427, 0x8000);
	if (over) { w8(0x1f15, 0); w8(0x1f16, 0); w8(0x1f58, 0); }
	else { w8(0x1f15, r8(0x0785)); w8(0x1f16, r8(0x0787)); }   /* $EC:A918: the seats' characters */
}

int shell_cont_step(unsigned at)
{
	switch (at) {
	case 0x99c6: setup(); return 1;                    /* $24 */
	case 0x9fd0: counting(); return 1;                 /* $25 */
	case 0xa43d:                                       /* $26: PLAYER SELECT's set-up */
		inc16(0x0429);
		w16(0x042d, 0); w16(0x078d, 0); w16(0x078f, 0);
		w16(0x0789, (r16(0x0785) & 0xff) << 8);
		w16(0x078b, (r16(0x0787) & 0xff) << 8);
		return 1;
	case 0xa463: {                                     /* $27: PLAYER SELECT */
		unsigned a = r16(0x0785);
		if (a && !(a & 0x8000)) select_seat(0);
		a = r16(0x0787);
		if (a && !(a & 0x8000)) select_seat(1);
		rise(0);
		rise(1);
		return 1;
	}
	case 0xa8f0: leave(0, r8(0x0424)); return 1;       /* $28: the exit, the seats' characters */
	case 0xa94a:                                       /* $29: the crush */
		if (r16(0x0785)) {
			w16(0x05bb, 0); w16(0x0534, 0x6000);
			shell_pieces(c8(0x9d75 + ((r16(0x0785) << 1) & 0xffff)));
		}
		if (r16(0x0787)) {
			w16(0x05bb, 2); w16(0x0534, 0x7000);
			shell_pieces(c8(0x9d84 + ((r16(0x0787) << 1) & 0xffff)));
		}
		ppu(0x2130, 0x00); ppu(0x2131, 0x37); ppu(0x2132, 0xe0);
		w8(0x043f, 0xe0);
		inc16(0x0429);
		w16(0x042d, 0); w16(0x0444, 0);
		big(0x5864, 0x9d1c, 3);                        /* (blanks) */
		return 1;
	case 0xa9c8:                                       /* $2A: white, GAME OVER, black */
		if (r16(0x0444)) { w16(0x0444, r16(0x0444) - 1); return 1; }
		switch (r16(0x042d)) {                         /* ($EC:A9DE) */
		case 0:                                        /* $A9E6: the fixed colour up to white */
			if (r8(0x043f) == 0xff) { inc16(0x042d); w16(0x0444, 1); return 1; }
			w8(0x043f, r8(0x043f) + 1);
			w16(0x0444, 1);
			return 1;
		case 1:                                        /* $AA0C: BG3 alone, cleared, GAME OVER */
			ppu(0x212c, 0x04);
			shell_vram_fill_p(0x5800, 0x0800);
			big(0x5987, 0xab0c, 3);
			inc16(0x042d);
			w16(0x0444, 8);
			return 1;
		case 2:                                        /* $AA47: the fixed colour down to black, then 300 frames */
			if (r8(0x043f) == 0xe0) { inc16(0x042d); w16(0x0444, 0x012c); return 1; }
			w8(0x043f, r8(0x043f) - 1);
			w16(0x0444, 0);
			return 1;
		case 3: leave(1, r8(0x0424)); return 1;        /* $AA6D */
		}
		not_ported(0xeca9db);
		return 1;
	case 0xaab1: over_now(); return 1;                 /* $2B (reached from $24) */
	case 0xab16:                                       /* $2C */
		if (r16(0x0444)) { w16(0x0444, r16(0x0444) - 1); return 1; }
		leave(1, 0x0f);
		return 1;
	}
	return 0;
}
