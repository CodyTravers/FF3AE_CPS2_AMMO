/* The stage load (FF3 $C0:1687) with the load scripts ($C0:E0FA) and the decompressor ($C0:E81D): the work RAM a
 * stage starts with. Read from the 65816 code (captures/re/load.txt, ldscr.txt, svc.txt), checked as one call
 * against the stage-start recording (captures/start2) by tools/harness/ff3_check.c. The SNES video side (VRAM,
 * CGRAM DMA, PPU registers, the OAM buffer) is left to the platform except where it lives in work RAM; the sound
 * commands go to the platform (snd_command). */
#include "stage.h"
#include "p3.h"
#include "obj.h"
#include "spawn.h"

static inline int cmp_minus8(unsigned a, unsigned m) { return ((a - m) & 0x80) != 0; }

/* a byte / word through a data bank: work RAM, or (bank $00 above $2000) the SNES's registers, dropped */
static void wb8(unsigned bank, unsigned a, unsigned v)
{
	if ((bank == 0x7e || ((bank & 0x40) == 0 && a < 0x2000)) && (a & 0xFFFF) < RAM_SIZE) w8(a, v);   /* the 68000's
	                                   work RAM ends below $8000: the BG maps above it are video data, the platform's */
	else if (bank == 0x7f && RAM_SIZE > 0x10000u) w8(0x10000u | (a & 0xFFFF), v);   /* video data: host check only */
}
static void wb16(unsigned bank, unsigned a, unsigned v) { wb8(bank, a, v); wb8(bank, a + 1, v >> 8); }
static unsigned rb8(unsigned bank, unsigned a) { return long8((uint32_t)bank << 16 | (a & 0xFFFF)); }

/* $C0:E81D: unpack the block at [$1E04] to [$1E07] (FF3's LZSS: a word header (groups of 8 flags, the rest), flag
 * bits 1 a literal byte, 0 a back reference (12-bit distance + 1, length 2-16 or byte + $11) copied by the MVN
 * the routine writes at $1E12). The scratch ($1E04 + $06-$11) is left as the 65816 code leaves it. */
void unpack(void)
{
	const unsigned D = 0x1e04;
	uint32_t src = r24(D);
	unsigned y = 1;
	unsigned hdr = long16(src + y);
	y += 2;
	w16(D + 0x0a, hdr & 7);
	w16(D + 0x06, hdr >> 3);
	unsigned bank = r8(D + 5);
	w8(D + 0x0e, 0x54);                     /* MVN bank, bank; RTL */
	w8(D + 0x0f, bank);
	w8(D + 0x10, bank);
	w8(D + 0x11, 0x6b);
	unsigned x = r16(D + 3);
	if (!r8(D + 6)) goto step;
group:
	w8(D + 0x0d, 8);
flags:
	w8(D + 0x0c, long8(src + y));
	y++;
bit:
	{
		unsigned f = r8(D + 0x0c);
		w8(D + 0x0c, f >> 1);
		if (f & 1) {                        /* a literal */
			wb8(bank, x, long8(src + y));
			y++;
			x = (x + 1) & 0xFFFF;
		} else {                            /* a back reference */
			unsigned v = long16(src + y);
			y++;
			w16(D + 0x08, (x - ((v & 0x0fff) + 1)) & 0xFFFF);
			unsigned n = long16(src + y) & 0x00f0;
			y++;
			if (!n) { n = (long8(src + y) + 0x11) & 0xFFFF; y++; }
			else n = (n >> 4) + 1;
			unsigned from = r16(D + 0x08);
			for (unsigned i = 0; i <= n; i++)
				wb8(bank, (x + i) & 0xFFFF, rb8(bank, (from + i) & 0xFFFF));
			x = (x + n + 1) & 0xFFFF;
		}
	}
step:
	w8(D + 0x0d, r8(D + 0x0d) - 1);
	if (r8(D + 0x0d)) goto bit;
	w8(D + 0x06, r8(D + 0x06) - 1);
	if (r8(D + 0x06)) goto group;
	w8(D + 0x07, r8(D + 0x07) - 1);
	if (!(r8(D + 0x07) & 0x80)) goto group;
	if (r8(D + 0x0a)) {
		w8(D + 0x0d, r8(D + 0x0a));
		w8(D + 0x06, r8(D + 0x06) + 1);
		w8(D + 0x0a, 0);
		goto flags;
	}
}

