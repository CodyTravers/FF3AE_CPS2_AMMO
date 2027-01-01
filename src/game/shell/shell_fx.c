/* The shell's effects and sprites ($EC:7024: the effect slots $05BD-$05DC, each a type $89-$9A by the table
 * $EC:7073: BG scroll motion, brightness fades, the sprite animations of the pictures), read from the 65816 code
 * and matched against Mesen2 recordings as shell.c.
 *
 * A slot y (0-$1E, even): $05BD+y the type (bit 15 in use, bit 14 started), $05FD+y, $061D+y, $063D+y, $065D+y,
 * $067D+y, $069D+y, $06BD+y its words; types $8F / $92 take slots from $0E down ($077D bits), the others from $10 up
 * ($077E bits). */
#include "shell.h"
#include "../engine/mem.h"

/* the 24-bit pointer at $30-$32 plus y (LDA [$30],Y) */
static uint32_t lp(unsigned y) { return (r24(0x30) + (y & 0xffff)) & 0xffffff; }
static unsigned lp8(unsigned y) { return sl8(lp(y)); }
static unsigned lp16(unsigned y) { return sl16(lp(y)); }
static unsigned sb7f(unsigned x) { return r7f(0xce00 + (x & 0xffff)); }   /* the script ($7F:CE00 + x) */

/* $EC:7097: a free slot for effect type a: its index (Y), in $05BB; $00 the type */
unsigned shell_fx_alloc(unsigned type)
{
	unsigned t = type & 0xff, y, x;
	w16(0x00, t);
	if (t == 0x8f || t == 0x92) {                   /* (the sprites' slots from $0E down: $077D from bit 7) */
		y = 0x0e; x = 7;
		for (unsigned a = r8(0x077d); a & 0x80; a = a << 1 & 0xff) { y -= 2; x--; }
		w8(0x077d, r8(0x077d) | cart8(0xec7108 + x));
	} else {
		y = 0x10; x = 0;
		for (unsigned a = r8(0x077e); a & 1; a >>= 1) { y += 2; x++; }
		w8(0x077e, r8(0x077e) | cart8(0xec7108 + x));
	}
	w16(0x05bd + y, r16(0x00) | 0x8000);
	w16(0x05bb, y);
	return y;
}
/* $EC:7118: free the slot $05BB */
void shell_fx_free(void)
{
	unsigned y = r16(0x05bb), t = r8(0x05bd + y);
	w16(0x05bd + y, 0);
	if (t == 0x8f || t == 0x92) {                   /* $714B: a sprite's slot: its picture off too */
		w16(0x046f + y, 0);
		w8(0x077d, r8(0x077d) & cart8(0xec7110 + (y >> 1)));
		return;
	}
	w8(0x077e, r8(0x077e) & cart8(0xec7110 + (((y - 0x10) & 0xffff) >> 1)));
}

/* $EC:1B71: a CGRAM queue entry ($03D2 + $0402: colour $00, size $02, source $04 / bank $06), sent by $EC:0ECA */
void shell_cgram_queue(void)
{
	unsigned x = r16(0x0402);
	w16(0x03d3 + x, r16(0x02));
	w16(0x03d5 + x, r16(0x04));
	w8(0x03d2 + x, r8(0x00));
	w8(0x03d7 + x, r8(0x06));
	w16(0x0402, x + 6);
}

/* $EC:78A7 (type $93): a BG scroll moving with an acceleration: $05FD frames, $063D the BG, $065D / $067D the x / y
 * speeds (8.8, signed), $069D / $06BD the fractions, $06DD / $06FD the accelerations added to the speeds */
static void fx_scroll_acc(void)
{
	unsigned y = r16(0x05bb), n = r16(0x05fd + y);
	if (!n) { shell_fx_free(); return; }
	w16(0x05fd + y, n - 1);
	unsigned s = r8(0x065d + y) + r8(0x069d + y);
	w8(0x069d + y, s);
	unsigned a = (r8(0x065e + y) + (s >> 8)) & 0xff;
	w8(0x00, a); w8(0x01, a & 0x80 ? 0xff : 0);
	s = r8(0x067d + y) + r8(0x06bd + y);
	w8(0x06bd + y, s);
	a = (r8(0x067e + y) + (s >> 8)) & 0xff;
	w8(0x04, a); w8(0x05, a & 0x80 ? 0xff : 0);
	unsigned b = (r16(0x063d + y) << 1) & 0xffff;
	w16(0x0404 + b, r16(0x0404 + b) + r16(0x00));
	w16(0x0414 + b, r16(0x0414 + b) + r16(0x04));
	w16(0x065d + y, r16(0x06dd + y) + r16(0x065d + y));
	w16(0x067d + y, r16(0x06fd + y) + r16(0x067d + y));
}

