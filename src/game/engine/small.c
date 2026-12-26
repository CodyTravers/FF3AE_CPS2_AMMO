/* The small objects (FF3 $C0:C869, a fixed task; the "ItemControl" of its error text): items and thrown weapons in
 * 8 slots of $30 bytes at $0B00-$0C50, outside the big objects' $100-byte slots. Each has a little script of its
 * own ([+17], 5-byte frames: time, graphics set, frame, palette, attributes; negative bytes are commands), its
 * sprite VRAM from the table $0C80 (8 entries: id, size), a fall and bounce (+0A height, +10 its speed) and a drift
 * (+0C / +0E) against the map, and a life (+12). The animation ops $4D / $4E / $51, the spawner's $FC and the hit
 * detection use them. Read from the 65816 code (captures/re/c0_set2.txt, out/dis/small.txt), matched slice by
 * slice against Mesen2 recordings (tools/harness/ff3_check.c).
 *
 * Fields: +00 kind (0 free), +01 a restart (kind / item, $CA3F), +02 flags (0 thrown, 1 bounce off the map,
 * 2 blink, 3 stops, 4 leaves off-screen, 5 ends when it lands, 6 random drift), +03 the frame's time, +04 the VRAM
 * tile | $E0, +05 attributes, +06 x, +08 depth, +0A height, +0C / +0E drift, +10 the fall speed, +12 life,
 * +13 palette, +14-+16 the graphics base, +17-+19 the script, +1A-+1C the frame record, +1D / +1E the sprite piece
 * buffer, +20 bit 0 hits, +21 / +22 / +23 the hit's reaction / side / damage, +24 / +26 its box, +28 the thrower,
 * +2A / +2B the VRAM id / size, +2C points. */
#include "small.h"
#include "obj.h"
#include "collide.h"
#include "sys.h"

static inline int cmp_minus(unsigned a, unsigned m) { return ((a - m) & 0x8000) != 0; }
static inline int cmp_minus8(unsigned a, unsigned m) { return ((a - m) & 0x80) != 0; }

/* a small object's script byte / word at +17 + i */
static unsigned ib(unsigned s, unsigned i) { return long8((o24(s, 0x17) + i) & 0xFFFFFF); }
static unsigned iw(unsigned s, unsigned i) { return long16((o24(s, 0x17) + i) & 0xFFFFFF); }
static void add17(unsigned s, unsigned n)          /* the 24-bit script pointer + n (8-bit adds with carry) */
{
	unsigned c = o8(s, 0x17) + n;
	so8(s, 0x17, c);
	c = o8(s, 0x18) + (c >> 8);
	so8(s, 0x18, c);
	so8(s, 0x19, o8(s, 0x19) + (c >> 8));
}

/* $C0:CEDB: the first free slot, or 0 */
unsigned small_find(void)
{
	for (unsigned s = 0x0b00; s != 0x0c80; s += 0x30)
		if (!r8(s)) return s;
	return 0;
}

/* $C0:CFB1: sprite VRAM for id $0002 of size $0004 in the 8-entry table $0C80 (id, size), as $C0:747F does for
 * the big objects: the id's own entry if it has one, else the first gap big enough. Out: $0000 (16-bit) the
 * entry's offset, or $FFFF. */
void small_vram(void)
{
	unsigned id = r8(0x0002), size = r8(0x0004);
	unsigned x = 0, y = 0;
	for (;;) {
		unsigned a = r8(0x0c80 + x);
		if (!a) {
			x += 2;
			if (cmp_minus(x, 0x0010)) continue;
			w16(0x0000, y);
			if (!cmp_minus8((x - r8(0x0000)) & 0xFF, size)) goto take;
			goto fail;
		}
		if (a == id) {
			w16(0x0000, y);
			if (x == r16(0x0000)) return;           /* its own entry */
			goto drop;
		}
		w16(0x0000, y);
		if (!cmp_minus8((x - r8(0x0000)) & 0xFF, size)) {
			for (;;) {                             /* a gap here: drop the id's entry further on, if any */
				x += 2;
				if (!cmp_minus(x, 0x0010)) goto take;
				if (r8(0x0c80 + x) == id) goto drop;
			}
		}
		x = (x + r8(0x0c81 + x)) & 0xFF;
		if (!cmp_minus8(x, 0x10)) goto fail;
		y = x;
	}
drop:
	w8(0x0c80 + x, 0);
	w8(0x0c81 + x, 0);
take:
	w8(0x0c80 + y, r8(0x0002));
	w8(0x0c81 + y, r8(0x0004));
	w16(0x0000, y);
	return;
fail:
	w16(0x0000, 0xffff);
}