/* $C0:E0FA: a load script at [$1E00]: B bytes, W words, L longs poked (work RAM; registers dropped), R clear VRAM,
 * C a palette (to CGRAM, and to a work RAM buffer), M unpack, D DMA to VRAM, E end */
void load_script(void)
{
	uint32_t s = r24(0x1e00);
	unsigned y = 0;
	for (;;) {
		unsigned op = long8(s + y);
		y++;
		switch (op) {
		case 'B':
			for (unsigned a; (a = long16(s + y)); ) { y += 2; wb8(0, a, long8(s + y)); y++; }
			y += 2;
			break;
		case 'W':
			for (unsigned a; (a = long16(s + y)); ) { y += 2; wb16(0, a, long16(s + y)); y += 2; }
			y += 2;
			break;
		case 'L':
			for (unsigned a; (a = long16(s + y)); ) {
				y += 2; wb16(0, a, long16(s + y)); y += 2; wb8(0, a + 2, long8(s + y)); y++;
			}
			y += 2;
			break;
		case 'R':
			break;                          /* VRAM cleared (the platform) */
		case 'C': {                         /* a palette: CGRAM (the platform), and the work RAM copy */
			w8(0x1e04, long8(s + y)); w8(0x1e05, long8(s + y + 1)); w8(0x1e06, long8(s + y + 2));
			y += 3;
			w8(0x1e08, long8(s + y)); w8(0x1e09, long8(s + y + 1));
			y += 2;
			w8(0x1e0a, long8(s + y));
			y++;
			w16(0x1e0c, long16(s + y));
			y += 2;
			unsigned bank = long8(s + y);
			y++;
			uint32_t from = r24(0x1e04);
			unsigned to = (r8(0x1e0a) * 2 + r16(0x1e0c)) & 0xFFFF;
			for (unsigned i = 0; ; i += 2) {
				wb16(bank, to, long16(from + i));
				to = (to + 2) & 0xFFFF;
				if (!(((i + 2) - r16(0x1e08)) & 0x8000)) break;
			}
			break;
		}
		case 'M':
			for (unsigned i = 0; i < 6; i++) w8(0x1e04 + i, long8(s + y + i));
			y += 6;
			unpack();
			break;
		case 'D':
			y += 7;                          /* to VRAM (the platform) */
			break;
		case 'E':
			return;
		default:
			not_ported(0xc0e153);            /* the 65816 code hangs on a bad op */
		}
	}
}

/* $C0:E2B6: the PPU's shadows reset */
static void ppu_shadows_reset(void)
{
	static const uint16_t words[] = { 0x1e40, 0x1e42, 0x1e44, 0x1e46, 0x1e48, 0x1e4a, 0x1e4d, 0x1e50, 0x1e53,
		0x1e56, 0x1e5a, 0x1e5c, 0x1e5e, 0x1e60, 0x1e62, 0x1e64, 0x1e24, 0x1e26, 0x1e28, 0x1e2a, 0x1e2c, 0x1e2e,
		0x1e30, 0x1e32 };
	static const uint16_t bytes[] = { 0x1e4c, 0x1e4f, 0x1e52, 0x1e55, 0x1e58, 0x1e59, 0x1e66, 0x1e68, 0x1e69,
		0x1e23, 0x1e88 };
	for (unsigned i = 0; i < sizeof words / sizeof words[0]; i++) w16(words[i], 0);
	for (unsigned i = 0; i < sizeof bytes / sizeof bytes[0]; i++) w8(bytes[i], 0);
	w8(0x1e67, 3);
	w8(0x1e72, 1);
	w8(0x1e73, 1);
}

/* $C0:218C: the OAM buffer from entry $00FE on: off screen ($E001 / 0); $00FE = 0 */
static void oam_rest(void)
{
	for (unsigned x = r16(0x00fe); x < 0x0200; x += 4) { w16(0x0100 + x, 0xe001); w16(0x0102 + x, 0); }
	w16(0x00fe, 0);
}

