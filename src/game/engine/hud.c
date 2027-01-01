/* The HUD ($C0:343D, once a frame from the main loop after the tasks): when the BG3 queue is free ($1E4A, $1E53
 * and $0FC0 all 0) it claims it ($1E4A = $1300) and lets each HUD element append the tiles that changed: the
 * stage clock, then for each player slot present ($0500, $0600): the enemy bar ($386F), lives ($3820), health
 * ($3774), the super meter ($3CE8), the score ($3625), the name ($356F). Entries are as the main loop sends them
 * to VRAM: width, height, the BG3 VRAM word address, then width x height tile words (row by row); a 0 word ends
 * the queue, no entry frees it again. A player's elements sit at its HUD base +84 (+ an offset each); the
 * "last drawn" values are kept in the slot (+8C health, +8D lives, +8E name, +8F super, +91 score changed). */
#include "p3.h"
#include "hud.h"
#include "mem.h"
#include "obj.h"

static inline int lt16(unsigned a, unsigned v) { return ((a - v) & 0x8000) != 0; }   /* CMP #v; BMI */

/* an entry's head (width, height, VRAM): the next free word after it */
static unsigned head(unsigned y, unsigned w, unsigned h, unsigned vram)
{
	w16(y, w);
	w16(y + 2, h);
	w16(y + 4, vram & 0xFFFF);
	return y + 6;
}

/* $C0:34DE: the stage clock ($0405, two big digits at $5C8E) when $0404 says it changed (0); capped at 99 */
static unsigned clock(unsigned y)
{
	if (r8(0x0404)) return y;
	w8(0x0404, r8(0x0404) + 1);
	if (!((r8(0x0405) - 0x64) & 0x80)) w8(0x0405, 0x63);
	y = head(y, 4, 2, 0x5c8e);
	unsigned t = r8(0x0405);
	unsigned a = (cart8(0xc03eeb + t / 10) & 0xff) | 0x2400;   /* (the SNES's divider $4204) */
	unsigned b = (cart8(0xc03eeb + t % 10) & 0xff) | 0x2400;
	w16(y, a); w16(y + 2, a + 1); w16(y + 8, a + 0x10); w16(y + 10, a + 0x11);
	w16(y + 4, b); w16(y + 6, b + 1); w16(y + 12, b + 0x10); w16(y + 14, b + 0x11);
	return y + 16;
}

/* the 2 x 2 portrait of a character (k = its number - 1) at y: from $C03EF9 (palette 5); k < 4 (the players)
 * mirrored (palette 5 + flip) */
static unsigned portrait(unsigned y, unsigned k)
{
	unsigned x = (k * 2) & 0xFFFF;
	unsigned t = cart16(0xc03ef9 + x) & 0x01ff;
	if (lt16(x, 0x0008)) {
		t |= 0x7400;
		w16(y + 2, t); w16(y, t + 1); w16(y + 6, t + 0x10); w16(y + 4, t + 0x11);
	} else {
		t |= 0x3400;
		w16(y, t); w16(y + 2, t + 1); w16(y + 4, t + 0x10); w16(y + 6, t + 0x11);
	}
	return y + 8;
}

/* $C0:356F: the player's name (4 tiles from $C03EF5, palette 1 when +00 bit 2, else 0) and portrait, when the
 * character (+01) changed; only into an empty queue */
static unsigned name(unsigned o, unsigned y)
{
	if (y != 0x1300) return y;
	if (o8(o, 0x01) == o8(o, 0x8e)) return y;
	so8(o, 0x8e, o8(o, 0x01));
	y = head(y, 4, 1, o16(o, 0x84));
	unsigned t = (cart8(0xc03ef5 + ((o16(o, 0x01) - 1) & 0x3f)) & 0xff) | (o16(o, 0x00) & 0x0004 ? 0x2400 : 0x2000);
	w16(y, t); w16(y + 2, t + 1); w16(y + 4, t + 2); w16(y + 6, t + 3);
	y = head(y + 8, 2, 2, o16(o, 0x84) + 0x20);
	t = (cart16(0xc03ef9 + ((((o16(o, 0x01) & 0x3f) - 1) * 2) & 0xFFFF)) & 0x01ff) | 0x3400;   /* never mirrored */
	w16(y, t); w16(y + 2, t + 1); w16(y + 4, t + 0x10); w16(y + 6, t + 0x11);
	return y + 8;
}