/* $EC:7AAD (type $99): BG1's palette 1 (colours 16-31) stepped through 9 palettes of the cart ($EB, by the tables
 * $EC:7B2D, the frames each by $EC:7B0D) while it is added to BG2; $05DD bit 15 started, $05FD the step, $061D the
 * frames left */
static void fx_blend(unsigned y)
{
	unsigned v = r16(0x05dd + y);
	if (!(v & 0x8000)) { w16(0x05dd + y, v | 0x8000); w16(0x061d + y, 1); }
	unsigned n = r16(0x061d + y);
	if (n) { w16(0x061d + y, n - 1); return; }
	shell_ppu(0x212d, 0x01);
	unsigned a = (r16(0x05fd + y) + 1) & 0xffff;
	if (a >= 0x0a) { shell_fx_free(); return; }
	w16(0x05fd + y, a);
	w16(0x061d + y, cart16(0xec7b0d + a * 2));
	w16(0x00, 0x10);
	w16(0x04, cart16(0xec7b2d + a * 2));
	w16(0x02, 0x20);
	w16(0x06, 0xeb);
	shell_cgram_queue();
}

/* $EC:7168 (type $89): a BG scroll moving: $05FD frames, $063D the BG, $065D / $067D the x / y speeds (8.8),
 * $069D / $06BD the fractions; the steps ($00 / $02) added to $0404+2*BG / $0414+2*BG */
static void fx_scroll(void)
{
	unsigned y = r16(0x05bb), n = r16(0x05fd + y);
	if (!n) { shell_fx_free(); return; }
	w16(0x05fd + y, n - 1);
	unsigned s = r8(0x065d + y) + r8(0x069d + y);
	w8(0x069d + y, s);
	unsigned a = (r8(0x065e + y) + (s >> 8)) & 0xff;
	w8(0x00, a);
	if (a & 0x80) not_ported(0xec7197);
	w8(0x01, 0);
	s = r8(0x067d + y) + r8(0x06bd + y);
	w8(0x06bd + y, s);
	a = (r8(0x067e + y) + (s >> 8)) & 0xff;
	w8(0x02, a);
	if (a & 0x80) not_ported(0xec71b4);
	w8(0x03, 0);
	unsigned b = (r16(0x063d + y) << 1) & 0xffff;
	w16(0x0404 + b, r16(0x0404 + b) + r16(0x00));
	w16(0x0414 + b, r16(0x0414 + b) + r16(0x02));
}

/* $EC:71D3 (type $8A): a brightness fade into $05B2 / $0424: $063D the start, $065D the end, $05FD frames,
 * $067D the step (8.8) into $069D, $06BD 0 up / else down */
static void fx_fade(unsigned y)
{
	unsigned v = r16(0x05bd + y), a;
	if (!(v & 0x4000)) {
		w16(0x05bd + y, v | 0x4000);
		a = r8(0x063d + y);
		w8(0x05b2, a); w8(0x0424, a);
		return;
	}
	unsigned n = r16(0x05fd + y);
	if (!n) {
		a = r8(0x065d + y);
		w8(0x05b2, a); w8(0x0424, a);
		shell_fx_free();
		return;
	}
	w16(0x05fd + y, n - 1);
	unsigned s = r8(0x067d + y) + r8(0x069d + y), c = s > 0xff;
	w8(0x069d + y, c ? 0 : s);                     /* ($7219: a carry out of the fraction clears it) */
	w8(0x069e + y, r8(0x067e + y) + r8(0x069e + y) + c);
	if (!r8(0x06bd + y)) a = r8(0x063d + y) + r8(0x069e + y);
	else { w8(0x00, r8(0x069e + y)); a = r8(0x063d + y) - r8(0x00); }
	w8(0x05b2, a); w8(0x0424, a);
}

/* $EC:73CA: the frame set (A, Z from the caller's XBA) into $0536-$0539: 0 the block at $7E:2000, n the game's
 * graphics set n - 1 (the table $C1:0000, 6 bytes a set: its address at +3) */