/* $C0:215C: the OAM buffer cleared ($0100-$02FF, the high bits $0300-$031F); $21AD DMAs it (the platform) */
static void oam_clear(void)
{
	for (unsigned x = 0; x < 0x0200; x += 4) { w16(0x0100 + x, 0xe000); w16(0x0102 + x, 0); }
	for (unsigned x = 0; x < 0x0020; x += 2) w16(0x0300 + x, 0);
	w16(0x00fe, 0);
	oam_rest();
}

/* $C0:15AA: the BG scroll shadows from the camera ($1E24 / $1E26 BG1, $1E28 / $1E2A BG2) and the screen shake
 * ($0420: count in bits 0-5, size in bits 6-7) */
void bg_scroll(void)
{
	w16(0x1e24, r16(0x0d84) + r16(0x040c));
	w16(0x1e28, r16(0x0d9c) + r16(0x0410));
	w16(0x1e00, 0);
	unsigned a = ((r8(0x0420) & 0x3f) - 1) & 0xff;
	if (!(a & 0x80)) {
		w8(0x1e00, a);
		w8(0x0420, (r8(0x0420) & 0xc0) | r8(0x1e00));
		unsigned v = (r16(0x0420) & 0x00c0) >> 2;
		w16(0x1e00, (r8(0x1e00) & 0x02) ? (0x10000u - v) & 0xFFFF : v);
	}
	w16(0x1e26, r16(0x0d86) + r16(0x040e) + r16(0x1e00));
	w16(0x1e2a, r16(0x0d9e) + r16(0x0412) + r16(0x1e00));
}

/* the sound commands ($C0:E09C: A the command, Y the argument) go to the platform */
void snd_command(unsigned cmd, unsigned arg);

/* $C0:1BE5: the area's header ([$0000]): its song, the screen's settings, the cameras' modes, limits and start,
 * the BG offsets, the players' start, the stage's flags, the BG animation table, the screen effects */
static void area_header(void)
{
	uint32_t h = r24(0x0000);
	unsigned y = 0;
	unsigned song = long8(h + y);
	if (r8(0x1f0a) & 0x10) {
		if (!song) { w8(0x1f0d, song); snd_command(4, 0); }
		else if (song != r8(0x1f0d)) { w8(0x1f0d, song); snd_command(2, song); }
	} else {
		if (!song) { w8(0x1f0d, song); snd_command(4, 0); }
		else if (song != r8(0x1f0d)) { w8(0x1f0d, song); snd_command(1, song); }
	}
	y++;
	w8(0x0405, long8(h + y)); y++;
	w8(0x0404, 0);
	static const uint16_t b1[] = { 0x044f, 0x1e6c, 0x1e6d, 0x041c, 0x0d83, 0x0d9b, 0x0d80, 0x0d81, 0x0d82, 0x0d98,
		0x0d99, 0x0d9a };
	for (unsigned i = 0; i < sizeof b1 / sizeof b1[0]; i++) { w8(b1[i], long8(h + y)); y++; }
	static const uint16_t w1[] = { 0x0d88, 0x0d8a, 0x0d8c, 0x0d8e, 0x0d84 };
	for (unsigned i = 0; i < sizeof w1 / sizeof w1[0]; i++) { w16(w1[i], long16(h + y)); y += 2; }
	w16(0x0d86, long16(h + y)); w16(0x0d90, long16(h + y)); y += 2;
	static const uint16_t w2[] = { 0x040c, 0x040e, 0x0da0, 0x0da2, 0x0da4, 0x0da6, 0x0d9c };
	for (unsigned i = 0; i < sizeof w2 / sizeof w2[0]; i++) { w16(w2[i], long16(h + y)); y += 2; }
	w16(0x0d9e, long16(h + y)); w16(0x0da8, long16(h + y)); y += 2;
	static const uint16_t w3[] = { 0x0410, 0x0412, 0x0534, 0x0536, 0x0538, 0x0634, 0x0636, 0x0638 };
	for (unsigned i = 0; i < sizeof w3 / sizeof w3[0]; i++) { w16(w3[i], long16(h + y)); y += 2; }
	static const uint16_t b2[] = { 0x0419, 0x041a, 0x0fac, 0x0fad, 0x0fae, 0x0faf, 0x0fb0, 0x0fb1, 0x0fb5, 0x0fb6,
		0x0fb7 };
	for (unsigned i = 0; i < sizeof b2 / sizeof b2[0]; i++) { w8(b2[i], long8(h + y)); y++; }
	if (long8(h + y)) { w8(0x1f2a, 0x47); w8(0x1f2c, 0x47); }
	y++;
	if (long8(h + y)) set8(0x041b, 0x20);
	else clr8(0x041b, 0x20);
	y++;
	w8(0x0466, 0);
	w8(0x0463, long8(h + y)); y++;
	w8(0x0464, long8(h + y)); y++;
	w8(0x0465, long8(h + y)); y++;
	if (r8(0x0463)) {                        /* the strip effect (area $0A only): HDMA channel 7, indirect, BG2HOFS */
		w8(0x0468, 0xf0); w16(0x0469, 0x1400);  /* its table: 112 lines from $1400, 112 from $14E0, the end */
		w8(0x046b, 0xf0); w16(0x046c, 0x14e0);
		w8(0x046e, 0);
		for (unsigned x = 0; x < 0x0400; x++)    /* $1400-$17FF cleared; P3's page $1500-$15FF (p3.h) kept: the */
			if (!ARCADE_3P || (x & 0x0f00) != 0x0100) w8(0x1400 + x, 0);   /* SNES's is 0 (nothing else writes it) */
	}                                         /* ($420C, $4370-$4378: the channel, the platform's) */
	w8(0x046f, long8(h + y));
}