/* (arcade) the player's name and portrait now, into an empty queue: the pass sends name() only when nothing before
 * it was queued, which a CPU partner's fight can keep from happening for long; after a drop-in in a new character
 * (arcade.c) the box kept the old name. Never called on the SNES's path (the harness). */
void hud_name_now(unsigned o)
{
	if (r16(0x1e4a) | r16(0x1e53) | r16(0x0fc0)) return;
	if (o8(o, 0x01) == o8(o, 0x8e)) return;
	w16(0x1e4a, 0x1300);
	w8(0x1e4c, 0);
	unsigned y = name(o, 0x1300);
	if (y == 0x1300) w16(0x1e4a, 0);
	else w16(y, 0);
}

/* $C0:3625: the score (+1A, +18: 8 BCD digits, tiles from $C02AD5) when +91 says it changed */
static unsigned score(unsigned o, unsigned y)
{
	if (!o8(o, 0x91)) return y;
	so8(o, 0x91, 0);
	y = head(y, 8, 1, o16(o, 0x84) + 4);
	unsigned v = (uint32_t)o16(o, 0x1a) << 16 | o16(o, 0x18);
	const uint8_t *d = cart_ptr(0xc02ad5);             /* (the speed pass 7: the digits' tiles by one decode) */
	for (int i = 0; i < 8; i++)
		w16(y + 2 * i, d[v >> (28 - 4 * i) & 15] | 0x2000);
	return y + 16;
}

/* $C0:3774: the health bar (9 tiles, palette 2, from $C042AE + 9 x min(+58, $47)) when +58 changed */
static unsigned health(unsigned o, unsigned y)
{
	if (o8(o, 0x58) == o8(o, 0x8c)) return y;
	so8(o, 0x8c, o8(o, 0x58));
	y = head(y, 9, 1, o16(o, 0x84) + 0x22);
	unsigned h = o16(o, 0x58);
	if (!lt16(h, 0x0047)) h = 0x0047;
	w16(0x1e86, h);
	unsigned x = (h * 9) & 0xFFFF;
	const uint8_t *c = cart_run(0xc042ae + x, 9);      /* (one decode: the speed pass 7) */
	if (c) for (unsigned i = 0; i < 9; i++) w16(y + 2 * i, 0x2800 | c[i]);
	else for (unsigned i = 0; i < 9; i++) w16(y + 2 * i, 0x2800 | cart8(0xc042ae + x + i));
	return y + 18;
}

/* $C0:3820: the lives (a "x" and one digit, at most 9) when +15 changed; only into an empty queue */
static unsigned lives(unsigned o, unsigned y)
{
	if (y != 0x1300) return y;
	if (o8(o, 0x15) == o8(o, 0x8d)) return y;
	so8(o, 0x8d, o8(o, 0x15));
	y = head(y, 2, 1, o16(o, 0x84) + 0x60);
	w16(y, 0x205c);
	unsigned n = o16(o, 0x15) & 0x007f;
	if (!lt16(n, 0x0009)) n = 0x0009;
	w16(y + 2, n + 0x2030);
	return y + 4;
}

/* the enemy bar's three parts cleared ($3C56: bar, portrait, name) */
static unsigned bar_clear(unsigned o, unsigned y)
{
	y = head(y, 9, 1, o16(o, 0x84) + 0x42);
	for (unsigned i = 0; i < 9; i++) w16(y + 2 * i, 0);
	y = head(y + 18, 2, 2, o16(o, 0x84) + 0x2b);
	for (unsigned i = 0; i < 4; i++) w16(y + 2 * i, 0);
	y = head(y + 8, 11, 1, o16(o, 0x84) + 0x62);
	for (unsigned i = 0; i < 11; i++) w16(y + 2 * i, 0);
	return y + 22;
}

/* $C0:386F: the enemy bar from the player's HUD ring (+86 base, 16 entries of 8 bytes: a timer, the enemy's
 * character, its health, its extra bars; +88 written by $AD0F, +89 read here). A new entry is taken when the
 * current one differs in character or its timer is under $74; it draws the bar (a colour per extra bar), the
 * portrait and the name. With no new entry the current one counts down: at 0 the bar goes, and a dead enemy's
 * portrait blinks. */