static void frame_set(unsigned a)
{
	if (!a) {
		w8(0x0538, 0x7e); w8(0x0539, 0x00);
		w16(0x0536, 0x2000);
		return;
	}
	unsigned y = (shell_mul8(a - 1, 6) + 3) & 0xffff;
	w16(0x0536, cart16(0xc10000 | y));
	w16(0x0538, cart8(0xc10000 | ((y + 2) & 0xffff)));
}
/* the set's header (at its start + y: a 24-bit offset from the set) as the pointer $30-$32 */
static void set_ptr(unsigned y)
{
	w16(0x30, r16(0x0536)); w16(0x32, r16(0x0538));
	unsigned s = lp16(y) + r16(0x0536);
	w8(0x32, lp8(y + 2) + r8(0x0538) + (s >> 16));
	w16(0x30, s);
}
/* $EC:7412: a DMA queue entry at $03D2+$0402 ($20 bytes from the pointer + $00, $0533 its VRAM slot) */
void shell_dma_entry(void)
{
	set_ptr(0);
	unsigned y = r16(0x0402);
	w16(0x03d3 + y, 0x0020);
	unsigned a = (r16(0x30) + r16(0x00)) & 0xffff;
	w16(0x03d5 + y, a);
	if (a + 0x20 > 0xffff) not_ported(0xec7452);
	w16(0x03d3 + y, 0x0020);
	w8(0x03d7 + y, r8(0x32));
	w8(0x03d2 + y, r8(0x0533));
	w16(0x0402, y + 6);
}
/* $EC:74CD: frame f's pieces into the list $0360+$03D0 (7 bytes each), the list's end in $04FB / $0517 + slot */
void shell_pieces(unsigned f)
{
	set_ptr((shell_mul8(f, 6) + 3) & 0xffff);
	unsigned y = 0, x = r16(0x03d0);
	for (unsigned b; (b = lp8(y)) != 0xff;) {
		unsigned t = (b << 5) & 0xffff;
		w16(0x0362 + x, t);
		w16(0x00, t);
		y++;
		unsigned o = lp16(y) + r16(0x0536);
		w16(0x0364 + x, o);
		w16(0x08, o >> 16);
		y += 2;
		if ((o & 0xffff) + t > 0xffff) {           /* $7538: across a bank's end: two entries */
			unsigned n = (0x10000 - (o & 0xffff)) & 0xffff;
			w16(0x0362 + x, n); w16(0x02, n);
			unsigned b = (lp8(y) + r8(0x08) + r8(0x0538)) & 0xff;
			w8(0x0366 + x, b); w8(0x04, b);
			y++;
			unsigned v = ((lp8(y) << 4) + r16(0x0534)) & 0xffff;
			w16(0x0360 + x, v); w16(0x06, v);
			x = (x + 7) & 0xffff;
			w16(0x03d0, x);
			y++;
			w16(0x0364 + x, 0);
			w16(0x0362 + x, (r16(0x00) - r16(0x02)) & 0xffff);
			w8(0x0366 + x, r8(0x04) + 1);
			w16(0x02, r16(0x02) >> 1);
			w16(0x0360 + x, (r16(0x06) + r16(0x02)) & 0xffff);
			x = (x + 7) & 0xffff;
			w16(0x03d0, x);
			continue;
		}
		w8(0x0366 + x, lp8(y) + r8(0x0538) + r8(0x08));
		y++;
		w16(0x0360 + x, (lp8(y) << 4) + r16(0x0534));
		x = (x + 7) & 0xffff;
		w16(0x03d0, x);
		y++;
	}
	unsigned s = r16(0x05bb), a = y + 1 + r16(0x30);
	w16(0x04fb + s, a);
	w16(0x0517 + s, r16(0x32) + (a >> 16));
}
/* $EC:75EE: the sprite's place $04A7 / $048B: $06DD+$071D / $06FD+$073D less its BG's scroll ($067D) */
static void sprite_xy(void)
{
	unsigned y = r16(0x05bb), b = (r8(0x067d + y)) << 1;
	w16(0x00, r16(0x0404 + b));
	w16(0x02, r16(0x0414 + b));
	w16(0x04a7 + y, r16(0x06dd + y) + r16(0x071d + y) - r16(0x00));
	w16(0x048b + y, r16(0x06fd + y) + r16(0x073d + y) - r16(0x02) - 1);
}
/* the sprite's start ($EC:7262 / $EC:77B6): its VRAM slot ($0533), the frame set, the palette's DMA (from the set's
 * palettes + $00), the picture on, its attribute ($04DF: palette, VRAM page by the slot, priority 3 or by the BG 2) */
