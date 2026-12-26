/* The per-frame object step (FF3 $C0:9D81 and the routines it calls): movement, collision, the sprite pieces into
 * the display list. Read from the 65816 code (captures/re/c0_b1.txt), matched call by call against Mesen2
 * recordings (tools/harness/ff3_check.c). */
#include "step.h"
#include "obj.h"
#include "collide.h"

/* N flag of a 16-bit compare (CMP: A - m), as the 65816 code branches on it (BMI / BPL) */
static inline int cmp_minus(unsigned a, unsigned m) { return ((a - m) & 0x8000) != 0; }

/* $C0:A019: an object's sprite pieces (the frame's piece list at +F6: tile, attributes / size, y offset, x
 * offset; $FF ends) into display-list entries of 5 bytes at x (bank $7E): x, y - 1, tile, attributes, size and
 * x bit 8. In: $0000 the flip bits (bit 7 x, bit 6 y), $0002 / $0004 the object's screen x / y, $0006 the
 * attribute bits to EOR, $0008 the tile base. Pieces off screen are left out. Out: $0001 the number of entries;
 * returns the next entry. */
unsigned step_pieces(unsigned o, unsigned x)
{
	uint32_t list = o24(o, 0xf6);
	if ((list >> 16 & 0xFF) == 0x7e || ((list & 0x400000) == 0 && (list & 0xFFFF) < 0x2000)) not_ported(0xc0a025);
	const uint8_t *p = cart_ptr(list);   /* the piece lists are cart data (the frame records) */
	unsigned flip = r8(0x0000), sx0 = r16(0x0002), sy0 = r16(0x0004), attr = r8(0x0006), tile = r8(0x0008);
	unsigned n = 0, size = 0x10000;
	for (;;) {
		unsigned b = p[0];
		if (b == 0xff) break;
		w8(x + 2, b + tile);
		unsigned at = p[1];
		w8(x + 3, (at & 0xc0) ^ attr);
		size = (at & 0x02) ? 0x20 : 0x10;                /* a 32x32 piece */
		w8(x + 4, at & 0x02);
		unsigned sy;
		if (!(flip & 0x40)) {
			sy = (sy0 - p16(p + 2)) & 0xFFFF;
			if (cmp_minus(sy, 0xfff0) || !cmp_minus(sy, 0x00e0)) { p += 6; continue; }
		} else {
			sy = (sy0 - size + p16(p + 2)) & 0xFFFF;
			if (cmp_minus(sy, 0xfff0)) { p += 6; continue; }
		}
		w8(x + 1, sy - 1);
		unsigned sx;
		if (!(flip & 0x80)) sx = (sx0 + p16(p + 4)) & 0xFFFF;
		else sx = (sx0 - p16(p + 4) - size) & 0xFFFF;
		p += 6;
		if (!cmp_minus(sx, 0x0100) || cmp_minus(sx, 0xffe0)) continue;
		w8(x, sx);
		w8(x + 4, ((sx >> 8) & 1) | r8(x + 4));
		x += 5;
		n++;
	}
	/* the 65816 code's scratch as it leaves it: $0001 the count, $000A the last piece's size */
	w8(0x0001, n);
	if (size != 0x10000) w16(0x000a, size);
	return x;
}

void step_pieces_call(Regs *r)
{
	r->x = (uint16_t)step_pieces(r->d, r->x);
	r->dbr = 0;
}

/* the sprite half of $C0:9D81 ($9DF3-$9E8B, and $9F7E-$A016 for a held object): the screen position, the flip
 * and attribute bits ($0000, $0006), the pieces into the object's display-list block (+CC) and the block into
 * the depth-sorted list ($0320 / $0322). Returns the flip bits. (The 68000 build: obj_sprite is main.c's, in 68000
 * with cps_object's draw; this C is its reference, obj_sprite_c, checked against it by SPRITE_TEST builds.) */
unsigned OBJ_SPRITE_C(unsigned o)
{
	obj_screen_pos(o);
	unsigned f = (o8(o, O_FLAGS) ^ o8(o, O_HEIGHT)) & 0xc0;
	w8(0x0000, f);
	w8(0x0006, 0);
	if (f & 0x40) {
		w8(0x0006, 0x80);
		w16(0x0004, r16(0x0004) - 0x0080);
	}
	if (r8(0x0000) & 0x80) w8(0x0006, r8(0x0006) | 0x40);
	unsigned a = (o8(o, 0x0e) << 3) & 0xFF;
	a = ((a | o8(o, 0x0d)) << 1) & 0xFF;
	w8(0x0006, a | o8(o, 0x23) | r8(0x0006));
#if !FF3_SNES_VIDEO
	cps_object(o, f);
	return f;
#else
	unsigned x = o16(o, 0xcc);
	so8(o, 0xf6, o8(o, 0xc9));
	so8(o, 0xf7, o8(o, 0xca));
	so8(o, 0xf8, o8(o, 0xcb));
	w8(0x0008, o8(o, 0x22));
	w8(0x0009, 0);
	step_pieces(o, x);
	if (r8(0x0001)) {
		unsigned y = r16(0x0320);
		x = r16(0x0322 + y);
		w8(x, r8(0x0001));
		w8(x + 1, (((o8(o, 0x20) | o8(o, 0x21)) ? 2 : 0) | o8(o, O_FLAGS)) & 0x02);
		w8(x + 5, o8(o, 0xcc));
		w16(x + 6, o16(o, 0xcd));
		w16(x + 3, o16(o, O_Y));
		y += 2;
		w16(0x0322 + y, x + 8);
		w16(0x0320, y);
	}
	return f;
#endif
}