/* $C0:CEF9: a small object in slot s from the scratch: $0008 kind, its VRAM (id $0C90 + 1, size by kind from
 * $C0:CF91), $0006 / $0007 +01 / +02, $0009 life, $000A-$0012 x, depth, height, drift x, fall speed, $0014 palette,
 * $0015 / $0016 +20 / +21, $0018 the thrower, $001A damage, $001C points. Out: $0000 the slot ($FF.. no VRAM). */
void small_create(unsigned s)
{
	w8(0x0002, r8(0x0c90) + 1);
	w8(0x0004, cart8(0xc0cf91 + ((r8(0x0008) - 1) & 0xFF)) << 1);
	small_vram();
	if (r8(0x0000) == 0xff) return;
	so8(s, 0x04, r8(0x0000) | 0xe0);
	w8(0x0c90, r8(0x0c90) + 1);
	so8(s, 0x2a, r8(0x0002));
	so8(s, 0x2b, r8(0x0004));
	so8(s, 0x01, r8(0x0006));
	so8(s, 0x02, r8(0x0007));
	so8(s, 0x00, r8(0x0008));
	so8(s, 0x12, r8(0x0009));
	so16(s, 0x06, r16(0x000a));
	so16(s, 0x08, r16(0x000c));
	so16(s, 0x0a, r16(0x000e));
	so16(s, 0x0c, r16(0x0010));
	so8(s, 0x0e, 0);
	so8(s, 0x0f, 0);
	so16(s, 0x10, r16(0x0012));
	so8(s, 0x13, r8(0x0014));
	so8(s, 0x20, r8(0x0015));
	so8(s, 0x21, r8(0x0016));
	so16(s, 0x28, r16(0x0018));
	so8(s, 0x23, r8(0x001a));
	so16(s, 0x2c, r16(0x001c));
	so8(s, 0x03, 0);
	w16(0x0000, s);
}

/* the 3-byte pointer at p + 3 * n into +17 (through $0000-$0002, as the code does) */
static void script_entry(unsigned s, unsigned n)
{
	w16(0x1e86, n);
	unsigned y = n * 3;
	uint32_t p = o24(s, 0x17);
	w8(0x0000, long8((p + y) & 0xFFFFFF));
	w8(0x0001, long8((p + y + 1) & 0xFFFFFF));
	w8(0x0002, long8((p + y + 2) & 0xFFFFFF));
	so8(s, 0x17, r8(0x0000));
	so8(s, 0x18, r8(0x0001));
	so8(s, 0x19, r8(0x0002));
}

/* $C0:CA3F: restart the script: kind +00's table from $C1:00BA, then entry +01 of it */
static void small_restart(unsigned s)
{
	so8(s, 0x17, cart8(0xc100ba));
	so8(s, 0x18, cart8(0xc100bb));
	so8(s, 0x19, cart8(0xc100bc));
	script_entry(s, (o8(s, 0x00) - 1) & 0xFF);
	script_entry(s, (o8(s, 0x01) - 1) & 0xFF);
}

/* $C0:CB35: the frame's chunk list ([+1A]: tile count, 16-bit offset from the graphics base +14, its bank, VRAM
 * tile from +04; $FF ends) into the sprite DMA queue $0FC6 (as $C0:7E0F does for the big objects). Returns the
 * index of the $FF. */