/* $C0:30A2 (each frame at the main loop's top): the picture's lines open from the middle at an area's start. The
 * IRQ ($C0:30DE) shows lines $0415 + 1 to $0416 - 1 only (forced blank outside): $C0:3071 sets them to $6D / $6F,
 * then each frame $0415 goes 2 up to $0417 ($12) and $0416 2 down to $0418 ($D1); $0476 bits 0 / 1: each end there */
void curtain_step(void)
{
	if (r8(0x0476) == 3) return;
	unsigned a = (r8(0x0415) - 2) & 0xff;
	if ((a - r8(0x0417)) & 0x80) { w8(0x0476, r8(0x0476) | 1); a = r8(0x0417); }   /* (BPL: the N flag) */
	w8(0x0415, a);
	a = (r8(0x0416) + 2) & 0xff;
	if (!((a - r8(0x0418)) & 0x80)) { w8(0x0476, r8(0x0476) | 2); a = r8(0x0418); }   /* (BMI) */
	w8(0x0416, a);
}

/* $C0:222C (each frame at the main loop's top, and before the scene lists' VRAM writes): the strip's table at the
 * buffer $2266 filled last ($0469 / $046C: the HDMA table's two pointers; $4375 / $4378 / $420C the platform's) */
void hdma_strip_ptr(void)
{
	if (!r8(0x0463)) return;
	if (!r8(0x0467)) { w16(0x0469, 0x1400); w16(0x046c, 0x14e0); }
	else { w16(0x0469, 0x1600); w16(0x046c, 0x16e0); }
}

/* $C0:2266 (each frame after the HUD): the strip's next buffer ($0467 bit 0: $1600, else $1400), a BG2HOFS word a
 * line: $0464 lines at BG2's camera x ($0D9C / 16), then $0465 lines at it plus a wave (table $C0:23AE: a row of
 * 16 by $0466 / 32, the column by $0466 / 8 and the line; $0463 = 1 would take $C0:232E: no area has it) */