/* $C0:9D81: an object's step, once a frame from its animation script task: unless it is frozen (+05 bit 5, the
 * stage's pause mask $041F against +04, a hit stop +68): the probes, bounds and move check with the move from
 * +3A / +3C, the height step, the move, the ground; then its sprite: screen position, flip and attribute bits,
 * the pieces into its display-list block (+CC), and the block into the depth-sorted list ($0320 / $0322:
 * count, flags, depth y, block bank / address). */
void obj_step(unsigned o)
{
	if (!(o8(o, O_HEIGHT) & 0x20) && !(r8(0x041f) & o8(o, 0x04)) && !o8(o, 0x68)) {
		so8(o, 0x0a, 0);
		so16(o, 0x48, 0x0080);
		w16(0x0010, o16(o, O_BOX_X));
		w16(0x0012, o16(o, O_BOX_W));
		int moves = 1;
		if (!(o8(o, 0xb2) & 0x01) && !r8(0x0424) && (o8(o, O_FLAGS) & 0x08)) moves = 0;
		if (moves && !(o8(o, O_STATE07) & 0x80)) {
			obj_probe(o);
			obj_bounds(o);
			if (o8(o, 0x04) & 0x3c) so8(o, 0x0a, o8(o, 0x0a) & 0xfc);
			w8(0x0014, 0);
			w8(0x0015, 0);
			if (r16(0x0010) | r16(0x0012)) {
				obj_move_check(o);
				obj_edge(o);
			}
		}
		obj_height(o);
		obj_apply_move(o);
		obj_ground(o);
	}
	unsigned f = obj_sprite(o);
	if (!(o8(o, 0xf9) | o8(o, 0xfa) | o8(o, 0xfb))) return;
	/* $9E97: a second sprite (piece list +F9, block +FC), offset by +6A / +6C - +6E, flipped by +08 bits 6-7,
	 * palette +72, tile base +22 + +70 */
	w16(0x0004, r16(0x0004) + o16(o, 0x6c) - o16(o, 0x6e));
	w8(0x0006, r8(0x0006) & ~0xc0u);
	if ((r8(0x0000) ^ o8(o, 0x08)) & 0x80) w8(0x0006, r8(0x0006) | 0x40);
	if (r8(0x0000) & 0x80) w16(0x0002, r16(0x0002) - o16(o, 0x6a));
	else w16(0x0002, r16(0x0002) + o16(o, 0x6a));
	f = r8(0x0000) ^ o8(o, 0x08);
	w8(0x0000, f);
	if (f & 0x40) w8(0x0006, r8(0x0006) | 0x80);
	if (o8(o, 0x08) & 0x40) w16(0x0004, r16(0x0004) + 0x0080);
	w8(0x0006, (r8(0x0006) & 0xf1) | ((o8(o, 0x72) << 1) & 0xFF));
#if !FF3_SNES_VIDEO
	cps_object2(o, f & 0xc0);   /* the CPS-2 build: set and frame in +F9 / +FA (op $09) */
#else
	unsigned x;
	w16(0x0008, o16(o, 0x22) + o16(o, 0x70));
	x = o16(o, 0xfc);
	so8(o, 0xf6, o8(o, 0xf9));
	so8(o, 0xf7, o8(o, 0xfa));
	so8(o, 0xf8, o8(o, 0xfb));
	step_pieces(o, x);
	if (r8(0x0001)) {
		unsigned y = r16(0x0320);
		x = r16(0x0322 + y);
		w8(x, r8(0x0001));
		w8(x + 1, (((o8(o, 0x20) | o8(o, 0x21)) ? 2 : 0) | o8(o, O_FLAGS) | o8(o, 0x08)) & 0x02);
		w8(x + 5, o8(o, 0xfc));
		w16(x + 6, o16(o, 0xfd));
		w16(x + 3, o16(o, O_Y) + o16(o, 0x6c));
		y += 2;
		w16(0x0322 + y, x + 8);
		w16(0x0320, y);
	}
#endif
}