static unsigned small_dma(unsigned s)
{
	uint32_t p = o24(s, 0x1a);
	unsigned y = 0;
#if !FF3_SNES_VIDEO
	if ((p >> 16 & 0xff) >= 0xc0) {                  /* (the CPS-2 build: only the list's end, through one decode) */
		const uint8_t *q = cart_ptr(p);
		for (unsigned lim = 0x10000 - (p & 0xffff); y < lim; y += 5)
			if (q[y] == 0xff) {
				if (y) sprite_queue_note();            /* (a chunk the SNES would queue: sys.h) */
				return y;
			}
		y = 0;                                         /* (past the bank's end: read as the loop below does) */
	}
#endif
	for (;;) {
		unsigned a = long8((p + y) & 0xFFFFFF);
		if (a == 0xff) return y;
		y++;
#if FF3_SNES_VIDEO
		unsigned size = (a << 5) & 0xFFFF;
		unsigned x = r16(0x0fc0);
		w16(0x0fc6 + x, size);
		w16(0x0fc2, r16(0x0fc2) + size);
		unsigned lo = long16((p + y) & 0xFFFFFF) + o16(s, 0x14);
		w16(0x0fc8 + x, lo);
		y += 2;
		w8(0x0fca + x, long8((p + y) & 0xFFFFFF) + o8(s, 0x16) + (lo >> 16));
		y++;
		unsigned v = (long16((p + y) & 0xFFFFFF) + o16(s, 0x04)) & 0xFF;
		y++;
		w16(0x0fcb + x, ((v << 4) + 0x6000) & 0xFFFF);
		x += 7;
		w16(0x0fc0, x);
		unsigned n = r16(0x0fbf + x);
		w16(0x0000, n);
		if (n + r16(0x0fc1 + x) >= 0x10000) {         /* the chunk crosses a bank: split it */
			unsigned d = (0x10000 - r16(0x0fc1 + x)) & 0xFFFF;
			w16(0x0fbf + x, d);
			w16(0x0002, d);
			w16(0x0fcb + x, (d >> 1) + r16(0x0fc4 + x));
			w16(0x0fc6 + x, r16(0x0000) - r16(0x0002));
			w8(0x0fca + x, r8(0x0fc3 + x) + 1);
			w8(0x0fc8 + x, 0);
			w8(0x0fc9 + x, 0);
			w16(0x0fc0, x + 7);
		}
#else
		y += 4;                                    /* no DMA on the CPS-2: the sprite is drawn from +1A */
		sprite_queue_note();                       /* (the chunk the SNES would queue: sys.h) */
#endif
	}
}

/* $C0:CABA: the frame at the script's (set, frame): the set's graphics base (+14, from $C1:0000), the frame record
 * (+1A), its chunks queued and +1A moved past them to the piece list */
static void small_frame(unsigned s, unsigned set, unsigned frame)   /* (set, frame: the script's bytes 1 and 2) */
{
	unsigned x = ((set - 1) & 0xFF) * 2;
	w16(0x1e86, x);
	x = (x * 3) & 0xFFFF;
	const uint8_t *t = cart_ptr(0xc10003 + x);        /* (the set's base: one decode) */
	so16(s, 0x14, p16(t));
	so8(s, 0x16, t[2]);
	unsigned y = frame * 2;
	w16(0x1e86, y);
	y = y * 3 + 3;
	uint32_t g = o24(s, 0x14);
	const uint8_t *q = cart_run((g + y) & 0xFFFFFF, 3);   /* (the frame's record: one decode when in one cart bank) */
	w8(0x0000, q ? q[0] : long8((g + y) & 0xFFFFFF));
	w8(0x0001, q ? q[1] : long8((g + y + 1) & 0xFFFFFF));
	w8(0x0002, q ? q[2] : long8((g + y + 2) & 0xFFFFFF));
	unsigned c = o8(s, 0x14) + r8(0x0000);
	so8(s, 0x1a, c);
	c = o8(s, 0x15) + r8(0x0001) + (c >> 8);
	so8(s, 0x1b, c);
	so8(s, 0x1c, o8(s, 0x16) + r8(0x0002) + (c >> 8));
	unsigned n = small_dma(s) + 1;
	c = n + o16(s, 0x1a);
	so16(s, 0x1a, c);
	so8(s, 0x1c, o8(s, 0x1c) + (c >> 16));
}

/* $C0:CD60: is the small object's new depth ($0004) inside enemy x's body (its box record's +38 / +3C)? */
static unsigned body_hit(unsigned s, unsigned x)
{
	unsigned d = (r16(0x0004) + o16(s, 0x08) + 0x0040 - r16(x + 0x36)) & 0xFFFF;
	if ((d & 0x8000) || !cmp_minus(d, 0x00c0)) return 0;
	uint32_t p = r24(x + 0xbd);
	w16(0x0006, long16((p + 0x38) & 0xFFFFFF) + r16(x + 0x34));
	w16(0x0008, long16((p + 0x3c) & 0xFFFFFF) + r16(x + 0x34));
	if (cmp_minus(r16(0x0004), r16(0x0006))) return 0;
	if (!cmp_minus(r16(0x0004), r16(0x0008))) return 0;
	return 1;
}