void hdma_strip(void)
{
	if (!r8(0x0463)) return;
	w8(0x0466, r8(0x0466) + 1);
	unsigned v = r16(0x0d9c) >> 4;
	w16(0x0000, v);
	w8(0x0467, r8(0x0467) ^ 1);
	unsigned y = r8(0x0467) ? 0x1600 : 0x1400;
	unsigned end = (y + r8(0x0464) * 2) & 0xFFFF;
	w16(0x0004, end);
	/* (the buffer's lines never overlap the scratch words $0000-$0005: their values kept in registers, the scratch
	 * left as the 65816 code leaves it) */
	do { w16e(y, v); y += 2; } while ((y - end) & 0x8000);   /* (CPY / BMI: at least one) */
	if (r8(0x0463) == 1) not_ported(0xc022bd);
	unsigned base = (r8(0x0466) >> 1) & 0x70;
	w8(0x0004, base);                         /* (a byte: $0005 keeps the end's high byte) */
	unsigned col = r8(0x0466) >> 3, n = 0, lines = r8(0x0465);
	const uint8_t *wave = cart_ptr(0xc023ae);   /* (x < $80: within the bank) */
	for (;;) {
		unsigned x = ((col & 0x0f) + base) & 0xff;
		w16e(y, (wave[x] + v) & 0xFFFF);
		n = (n + 1) & 0xff;
		if (n >= lines) break;
		y += 2;
		col = x + 1;
	}
	w8(0x0002, n);
}

/* $C0:1AE3 / $1B14 ...: a player's slot from the options ($1F2A health, $1F2E super meter, $1F32 +1C, $1F15 the
 * character, $1F28 lives): walking in (+00 = 9, script +AA) or under the CPU (+00 = $0D, AI level), or absent */
static void player_in(unsigned p, int who)    /* who: 0 player, 1 CPU, 2 absent */
{
	unsigned k = p == 0x0500 ? 0 : 1;
	if (who == 2) {
		so16(p, 0x58, 0);
		so8(p, 0x15, 0);
		so8(p, O_FLAGS, 0);
		so8(p, 0xaa, 0);
	} else {
		so16(p, 0x58, r16(0x1f2a + 2 * k));
		so16(p, 0x16, r16(0x1f2e + 2 * k));
		so16(p, 0x1c, r16(0x1f32 + 2 * k));
		so8(p, 0x01, r8(0x1f15 + k));
		so8(p, 0x15, r8(0x1f28 + k));
		if (who == 1) {
			so8(p, 0x9d, r8(0x1f39 + k));
			so8(p, O_FLAGS, 0x0d);
			so8(p, 0xaa, k + 1);
			so8(p, 0x9f, 0);
		} else {
			so8(p, O_FLAGS, 0x09);
			so8(p, 0xaa, k + 1);
		}
	}
	chr_init(p);
	w16(0x1e56, 0);                           /* $C0:E048: the palette queue flushed (to CGRAM: the platform) */
}