static void sprite_start(unsigned y, int script_list)
{
	w8(0x0533, (y << 3) + 0x80);
	y = r16(0x05bb);
	unsigned m = r16(0x067d + y);
	w16(0x00, m & 0xff00 ? 0 : (r16(0x065d + y) << 5) & 0xffff);
	frame_set(m >> 8);
	shell_dma_entry();
	y = r16(0x05bb);
	w16(0x046f + y, 1);
	w16(0x04c3 + y, 0);
	w16(0x00, 0x3000);
	w16(0x02, (y & 0xff) << 8 | (y >> 8 & 0xff));
	unsigned k = r8(0x067d + y);
	if (script_list ? k && k != 7 : k && k < 6) w16(0x00, 0x2000);
	w16(0x04df + y, (r16(0x069d + y) | r16(0x00)) + r16(0x02));
}
/* $EC:7314 / $EC:787C: frame table entry x shown by its handler ($EC:733F: 0 its pieces, 1 hidden for its frames) */
static void frame_show(unsigned y, unsigned x)
{
	w16(0x0534, (r16(0x069d + y) << 4) + 0x4000);
	frame_set(r16(0x067d + y) >> 8);
	unsigned h = cart8(0xedd24f + x);
	if (h == 1) {                                  /* $739F */
		y = r16(0x05bb);
		w16(0x046f + y, 0);
		w16(0x061d + y, cart8(0xedd24e + x));
		w16(0x077f, r16(0x077f) + r16(0x061d + y));
		w16(0x063d + y, x + 9);
		return;
	}
	if (h) not_ported(0xec0000 | cart16(0xec733f + h * 2));
	/* $7343 */
	shell_pieces(cart16(0xedd247 + x));
	y = r16(0x05bb);
	x = r16(0x063d + y);
	w16(0x071d + y, cart16(0xedd249 + x));
	w16(0x073d + y, cart16(0xedd24b + x));
	w16(0x00, cart8(0xedd24d + x) << 8);
	w16(0x04df + y, (r16(0x04df + y) & 0x3fff) | r16(0x00));
	w16(0x046f + y, 1);
	w16(0x061d + y, cart8(0xedd24e + x));
	w16(0x077f, r16(0x077f) + r16(0x061d + y));
	w16(0x063d + y, x + 9);
	sprite_xy();
}
/* $EC:724E (type $8F): a sprite animation: $063D the frame table entry ($ED:D247, 9 bytes: frame, dx, dy, attribute
 * high byte, frames, handler), $061D the frames left, $06BD the loop's entry, $065D its tiles, $067D the BG (low
 * byte) and the set (high), $069D its palette / VRAM, $05FD the loops (0: for good) */
static void fx_sprite(unsigned y)
{
	unsigned v = r16(0x05bd + y);
	if (!(v & 0x4000)) {
		w16(0x05bd + y, v | 0x4000);
		sprite_start(y, 0);
	}
	/* $72CB */
	y = r16(0x05bb);
	unsigned n = (r16(0x061d + y) - 1) & 0xffff;
	if (n) { w16(0x061d + y, n); sprite_xy(); return; }
	unsigned x = r16(0x063d + y);
	if (cart16(0xedd247 + x) == 0xffff) {
		n = r16(0x05fd + y);
		if (n == 1) { shell_fx_free(); return; }  /* $72FB: the last loop */
		if (n) w16(0x05fd + y, n - 1);
		w16(0x063d + y, r16(0x06bd + y));
		sprite_xy();
		return;
	}
	frame_show(y, x);
}
/* $EC:7758 (type $92): a sprite animation through a list of the frame tables' entries in the script ($075D: the
 * list's place, to $FF; $06BD its start), each entry's frames played as $8F's; $05FD the loops (0: for good) */
static void fx_sprite_list(unsigned y)
{
	unsigned v = r16(0x05bd + y);
	int start = 0;
	if (!(v & 0x4000)) { w16(0x05bd + y, v | 0x4000); start = 1; }
	for (;;) {
		if (start) {                               /* $776C: the list's entry: its frame table's start */
			y = r16(0x05bb);
			unsigned set = r8(0x067e + y);
			w16(0x00, (cart16(0xec690d + set * 2) - 0xd247) & 0xffff);
			w16(0x065d + y, sb7f(r16(0x075d + y)));
			unsigned e = (cart16(0xedd247 + ((r16(0x065d + y) * 2 + r16(0x00)) & 0xffff)) + r16(0x00)) & 0xffff;
			w16(0x06dd + y, cart16(0xedd247 + e)); e += 2;
			w16(0x06fd + y, cart16(0xedd247 + e)); e += 2;
			w16(0x063d + y, e);
			sprite_start(y, 1);
			start = 0;
		}
		/* $781F */
		y = r16(0x05bb);
		unsigned n = (r16(0x061d + y) - 1) & 0xffff;
		if (n) { w16(0x061d + y, n); sprite_xy(); return; }
		unsigned x = r16(0x063d + y);
		if (cart16(0xedd247 + x) != 0xffff) { frame_show(y, x); return; }
		unsigned a = (r16(0x075d + y) + 1) & 0xffff;   /* the list's next entry, or its end */
		start = 1;
		if (sb7f(a) != 0xff) { w16(0x075d + y, a); continue; }
		n = r16(0x05fd + y);
		if (n == 1) { shell_fx_free(); return; }
		if (n) w16(0x05fd + y, n - 1);
		w16(0x075d + y, r16(0x06bd + y));
	}
}
/* $EC:794A (type $97): windows 1 / 2 closed a line at a time from the top and the bottom ($0576 / $0583's line
 * counts: the open middle's two halves shrink, the shut edges grow), a step every $065D frames; shut, the slot freed */