static unsigned enemy_bar(unsigned o, unsigned y)
{
	unsigned r = o8(o, 0x89), x;
	if (r == o8(o, 0x88)) goto idle;
	x = (r * 8 + o16(o, 0x86)) & 0xFFFF;
	w16(0x0000, y);
	{
		unsigned n = (((r + 1) & 0x0f) * 8 + (o16(o, 0x86) & 0xff)) & 0xff;   /* (8-bit add, X's page) */
		unsigned q = (x & 0xff00) | n;
		if (r8(q + 1) != r8(x + 1) && ((r8(x) - 0x74) & 0x80) == 0) {
			w8(x, r8(x) - 1);
			return y;
		}
	}
	w8(x, 0);                                       /* $38B0: the next entry */
	r = (r + 1) & 0x0f;
	so8(o, 0x89, r);
	x = (r * 8 + o16(o, 0x86)) & 0xFFFF;
	if (!r16(x + 4)) {
		y = head(y, 9, 1, o16(o, 0x84) + 0x42);
		for (unsigned i = 0; i < 9; i++) w16(y + 2 * i, 0);
		y += 18;
	} else {
		y = head(y, 9, 1, o16(o, 0x84) + 0x42);
		w16(0x0000, 0);
		w16(0x0002, 0x0068);
		unsigned e = r16(x + 4);                    /* the bar's tile set by the extra bars */
		if (!lt16(e, 0x0018)) {
			unsigned s;
			if (!lt16(e, 0x0048)) s = 0x0c;
			else if (lt16(e, 0x0021)) s = 2;
			else if (lt16(e, 0x0029)) s = 4;
			else if (lt16(e, 0x0031)) s = 6;
			else if (lt16(e, 0x0039)) s = 8;
			else if (lt16(e, 0x0041)) s = 0x0a;
			else s = 0x0c;
			w16(0x0000, s);
		}
		w16(0x0000, cart16(0xc042a0 + r16(0x0000)));
		unsigned h = r16(x + 2);                    /* the health: over $47 a full bar in the next colour */
		if (!lt16(h, 0x0047)) {
			w16(0x0002, 0x0078);
			h = (h - 0x0047) & 0xFFFF;
			if (!lt16(h, 0x0047)) {
				w16(0x0002, 0x006c);
				h = (h - 0x0047) & 0xFFFF;
				if (!lt16(h, 0x0047)) w16(0x0002, 0x0060);
			}
			h = 0x0047;
		}
		w16(0x1e86, h);
		unsigned t = (h * 9 + r16(0x0000)) & 0xFFFF, c = r8(0x0002);
		const uint8_t *b = cart_run(0xc042a8 + t - 8, 9);   /* (one decode: the speed pass 7) */
		if (b) for (unsigned i = 0; i < 9; i++) w16(y + 2 * i, c << 8 | b[8 - i]);
		else for (unsigned i = 0; i < 9; i++) w16(y + 2 * i, c << 8 | cart8(0xc042a8 + t - i));
		y += 18;
	}
	y = head(y, 2, 2, o16(o, 0x84) + 0x2b);          /* $3A1A: the portrait and the name */
	unsigned k = ((r16(x + 1) & 0x3f) - 1) & 0xFFFF;
	y = portrait(y, k);
	y = head(y, 11, 1, o16(o, 0x84) + 0x62);
	unsigned i;
	if (!lt16(k, 0x001f) && lt16(k, 0x0022)) {      /* the bosses' names by their +06 */
		unsigned m = r8(x + 6);
		w16(0x1e86, m * 10);
		i = m * 11 + 0x01e4;
	} else {
		w16(0x1e86, (k * 10) & 0xFFFF);
		i = k * 11;
	}
	i &= 0xFFFF;
	const uint8_t *c = cart_run(0xc03f51 + i, 11);
	if (c) for (unsigned j = 0; j < 11; j++) w16(y + 2 * j, c[j] | 0x2000);
	else for (unsigned j = 0; j < 11; j++) w16(y + 2 * j, (cart8(0xc03f51 + i + j) & 0xff) | 0x2000);
	return y + 22;

idle:                                               /* $3B79 */
	x = (r * 8 + o16(o, 0x86)) & 0xFFFF;
	if (!r8(x)) return y;
	w8(x, r8(x) - 1);
	if (!r8(x)) return bar_clear(o, y);
	if (r8(x + 2) | r8(x + 3)) return y;
	if (!(r8(x) & 0x01)) return y;
	y = head(y, 2, 2, o16(o, 0x84) + 0x2b);
	if (r8(x) & 0x02) return portrait(y, ((r16(x + 1) & 0x3f) - 1) & 0xFFFF);
	w16(y, 0x241f); w16(y + 6, 0x241f);             /* the blank half of the blink */
	w16(y + 2, 0xa41f); w16(y + 4, 0xa41f);
	return y + 8;
}