/* $C0:CD21: the enemies that block (+0B bit 7) in the way; as the code has it, $0900's answer is dropped */
static unsigned bodies_in_way(unsigned s)
{
	if ((r16(0x0700 + 0x0b) & 0x0080) && body_hit(s, 0x0700)) return 1;
	if ((r16(0x0800 + 0x0b) & 0x0080) && body_hit(s, 0x0800)) return 1;
	if (r16(0x0900 + 0x0b) & 0x0080) (void)body_hit(s, 0x0900);
	if (r16(0x0a00 + 0x0b) & 0x0080) return body_hit(s, 0x0a00);
	return 0;
}

/* $C0:CBD8: one frame of movement: gone when out of the camera's reach (+02 bit 4), a random drift once (bit 6),
 * the fall (+10 down by 3 a frame into the height +0A) and a bounce at the floor (bit 2: up at a quarter of the
 * speed, the drift halved; else it stops: +01 = 1), then x / depth by the drift if the map lets it (and no
 * blocking enemy); a thrown one (bit 0) that hits the map's edge bounces back (a sound, +01 = 2). Bit 5: gone when
 * it lands; bit 3: once still, it blinks for $3C frames. */
static void small_move(unsigned s)
{
	if (o8(s, 0x02) & 0x10) {
		unsigned a = (r16(0x0d84) - 0x0200) & 0xFFFF;
		if (!cmp_minus(a, o16(s, 0x06))) { so8(s, 0x00, 0); return; }
		a = (a + 0x1400) & 0xFFFF;
		if (cmp_minus(a, o16(s, 0x06))) { so8(s, 0x00, 0); return; }
	}
	if (!(o16(s, 0x10) | o16(s, 0x0a))) {
		if (o16(s, 0x02) & 0x0040) {
			unsigned c = rng() & 0x001f;
			if (c & 0x0010) c |= 0xffe0;
			so16(s, 0x0c, c);
			c = rng() & 0x000f;
			if (c & 0x0008) c |= 0xfff0;
			so16(s, 0x0e, c);
			so16(s, 0x02, o16(s, 0x02) & ~0x0040);
		}
	} else if (!(o16(s, 0x02) & 0x0001)) {
		so16(s, 0x10, o16(s, 0x10) - 3);
		unsigned h = (o16(s, 0x10) + o16(s, 0x0a)) & 0xFFFF;
		so16(s, 0x0a, h);
		if (h & 0x8000) {
			so16(s, 0x0a, 0);
			int stop = 0;
			if (!(o16(s, 0x02) & 0x0004)) {
				so16(s, 0x0c, 0);
				stop = 1;
			} else {
				unsigned v = ((0x10000 - o16(s, 0x10)) & 0xFFFF) >> 2;
				so16(s, 0x10, v);
				if (!v) stop = 1;
				else if (!(o16(s, 0x0c) & 0x8000)) so16(s, 0x0c, o16(s, 0x0c) >> 1);
				else so16(s, 0x0c, 0x10000 - (((0x10000 - o16(s, 0x0c)) & 0xFFFF) >> 1));
			}
			if (stop) {
				so16(s, 0x10, 0);
				so8(s, 0x01, 1);
			}
		}
	}
	w16(0x0002, o16(s, 0x0c) + o16(s, 0x06));
	w16(0x0004, o16(s, 0x08) + o16(s, 0x0e));
	if (o16(s, 0x02) & 0x0001) {
		if (map_at() & 0x0080) goto move;
		w16(0x0000, 4);
		sfx_push();
		oclr(s, 0x02, 0x01);
		oset(s, 0x02, 0x08);
		so8(s, 0x01, 2);
		so16(s, 0x0c, (o16(s, 0x0c) & 0x8000) ? 0x0010 : 0xfff0);
		so16(s, 0x0e, 0);
		so16(s, 0x10, 0x0020);
		goto after;
	}
	if (o16(s, 0x02) & 0x0002) goto move;
	if (!(map_at() & 0x0080) || bodies_in_way(s)) goto after;
move:
	so16(s, 0x06, r16(0x0002));
	so16(s, 0x08, r16(0x0004));
after:
	if (o16(s, 0x02) & 0x0020) {
		if (!(o16(s, 0x10) | o16(s, 0x0a))) so8(s, 0x00, 0);
		return;
	}
	if ((o16(s, 0x02) & 0x0008) && !(o16(s, 0x0c) | o16(s, 0x10)) && !o8(s, 0x12)) {
		so8(s, 0x12, 0x3c);
		oset(s, 0x02, 0x02);
	}
}