static void fx_close(unsigned y)
{
	unsigned v = r16(0x05bd + y);
	if (!(v & 0x4000)) { w16(0x05bd + y, v | 0x4000); return; }
	unsigned n = r16(0x063d + y);
	if (n) { w16(0x063d + y, n - 1); return; }
	w16(0x063d + y, r16(0x065d + y));
	unsigned a = r8(0x057a);
	if (a == 1) {
		w8(0x057b, 0); w8(0x057d, 0); w8(0x0588, 0); w8(0x058a, 0);
		shell_fx_free();
		return;
	}
	a--;
	w8(0x057a, a); w8(0x057c, a); w8(0x0587, a); w8(0x0589, a);
	w8(0x0578, r8(0x0578) + 1); w8(0x057e, r8(0x057e) + 1); w8(0x0585, r8(0x0585) + 1); w8(0x058b, r8(0x058b) + 1);
}
/* $EC:7B4D (type $9A): BG2's palette 3 (CGRAM $30) stepped through eight of bank $EB's palettes ($EC:7BB4), the
 * frames each by $EC:7BA2 (the first after $20) */
static void fx_pal3(unsigned y)
{
	unsigned v = r16(0x05dd + y);
	if (!(v & 0x8000)) { w16(0x05dd + y, v | 0x8000); w16(0x061d + y, 0x20); }
	unsigned n = r16(0x061d + y);
	if (n) { w16(0x061d + y, n - 1); return; }
	unsigned a = (r16(0x05fd + y) + 1) & 0xffff;
	if (a >= 9) { shell_fx_free(); return; }
	w16(0x05fd + y, a);
	w16(0x061d + y, cart16(0xec7ba2 + a * 2));
	w16(0x00, 0x30);
	w16(0x04, cart16(0xec7bb4 + a * 2));
	w16(0x02, 0x20);
	w16(0x06, 0xeb);
	shell_cgram_queue();
}

/* one slot's effect by its type (the table $EC:7073), with $05BB the slot; returns $05BB after */
static unsigned fx_run(unsigned y)
{
	w16(0x05bb, y);
	unsigned t = r8(0x05bd + y);
	switch (t) {
	case 0x89: fx_scroll(); break;
	case 0x8a: fx_fade(y); break;
	case 0x8f: fx_sprite(y); break;
	case 0x92: fx_sprite_list(y); break;
	case 0x97: fx_close(y); break;
	case 0x9a: fx_pal3(y); break;
	case 0x93: fx_scroll_acc(); break;
	case 0x99: fx_blend(y); break;
	case 0x94:                                     /* $7925: the flash's frames, then the colour math off */
		if (r16(0x05fd + y)) { w16(0x05fd + y, r16(0x05fd + y) - 1); break; }
		shell_ppu(0x2130, 0); shell_ppu(0x2131, 0);
		w8(0x043f, 0);
		shell_ppu(0x2132, 0);
		shell_fx_free();
		break;
	case 0x8b: case 0x8c: case 0x8d: case 0x8e: case 0x90: case 0x95: case 0x96: case 0x98: break;   /* $7167 RTS */
	default:
		if (t >= 0x89 && t <= 0x9a) not_ported(0xec0000 | cart16(0xec7073 + (t - 0x89) * 2));
		not_ported(0xec7057);
	}
	return r16(0x05bb);
}
/* $EC:7024: the effects ($05A4 bit 15): the slots in use, $10-$1E then 0-$0E */
void shell_effects(void)
{
	if (!(r16(0x05a4) & 0x8000)) return;
	for (unsigned y = 0x10; y < 0x20; y = (y + 2) & 0xffff)
		if (r16(0x05bd + y) & 0x8000) y = fx_run(y);
	for (unsigned y = 0; y < 0x10; y = (y + 2) & 0xffff)
		if (r16(0x05bd + y) & 0x8000) y = fx_run(y);
}