/* $C0:1687: load stage $1F03 */
void stage_load(void)
{
	for (int x = 0x01fe; x > 0; x -= 2) w16(0x1800 + x, 0);
	for (int x = 0x3c; x >= 0; x -= 4) { w16(0x0e40 + x, 0); w16(0x0ec0 + x, 0); }
	w16(0x0dbc, 0);
	static const uint16_t z1[] = { 0x0dbe, 0x0dbf, 0x0dc0, 0x0dc1, 0x0dc2, 0x0406, 0x0424, 0x0426, 0x0448,
		0x041f, 0x0430, 0x0431, 0x0432, 0x0433, 0x0455, 0x0456, 0x0457, 0x0458 };
	for (unsigned i = 0; i < sizeof z1 / sizeof z1[0]; i++) w8(z1[i], 0);
	ppu_shadows_reset();
	for (unsigned a = 0x0428; a <= 0x042d; a++) w8(a, 0);
	oam_clear();
	w16(0x0322, 0x0350);
	w16(0x0320, 0);
	w16(0x0fc0, 0);
	w16(0x0fc2, 0);
	w16(0x044b, 0x0180);
	w16(0x044d, 0x0e80);
	bg_scroll();
	w16(0x0d92, 0); w16(0x0d94, 0); w16(0x0daa, 0); w16(0x0dac, 0);
	w8(0x1e59, 0x0f);
	w8(0x0dba, 0); w8(0x049a, 0); w8(0x049b, 0);
	for (unsigned x = 0; x < 0x80; x += 0x10) w8(0x0d00 + x, 0);
	static const uint16_t z2[] = { 0x0400, 0x0434, 0x0435, 0x0407, 0x041b, 0x0453, 0x0454 };
	for (unsigned i = 0; i < sizeof z2 / sizeof z2[0]; i++) w8(z2[i], 0);
	w16(0x0460, 0x0500);
	static const uint16_t z3[] = { 0x0462, 0x0470, 0x0471, 0x0420, 0x0472, 0x0473, 0x0474, 0x0475, 0x0700, 0x0800,
		0x0900, 0x0a00 };
	for (unsigned i = 0; i < sizeof z3 / sizeof z3[0]; i++) w8(z3[i], 0);
	w8(0x0704, 0x04); w8(0x0804, 0x08); w8(0x0904, 0x10); w8(0x0a04, 0x20);
	w8(0x0e25, 0); w8(0x0e37, 0); w8(0x0e26, 0);
	for (unsigned x = 0; x < 0x10; x++) w8(0x0e27 + x, 0);
	w8(0x0480, 0);
	for (unsigned i = 0; i < 8; i++) w24(0x0b1d + i * 0x30, 0x7e7550 + i * 0x28);   /* the small objects' blocks */
	w8(0x0c90, 0);
	for (unsigned x = 0; x < 0x10; x++) w8(0x0c80 + x, 0);
	for (unsigned x = 0; x < 0x38; x += 2) w16(0x0dc8 + x, 0);
	w16(0x0dc4, 0); w16(0x0dc6, 0); w16(0x0fa7, 0); w16(0x0fa9, 0);
	static const uint16_t z4[] = { 0x0fab, 0x0fa2, 0x0fa3, 0x0fb8, 0x0fb9 };
	for (unsigned i = 0; i < sizeof z4 / sizeof z4[0]; i++) w8(z4[i], 0);
	for (unsigned a = 0x0436; a <= 0x0441; a++) w8(a, 0);
	for (int x = 0x7e; x >= 0; x -= 2) w16(0x6000 + x, 0);
	for (int x = 0x7e; x >= 0; x -= 2) w16(0x6080 + x, 0);
	/* the stage's first load script, then its entry in the stage table $C3:4000 (16 bytes by $1F03) */
	w24(0x1e00, cart24(0xc34000));
	load_script();
	unsigned x = ((r8(0x1f03) - 1) & 0xff) * 16 + 3;
	w16(0x0004, x);
	w8(0x0000, cart8(0xc34000 + x)); w8(0x0001, cart8(0xc34001 + x)); w8(0x0002, cart8(0xc34002 + x));
	if (!(r8(0x0000) | r8(0x0001) | r8(0x0002))) not_ported(0xc018f3);
	area_header();
	w8(0x1e00, cart8(0xc34003 + x)); w8(0x1e01, cart8(0xc34004 + x)); w8(0x1e02, cart8(0xc34005 + x));
	load_script();
	x = r16(0x0004);
	static const uint16_t to[9] = { 0x0408, 0x0409, 0x040a, 0x0db0, 0x0db1, 0x0db2, 0x0e22, 0x0e23, 0x0e24 };
	for (unsigned i = 0; i < 9; i++) w8(to[i], cart8(0xc34006 + x + i));
	/* ($1954-$1976: the HUD's tiles to VRAM: the platform) */
	/* the players' slots */
	static const struct { uint16_t d5, cc, fc, bd; uint8_t pal, side, af; uint16_t key, nine, buf; } P[2] = {
		{ 0x6000, 0x7000, 0x7078, 0x6100, 0x00, 0x01, 0x0e, 0x1f18, 0x5c61, 0x0e40 },
		{ 0x6080, 0x70c8, 0x7140, 0x6140, 0x01, 0x02, 0x0f, 0x1f20, 0x5c72, 0x0ec0 } };
	for (unsigned k = 0; k < 2; k++) {
		unsigned p = 0x0500 + k * 0x100;
		so24(p, 0xd5, 0x7e0000 | P[k].d5);
		so24(p, 0xcc, 0x7e0000 | P[k].cc);
		so24(p, 0xfc, 0x7e0000 | P[k].fc);
		so24(p, 0xbd, 0x7e0000 | P[k].bd);
		so8(p, 0x0d, P[k].pal);
		so8(p, 0x72, 0x05);
		so8(p, 0x04, P[k].side);
		so8(p, 0x96, 0);
		so8(p, 0xaf, r8(0x1f00 + P[k].af));
		so16(p, 0x5a, 0x007f);
		so16(p, 0x9b, k ? 0x0500 : 0x0600);
		so16(p, 0x22, k ? 0x0060 : 0x0000);
		so16(p, 0x28, r16(P[k].key));
		so16(p, 0x2a, r16(P[k].key + 2));
		so16(p, 0x2e, r16(P[k].key + 4));
		so16(p, 0x2c, r16(P[k].key + 6));
		so16(p, 0x84, P[k].nine);
		so16(p, 0x86, P[k].buf);
		so16(p, 0x18, r16(0x1f50 + 4 * k));
		so16(p, 0x1a, r16(0x1f52 + 4 * k));
	}
	/* the player mode $1F10 (jump table $C0:1A89): 1P, 2P, a CPU partner, absent */
	static const int8_t mode[8][2] = { { 0, 2 }, { 0, 0 }, { 0, 1 }, { 0, 2 }, { 2, 2 }, { 2, 0 }, { 1, 0 }, { 1, 1 } };
	unsigned m = r8(0x1f10) & 7;
	if (r8(0x1f10) > 7) not_ported(0xc01a86);
	player_in(0x0500, mode[m][0]);
	player_in(0x0600, mode[m][1]);
#if ARCADE_3P
	if (p3_game()) {                          /* the third player: as the others, from its own options */
		unsigned p = P3;
		for (unsigned i = 0; i < 0x100; i += 2) w16(p + i, 0);
		so24(p, 0xd5, 0x7e0000 | P3_HIST);
		so24(p, 0xbd, 0x7e0000 | P3_BOX);
		so8(p, 0x0d, 0);
		so8(p, 0x72, 0x05);
		so8(p, 0x04, 0x01);
		so8(p, 0xaf, r8(P3_AF));
		so16(p, 0x5a, 0x007f);
		so16(p, 0x9b, 0x0500);
		so16(p, 0x22, 0x00c0);
		so16(p, 0x28, r16(0x1f18)); so16(p, 0x2a, r16(0x1f1a)); so16(p, 0x2e, r16(0x1f1c)); so16(p, 0x2c, r16(0x1f1e));
		so16(p, 0x84, 0x5c61 + 0x400);            /* (the HUD's base: P1's, in a second map past BG3's: main.c) */
		so16(p, 0x86, P3_RING);
		so16(p, 0x18, r16(P3_SCORE));
		so16(p, 0x1a, r16(P3_SCORE + 2));
		for (int x = 0x7e; x >= 0; x -= 2) w16(P3_HIST + x, 0);
		for (int x = 0x7e; x >= 0; x -= 2) w16(P3_RING + x, 0);
		if (r8(P3_IN) && r8(P3_CHAR)) {
			so16(p, 0x58, r16(P3_HEALTH));
			so16(p, 0x16, r16(P3_SUPER));
			so16(p, 0x1c, r16(P3_1C));
			so8(p, 0x01, r8(P3_CHAR));
			so8(p, 0x15, r8(P3_LIVES));
			so8(p, O_FLAGS, 0x09);
			so8(p, 0xaa, 1);                       /* (P1's walk-in script) */
			if (r8(P3_CPU)) {                      /* a CPU partner, as $C0:1B7D sets P2 up for $1F10 = 2 */
				so8(p, 0x9d, r8(P3_9D));
				so8(p, O_FLAGS, 0x0d);
				so8(p, 0x9f, 0);
			}
		}
		chr_init(p);
		/* its place: between P1's and P2's (the area header's): an area whose walk-in walks to no point (area
		 * $0B: a pad held, the players placed by the header) left P3 at 0 / 0, off the floor, and the camera
		 * (the three's average) stuck */
		so16(p, O_X, (r16(0x0534) + r16(0x0634)) >> 1);
		so16(p, O_Y, (r16(0x0536) + r16(0x0636)) >> 1);
		so16(p, 0x38, r16(0x0538));
	}
#endif
	(void)cmp_minus8;
}