#if FF3_SNES_VIDEO
/* $C0:CEAB: the screen position (1/16 px to px, from the camera $0D84 / $0D86, the height raised) into
 * $0002 / $0004 */
static void small_screen(unsigned s)
{
	unsigned a = ((o16(s, 0x06) - r16(0x0d84)) & 0xFFFF) >> 4;
	if (a & 0x0800) a |= 0xf000;
	w16(0x0002, a);
	a = ((o16(s, 0x08) - r16(0x0d86) - o16(s, 0x0a)) & 0xFFFF) >> 4;
	if (a & 0x0800) a |= 0xf000;
	w16(0x0004, a);
}

/* $C0:CDA7: the frame's pieces ([+1A]: tile, attributes (bit 1: 32 px), dy, dx; a negative tile ends) on screen into
 * the object's piece buffer at $7E:[+1D] (5 bytes: x, y, tile, attributes, size and x bit 8), then the buffer into
 * the display list ($0320 / $0322) */
static void small_draw(unsigned s)
{
	small_screen(s);
	w8(0x0006, (o8(s, 0x13) | o8(s, 0x05)) & 0xfe);
	uint32_t p = o24(s, 0x1a);
	unsigned x = o16(s, 0x1d), y = 0;
	w8(0x0000, 0);
	for (;;) {
		unsigned a = long8((p + y) & 0xFFFFFF);
		if (a & 0x80) break;
		w8(x + 2, a + o8(s, 0x04));
		y++;
		unsigned b = long8((p + y) & 0xFFFFFF);
		w8(x + 3, (b & 0xc0) ^ r8(0x0006));
		w8(0x000a, 0x10);
		w8(x + 4, b & 0x02);
		if (b & 0x02) w8(0x000a, 0x20);
		w8(0x000b, 0);
		y++;
		unsigned v;
		if (r8(0x0006) & 0x80) v = r16(0x0004) - r16(0x000a) + long16((p + y) & 0xFFFFFF);
		else v = r16(0x0004) - long16((p + y) & 0xFFFFFF);
		v &= 0xFFFF;
		if (cmp_minus(v, 0xfff0) || !cmp_minus(v, 0x00e0)) { y += 4; continue; }
		w8(x + 1, v - 1);
		y += 2;
		unsigned h;
		if (r8(0x0006) & 0x40) h = r16(0x0002) - long16((p + y) & 0xFFFFFF) - r16(0x000a);
		else h = r16(0x0002) + long16((p + y) & 0xFFFFFF);
		h &= 0xFFFF;
		if (!cmp_minus(h, 0x0100) || cmp_minus(h, 0xffe0)) { y += 2; continue; }
		w8(x, h);
		w8(x + 4, r8(x + 4) | ((h >> 8) & 1));
		y += 2;
		x += 5;
		w8(0x0000, r8(0x0000) + 1);
	}
	unsigned n = r8(0x0000);
	if (!n) return;
	unsigned q = r16(0x0320), e = r16(0x0322 + q);
	w8(e, n);
	w8(e + 1, o8(s, 0x02) & 0x02);
	w8(e + 5, o8(s, 0x1d));
	w16(e + 6, o16(s, 0x1e));
	w16(e + 3, o16(s, 0x08));
	q += 2;
	w16(0x0322 + q, e + 8);
	w16(0x0320, q);
}
#endif