/* $C0:3CE8: the super meter (5 tiles at +2C2, palette 3, from $C04B1E + 9 x +16) when it changed; full (+16 >=
 * $28) it counts on in +16 to $3AC and flashes (tiles from $C03E27 / $C03E45), then empties */
static unsigned super(unsigned o, unsigned y)
{
	unsigned a = o16(o, 0x16);
	if (lt16(a, 0x0028)) {
		if ((a & 0xff) == o8(o, 0x8f)) return y;
		so8(o, 0x8f, a);
	} else {
		a = (a + 1) & 0xFFFF;
		if (!lt16(a, 0x03ad)) {
			so16(o, 0x16, 0);
			so16(o, 0x8f, a);                       /* (a 16-bit store: +8F and +90) */
		} else {
			so16(o, 0x16, a);
			unsigned n = (a - 0x0029) & 0xFFFF;
			w16(0x0000, n);
			if (!(n & 0x0003)) return y;
			y = head(y, 5, 1, o16(o, 0x84) + 0x02c2);
			unsigned x;
			uint32_t t;
			if (lt16(n, 0x0020)) {
				unsigned s = n & 0x0018;
				w16(0x0000, s);
				x = s + (s >> 2);
				t = 0xc03e27;
			} else {
				w16(0x0000, n >> 1);
				unsigned m = ((n >> 1) * 5) & 0x0003;
				w16(0x1e86, m * 2);
				x = m * 10;
				t = 0xc03e45;
			}
			const uint8_t *c = cart_run(t + x, 10);
			if (c) for (unsigned i = 0; i < 5; i++) w16(y + 2 * i, p16(c + 2 * i));
			else for (unsigned i = 0; i < 5; i++) w16(y + 2 * i, cart16(t + x + 2 * i));
			return y + 10;
		}
	}
	y = head(y, 5, 1, o16(o, 0x84) + 0x02c2);       /* $3DB4 */
	unsigned m = o16(o, 0x16) & 0x003f;
	w16(0x1e86, m);
	unsigned x = m * 9;
	const uint8_t *c = cart_run(0xc04b1e + x, 5);
	if (c) for (unsigned i = 0; i < 5; i++) w16(y + 2 * i, 0x2c00 | c[i]);
	else for (unsigned i = 0; i < 5; i++) w16(y + 2 * i, 0x2c00 | cart8(0xc04b1e + x + i));
	return y + 10;
}

#if ARCADE_3P
/* (arcade) P3's elements, as a player's: into its own map (its +84 lies past BG3's: main.c), on its own turn */
static void hud_p3(void)
{
	unsigned y = 0x1300, o = P3;
	w16(0x1e4a, 0x1300);
	w8(0x1e4c, 0);
	if (r8(o) & 0x01) {
		y = enemy_bar(o, y);
		y = lives(o, y);
		y = health(o, y);
		y = super(o, y);
		y = score(o, y);
		y = name(o, y);
	}
	if (!lt16(y, 0x13f0)) { w16(0x1e4a, 0); w16(0x1e53, 0); return; }
	if (y == 0x1300) w16(0x1e4a, 0);
	else w16(y, 0);
}
#endif

void hud_update(void)
{
	if (r16(0x1e4a) | r16(0x1e53) | r16(0x0fc0)) return;
#if ARCADE_3P
	if (p3_game()) {
		w8(P3_HUDT, r8(P3_HUDT) ^ 1);
		if (r8(P3_HUDT)) { hud_p3(); return; }
	}
#endif
	unsigned y = 0x1300;
	w16(0x1e4a, 0x1300);
	w8(0x1e4c, 0);
	const uint8_t *ht = cart_ptr(0xc034aa);            /* (the elements $C0:34AA, 4 bytes each: one decode) */
	for (unsigned i = 0; i < 13; i++) {
		unsigned o = p16(ht + 4 * i);
		if (o && !(r8(o) & 0x01)) continue;
		switch (p16(ht + 4 * i + 2)) {
		case 0x34de: y = clock(y); break;
		case 0x386f: y = enemy_bar(o, y); break;
		case 0x3820: y = lives(o, y); break;
		case 0x3774: y = health(o, y); break;
		case 0x3ce8: y = super(o, y); break;
		case 0x3625: y = score(o, y); break;
		case 0x356f: y = name(o, y); break;
		}
		if (!lt16(y, 0x13f0)) {                     /* $348E: too much: nothing sent this frame */
			w16(0x1e4a, 0);
			w16(0x1e53, 0);
			return;
		}
	}
	if (y == 0x1300) w16(0x1e4a, 0);
	else w16(y, 0);
}