/* the script's commands (negative bytes; $C0:C9BC): returns the bytes to step over, 0 when +17 is set */
static unsigned small_command(unsigned s, unsigned c)
{
	switch (c) {
	case 0:                                        /* $FF ($C9DB): jump */
		w8(0x0000, ib(s, 1));
		w8(0x0001, ib(s, 2));
		w8(0x0002, ib(s, 3));
		so8(s, 0x17, r8(0x0000));
		so8(s, 0x18, r8(0x0001));
		so8(s, 0x19, r8(0x0002));
		so8(s, 0x03, 0);
		return 0;
	case 1:                                        /* $FE ($CA07): a hit box; it hits (+20 bit 0) on any side */
		so16(s, 0x24, iw(s, 1));
		so16(s, 0x26, iw(s, 3));
		oset(s, 0x20, 0x01);
		so8(s, 0x22, 0x3f);
		return 5;
	case 2:                                        /* $FD ($CA25): drift and fall speed */
		so16(s, 0x0c, iw(s, 1));
		so16(s, 0x0e, iw(s, 3));
		so16(s, 0x10, iw(s, 5));
		return 7;
	default:
		not_ported(0xc0c9c2);                      /* "ItemControl Command Unr..." */
		return 0;
	}
}

/* the VRAM table's entry of id +2A freed */
static void free_vram(unsigned s)
{
	unsigned a = o8(s, 0x2a);
	for (unsigned x = 0; x < 0x10; x += 2)
		if (r8(0x0c80 + x) == a) {
			w8(0x0c80 + x, 0);
			w8(0x0c81 + x, 0);
			return;
		}
}

/* one small object's frame ($C0:C8B9) */
static void small_step(unsigned s)
{
	if (!o8(s, 0x00)) return;
	if (o8(s, 0x01)) {
		small_restart(s);
		so8(s, 0x01, 0);
		so8(s, 0x03, 0);
		so8(s, 0x22, 0);
	}
	for (;;) {
		/* (the frame's 5 bytes through one decode when they are cart data in one bank, as ib reads them; +17 moves only
		 * at the loop's end or in a command) */
		const uint8_t *q = cart_run(o24(s, 0x17), 5);
#define IB(i) (q ? (unsigned)q[i] : ib(s, i))
		unsigned a = IB(0);
		if (!a) goto gone;
		if (a & 0x80) {
			unsigned n = small_command(s, ((0x100 - a) - 1) & 0xFF);
			if (n) add17(s, n);
			continue;
		}
		if (!o8(s, 0x03)) {                        /* a new frame */
			so8(s, 0x03, 1);
			w8(0x0002, o8(s, 0x2a));
			w8(0x0004, o8(s, 0x2b));
			small_vram();
			so8(s, 0x04, r8(0x0000) | 0xe0);
			small_frame(s, IB(1), IB(2));
			unsigned p = IB(3);
			if (!(p & 0x80)) {
				w8(0x0000, p);
				so8(s, 0x13, (o8(s, 0x13) & 0xf0) | p);
			}
			so8(s, 0x05, (o8(s, 0x20) & 0x02) ? IB(4) ^ 0x40 : IB(4));
			break;
		}
		unsigned t = a, f = o8(s, 0x03);
#undef IB
		if (t != f && !cmp_minus8(t, f)) {         /* the frame's time runs */
			so8(s, 0x03, f + 1);
			break;
		}
		so8(s, 0x03, 0);                           /* the next frame */
		add17(s, 5);
	}
	if (o8(s, 0x12)) {
		so8(s, 0x12, o8(s, 0x12) - 1);
		if (!o8(s, 0x12)) goto gone;
	}
	small_move(s);
	if (!o8(s, 0x00)) goto freed;
#if FF3_SNES_VIDEO
	small_draw(s);
#else
	cps_small(s);                                  /* (the CPS-2 build: from the script's set and frame) */
#endif
	return;
gone:
	so8(s, 0x00, 0);
freed:
	free_vram(s);
}

/* $C0:C869 (entry) / $C0:C9B3 (each frame): every slot's frame, then yield */
uint32_t small_task(uint32_t resume)
{
	if (resume == 0xc0c869) {
		for (unsigned s = 0x0b00; s != 0x0c80; s += 0x30) so8(s, 0x00, 0);
		for (unsigned s = 0x0b00; s != 0x0c80; s += 0x30) so8(s, 0x02, 0);
		for (unsigned s = 0x0b00; s != 0x0c80; s += 0x30) so8(s, 0x01, 0);
	} else if (resume != 0xc0c9b3) {
		not_ported(resume);
	}
	for (unsigned s = 0x0b00; s != 0x0c80; s += 0x30) small_step(s);
	return 0xc0c9b3;
}
