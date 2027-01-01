/* The cutscenes on CPS-2 (docs/m3.md): the SNES's shell (game/shell, ported and checked against Mesen2 frame by
 * frame and VRAM word by word) runs as on the SNES; its video hooks draw it here, the pictures widened 3/2 across the
 * whole screen as the playfield (the ruling "Widen, text 1:1": SNES x 0-255 at CPS x 0-383, wx), the text
 * 1:1, each line centred where the widened line's centre would be.
 *
 *   pictures  BG1 on scroll2, BG2 on scroll3: the screen the script has built at each screen-on ($81, seen as the
 *             $2100 write that lifts the forced blank, with $05A4 / $05AA the scene and the op), converted at build
 *             time (tools/cps2/scene_assets.py, game_assets.py: scene_screens) and widened, each 512 x 256 map 768
 *             pixels across, streamed into the tilemap as the layer scrolls (layer_stream: it wraps as the SNES's);
 *             palettes rebuilt from the shell's CGRAM by recipes; a layer shown only while the main screen has it
 *   blend     op $99 (scene 4: BG1 added to BG2 by colour math): BG2 drawn as the screen's blend variant (scene |
 *             $80), each pen a pair of CGRAM indices whose colours are added (saturated) as the shell steps BG1's
 *             palette
 *   text      BG3's map words ($5C00-$5FFF: 32 x 64) on scroll1 with the shell's font (S1_SFONT), 1:1, a row's
 *             cells moved right as its text's widened centre (text_cell)
 *   sprites   the OAM the shell builds ($0100): each 16x16 / 32x32 entry ($2101's sizes) whole (its 8x8s one of the
 *             frames' entries, widened at build time) or as its 8x8 tiles, each the sprite tile converted (widened, 12
 *             x 8) from the source the shell's DMA last sent to that VRAM tile (scene_obj_src), placed on BG1's
 *             widened grid (wx); the list rebuilt only when the OAM or its tiles change (the 68000's time)
 *   blocks    what the shell unpacks for the CPU comes from ROM (shell_blocks: the ranges of each block it reads);
 *             the blocks only sent to VRAM are the converted art above; bank $EB's palettes from a block too
 *
 * The SNES shell unpacks its graphics over work RAM from $2000 on, so the game keeps nothing there across a scene;
 * this file keeps its state there too (struct scratch). Windows ($84 / $85) by black sprites, the colour window's
 * gradient (scene 2) by bars of sprites under the BGs.
 *
 * The intro (M4, scene_intro: the attract's CAPCOM and story; game/shell/shell_intro.c):
 *   crawl     the mode-7 plane (steps $0C / $0D) on scroll2 from key frames rendered at build time
 *             (tools/cps2/crawl_assets.py), the nearest to $053C; its text's sprites dimmed at the top and bottom by
 *             the HDMA's fixed colour ($EC:592B / $595D: subtracted, halved in places) through sprite palettes 8 on,
 *             one per level, each letter (its two 8x8s one sprite tile) by its middle line
 *   fixed     colour math with the fixed colour ($2132; $043F sent by $EC:03DB): added to / subtracted from the
 *             layers $2131 names in their palettes (CAPCOM's fades, op $94's flashes) */
#include "cps2.h"
#include "assets.h"
#include "../shell/shell.h"
#include "../engine/mem.h"
#include "../engine/stage.h"

void scene_frame_wait(void);               /* main.c: the next vertical blank, the watchdog */
void scene_no_split(void);                 /* main.c: the stage's raster split off */
unsigned pad_snes(int player);             /* main.c: the SNES pad word of player 0 / 1 (Start $1000) */
extern void *game_np_buf[5];               /* game.c: not_ported's landing (main.c not_ported) */

#define NREG 24
#define NHIT 12
struct prekey {                             /* what the sprite list's head is drawn from (sprites()) */
	uint8_t grad, nband, gx0, gx1, win, wx0, wx1, wy0, wy1, odd;   /* (odd: BG1's x scroll's parity, the widened
	                                                                * edges') */
	uint8_t bd, pad;                        /* (the backdrop not black: drawn under everything, bd_fill()) */
	uint16_t bands;                         /* (the gradient's runs: their version, gradient()) */
} __attribute__((aligned(2)));
/* (the speed pass 6) crawl_list's scratch (sprites()): in the work RAM's free page past main.c's BG_CVT ($FFF172 on,
 * under $FFF7C0; nothing else there while a scene plays), off the stack and out of struct scratch (which shell_run
 * clears at every scene's start) */
struct crawl_tmp {
	uint8_t map[256];                       /* per y: the index of a line (when it is one of that y) */
	uint8_t ln_y[32];                       /* the lines' y */
	int16_t ln_x[33 + 32];                  /* the lines' left edges (then their places: the list's x 64 + m / 2;
	                                         * [32] for none, 64), their right edges at +66 bytes */
	uint32_t o, end, ram;
	uint16_t rec[129 * 4];                  /* none (its size 0), then per entry shown: x (its line's place added),
	                                         * tile and attribute, y, the line's index << 8 | the size in 8x8s */
} __attribute__((aligned(2)));
struct scratch {
	uint16_t obj_code[512];                 /* per OBJ VRAM tile ($4000 + 16 t): its sprite code, 0 none */
	uint16_t cg[256];                       /* the shell's CGRAM */
	uint32_t reg_dst[NREG];                 /* where the shell unpacked each block (newest last) */
	const struct shell_block *reg_blk[NREG];
	uint16_t nreg, bright, blank, cg_dirty;   /* (cg_dirty: every palette again; cg_lines: the CGRAM lines of 16
	                                           * colours changed since, their palettes again) */
	uint16_t cg_lines;
	const struct scene_screen *screen;
	uint8_t hdma6[11];                      /* channel 6's registers ($4360-$436A) */
	uint8_t grad_on, gx0, gx1, w2l, w2r;    /* the colour window's gradient, its columns; window 2's edges ($2128 /
	                                         * $2129: the colour window, inverted: colour math only between them) */
	uint16_t line_rgb[224];                 /* the fixed colour ($2132) of each line, BGR555 */
	uint8_t nband, band_y[24], band_h[24];  /* its runs of one colour (not black) */
	uint8_t win_on, tmw, wx0, wy0, wx1, wy1; /* window 1 ($84 / $85: HDMA channels 4-5), $212E, its rectangle as
	                                          * the channels' tables show it (window_rect) */
	uint8_t obsel, tm, ts, cgwsel, cgadsub;  /* $2101 (the sprite sizes), $212C / $212D (the main / sub screens'
	                                          * layers), $2130 / $2131 (colour math) */
	const struct scene_screen *bscreen;     /* the screen's blend variant (op $99: BG1 added to BG2), its pairs */
	const uint8_t *pairs;
	const struct scene_screen *drawn[2];    /* what scroll2 / scroll3 show: the screen, its blend variant or none */
	struct { uint32_t lo, hi; const uint8_t *d; } hit[NHIT];   /* shell_hi8's last ranges [lo, hi) and their bytes
	                                                            * (from lo), the latest first */
	uint32_t oam_seen[0x220 / 4];           /* the shell's OAM ($0100-$031F) as last drawn */
	uint8_t spr_dirty;                      /* the sprites' other inputs changed (their tiles, windows, gradient,
	                                         * sizes) */
	uint8_t spr_flip;                       /* a list written, not yet shown: it goes with the palettes (sprites()) */
	uint8_t lay_new;                        /* layers given a picture, its cells written after the next vertical
	                                         * blank (bit l): draw_layer */
	uint32_t unp7e;                         /* the block last unpacked to $7E:2000 (a font is sent from there) */
	uint16_t bg3_map, bg3_rows, bg3_chr;    /* BG3's map ($2109: its base, 32 or 64 rows) and tiles ($210C) */
	uint16_t font_v, font_code;             /* the font in VRAM: its address, its first scroll1 code (0: none) */
	uint8_t hd[2][4];                       /* HDMA channels 4 / 5 ($4340-$4343, $4350-$4353): the mode, the
	                                         * register, the table's address (window 1's left / right edges) */
	uint16_t held;                          /* the frames the last step ($41) has shown */
	uint16_t e16[512], e32[512];            /* per OBJ VRAM tile t: the sprite code of a 16x16 / 32x32 entry at t
	                                         * whole (scene_e16 / scene_e32; 0 none), looked up at stamp e16s / e32s */
	uint16_t e16s[512], e32s[512];
	uint16_t row_st[32], stamp;             /* per row of 16 OBJ tiles the stamp of its last change; the stamp (a
	                                         * look-up is good while no row it spans changed after it) */
	struct prekey pre[2];                   /* per bank of object RAM: what its list's head was drawn from */
	uint16_t pre_len[2];                    /* (its sprites; all 0 at the start: no head) */
	uint16_t bands;                         /* the gradient's runs' version (one more at each gradient()) */
	uint8_t row_n[32];                      /* per row of 16 OBJ tiles: how many show a code */
	uint8_t mode7, crawl, crawl_font, nopads;   /* $2105 mode 7; the crawl drawn; its font at $7F:0000; no pads */
	uint8_t left;                           /* the leave hook asked */
	int (*leave)(void);                     /* (the attract's intro: arcade.c's coin / Start / test, each vblank) */
	unsigned (*joy)(int pad);               /* (the continue: arcade.c's pads for the SNES's pads 1 / 2) */
	uint8_t bd_was;                         /* (the backdrop's colour not black when the list was made) */
	void (*after)(void);                    /* (the continue: arcade.c's, after each shell frame) */
	uint8_t cont_in;                        /* the continue's fade-in (its step $24) is over */
	uint8_t fix[3];                         /* the fixed colour ($2132): r, g, b */
	int16_t crawl_key;                      /* the key frame scroll2 shows (-1 none) */
	uint8_t nlvl, lvl_i[24], lvl_h[24];     /* the crawl's text levels: subtracted intensity, halved */
	uint8_t row_lvl[224];                   /* per screen row its level */
	uint16_t cam;                           /* BG1's x scroll as the sprites were placed (the widened grid's) */
	uint16_t col_x[2];                      /* the CPS x scroll the columns were last streamed for (0xffff: none) */
	uint16_t col_u[2];                      /* that scroll unwrapped: moved by the step across the picture's period
	                                         * (mod 3072 / 6144, the period's and the tilemap's common multiple) */
	uint8_t col_held[2][64];                /* per scroll2 / 3 tilemap column the picture's column it holds (0xff
	                                         * none: the layers streamed as they scroll, the widened picture's period
	                                         * 768 pixels against the tilemap's 1024 / 2048) */
	uint16_t bg3w[64 * 32];                 /* BG3's map as the shell wrote it (rows of 32 words) */
	int8_t row_off[64];                     /* per BG3 row the cells its text sits right of the SNES's on scroll1 */
	uint8_t row_fix[64];                    /* (the row is a dialogue box's: its offset kept while it types) */
	uint32_t text_dirty[2];                 /* the rows written since their offset was found (bit r & 31) */
};
#define SC ((struct scratch *)&ram[0x2000])
#define LAYERS ((3 << 6) | (2 << 8) | (0 << 10) | (1 << 12) | 0x0E)   /* CPS-B +26 as cps2_video_init sets it: the
                                                                      * order, scroll1-3 on (0x0E) */
_Static_assert(0x2000 + sizeof(struct scratch) <= RAM_SIZE, "the scene's scratch passes work RAM's end");
static void text_clear_all(void);
static int in_bg3(unsigned v);
static void text_cell(unsigned v, unsigned w);

/* ---------------------------------------------------------------- the blocks the CPU reads */
void shell_unpack(uint32_t src, uint32_t dst)
{
	const struct shell_block *b = 0;
	for (unsigned k = 0; k < SHELL_BLOCKS; k++) if (shell_blocks[k].src == src) { b = &shell_blocks[k]; break; }
	if (b) {                                 /* the blocks it covers whole go (the intro's story loads 15 pictures
		                                      * over a screen's: the sprite set's block must not be the oldest out) */
		unsigned n = 0;
		for (unsigned k = 0; k < SC->nreg; k++) {
			uint32_t d = SC->reg_dst[k], e = d + (SC->reg_blk[k] ? SC->reg_blk[k]->size : 0);
			if (d >= dst && e <= dst + b->size) continue;
			SC->reg_dst[n] = d; SC->reg_blk[n++] = SC->reg_blk[k];
		}
		SC->nreg = (uint16_t)n;
	}
	if (SC->nreg == NREG) {                  /* full: the oldest goes */
		for (unsigned k = 1; k < NREG; k++) { SC->reg_dst[k - 1] = SC->reg_dst[k]; SC->reg_blk[k - 1] = SC->reg_blk[k]; }
		SC->nreg--;
	}
	if (dst == 0x7e2000) SC->unp7e = src;
	if (dst == 0x7f0000) SC->crawl_font = (uint8_t)(src == 0xef3a2a);
	SC->reg_dst[SC->nreg] = dst;            /* (a block only sent to VRAM: none, it hides what was there) */
	SC->reg_blk[SC->nreg++] = b;
	for (unsigned k = 0; k < NHIT; k++) SC->hit[k].lo = SC->hit[k].hi = 0;   /* (shell_hi8's ranges forgotten:
	                                                                          * empty, [0, 0)) */
}
static const struct shell_block *block_of(uint32_t src)
{
	for (unsigned k = 0; k < SHELL_BLOCKS; k++) if (shell_blocks[k].src == src) return &shell_blocks[k];
	return 0;
}
static unsigned block8(const struct shell_block *b, uint32_t o)   /* the byte at o in the block's ranges (0 outside) */
{
	const uint16_t *r = b->rng;
	const uint8_t *d = b->data;
	for (unsigned i = 0; i < b->nr; i++, r += 2) {
		if (o >= r[0] && o < (uint32_t)r[0] + r[1]) return d[o - r[0]];
		d += r[1];
	}
	return 0;
}
static const uint8_t zeros[64];                    /* (what a byte outside every kept range reads as) */
static void hit_keep(uint32_t a, int k, uint32_t lo, uint32_t hi, const uint8_t *d)   /* [lo, hi) from d remembered
                                                                                         * first, less what newer
                                                                                         * blocks cover (a is in none
                                                                                         * of them: k is the newest
                                                                                         * holding a) */
{
	for (int j = k + 1; j < SC->nreg; j++) {
		uint32_t j0 = SC->reg_dst[j], j1 = SC->reg_blk[j] ? j0 + SC->reg_blk[j]->size : j0;
		if (j0 >= hi || j1 <= lo) continue;
		if (a < j0) hi = j0;
		else { if (d != zeros) d += j1 - lo; lo = j1; }
	}
	if (d == zeros) {                               /* (a gap: up to 64 bytes from a, all 0) */
		lo = a;
		if (hi - a > sizeof zeros) hi = a + sizeof zeros;
	}
	for (unsigned h = NHIT - 1; h; h--) {           /* (the newest first, the oldest dropped) */
		SC->hit[h].lo = SC->hit[h - 1].lo; SC->hit[h].hi = SC->hit[h - 1].hi; SC->hit[h].d = SC->hit[h - 1].d;
	}
	SC->hit[0].lo = lo; SC->hit[0].hi = hi; SC->hit[0].d = d;
}
static __attribute__((noinline)) unsigned hi8_slow(uint32_t a)
{
	for (int k = SC->nreg - 1; k >= 0; k--) {
		uint32_t o = a - SC->reg_dst[k];
		const struct shell_block *b = SC->reg_blk[k];
		if (!b || o >= b->size) continue;
		const uint16_t *r = b->rng;
		const uint8_t *d = b->data;
		uint32_t g0 = 0;                            /* (the gap before the next range) */
		for (unsigned i = 0; i < b->nr; i++, r += 2) {
			if (o < r[0]) break;
			if (o < (uint32_t)r[0] + r[1]) {
				hit_keep(a, k, SC->reg_dst[k] + r[0], SC->reg_dst[k] + r[0] + r[1], d);
				return d[o - r[0]];
			}
			g0 = (uint32_t)r[0] + r[1];
			d += r[1];
		}
		/* in the block but in none of its ranges (bytes the build's walk did not see): 0, the gap remembered too */
		uint32_t g1 = (const uint16_t *)r < b->rng + 2 * b->nr ? r[0] : b->size;
		hit_keep(a, k, SC->reg_dst[k] + g0, SC->reg_dst[k] + g1, zeros);
		return 0;
	}
	return 0;
}
static __attribute__((noinline)) unsigned hi8_more(uint32_t a)   /* the other ranges kept (one found: first now) */
{
	for (unsigned h = 1; h < NHIT; h++)
		if (a - SC->hit[h].lo < SC->hit[h].hi - SC->hit[h].lo) {
			__typeof__(SC->hit[0]) t = SC->hit[h];
			SC->hit[h] = SC->hit[0];
			SC->hit[0] = t;
			return t.d[a - t.lo];
		}
	return hi8_slow(a);
}
unsigned shell_hi8(uint32_t a)                     /* (the reads run on: the last range first, with no registers
                                                    * to save) */
{
	if (a - SC->hit[0].lo < SC->hit[0].hi - SC->hit[0].lo) return SC->hit[0].d[a - SC->hit[0].lo];
	return hi8_more(a);
}
const uint8_t *shell_span(uint32_t a, unsigned *n) /* (shell.h: the bytes from a on as sl8 reads them, in one place:
                                                    * the range's kept or the cart's bank; how many in *n; else 0) */
{
	unsigned bank = a >> 16 & 0xff, off = a & 0xffff;
	if (bank >= 0xc0) { *n = 0x10000u - off; return cart_ptr(a); }
	if (!(bank == 0x7f || (bank == 0x7e && off >= 0x2000))) return 0;
	if (a - SC->hit[0].lo >= SC->hit[0].hi - SC->hit[0].lo) hi8_more(a);   /* (the range a is in first, if kept) */
	if (a - SC->hit[0].lo >= SC->hit[0].hi - SC->hit[0].lo) return 0;
	const uint8_t *p = SC->hit[0].d + (a - SC->hit[0].lo);
	*n = SC->hit[0].hi - a;
#ifdef SCENE_CHECK
	for (unsigned i = 0; i < *n && i < 64; i++) if (p[i] != hi8_slow(a + i)) not_ported(0xdead01);   /* (a debug build) */
#endif
	return p;
}

/* ---------------------------------------------------------------- palettes */
static uint8_t level[32];                          /* a 5-bit level at the brightness, as a CPS 4-bit one */
static unsigned level_b = 99;
static uint16_t cps_colour(unsigned w)               /* BGR555 at the SNES brightness (level[]) */
{
	return (uint16_t)(0xF000 | level[w & 31] << 8 | level[w >> 5 & 31] << 4 | level[w >> 10 & 31]);
}
static unsigned add555(unsigned a, unsigned b)       /* colour math's add, each channel saturated */
{
	unsigned out = 0;
	for (unsigned sh = 0; sh < 15; sh += 5) {
		unsigned c = (a >> sh & 31) + (b >> sh & 31);
		out |= (c > 31 ? 31 : c) << sh;
	}
	return out;
}
static unsigned pen_rgb(const struct scene_screen *s, unsigned id)   /* a recipe's colour (a blend's: its pair's) */
{
	if (s != SC->bscreen) return SC->cg[id];
	unsigned v2 = SC->pairs[2 * id - 2], v1 = SC->pairs[2 * id - 1];
	return add555(SC->cg[v2], v1 && (SC->ts & 1) ? SC->cg[v1] : 0);   /* (the sub screen's backdrop: the fixed
	                                                                     * colour, black in the scenes) */
}
static unsigned line_bit(unsigned id) { return 1u << (id >> 4 & 15); }
/* colour math with the fixed colour on a layer $2131 names (bit: 0 BG1, 1 BG2, 2 BG3, 4 OBJ): added or subtracted,
 * halved; the sub screen's own layers (op $99's blend, $2130 bit 1) are not this */
static unsigned fixed_math(unsigned w, unsigned bit)
{
	unsigned m = SC->cgadsub;
	if ((SC->cgwsel & 0x02) || !(m & bit) || SC->crawl) return w;
	unsigned out = 0;
	for (unsigned c = 0; c < 3; c++) {
		int v = (int)(w >> 5 * c & 31), f = SC->fix[c];
		v = m & 0x80 ? v - f : v + f;
		if (m & 0x40) v >>= 1;
		out |= (unsigned)(v < 0 ? 0 : v > 31 ? 31 : v) << 5 * c;
	}
	return out;
}
/* the continue: a second or third copy's colours (docs/m4.md "Duplicates", tools/cps2/player_cloth.py). OBJ line p
 * (4 and 5 the lying figure's, 6 and 7 PLAYER SELECT's face's) while it holds a character's picture palette as the
 * cart has it: that picture's words with the clothes in the set the screen's player has as that character, shown as
 * sprite palette 8 + p - 4 by the clothes' own tiles (cloth_over); 0: the SNES's colours */
unsigned cont_variant(unsigned chr);                    /* arcade.c */
static const uint16_t *cloth_words(unsigned p)
{
	if (!SC->joy || p < 4) return 0;
	const uint16_t *cg = &SC->cg[128 + p * 16];
	for (unsigned c = 0; c < 4; c++) {
		const uint16_t (*set)[16] = scene_cloth_pal[p >= 6][c];
		unsigned k = 1;
		while (k < 16 && cg[k] == set[0][k]) k++;
		if (k < 16) continue;
		unsigned v = cont_variant(c + 1);
		return v ? set[v] : 0;
	}
	return 0;
}
static void palettes(void)
{
	static uint16_t words[16];
	unsigned b = SC->blank ? 0 : SC->bright, all = SC->cg_dirty, ln = SC->cg_lines;
	if (b != level_b) {
		level_b = b;
		for (unsigned c = 0; c < 32; c++) level[c] = (uint8_t)(c * b / 15 >> 1);
		all = 1;
	}
	for (int l = 0; l < 2; l++) {                   /* scroll2 / scroll3: the screen's recipes */
		const struct scene_screen *s = SC->drawn[l];
		if (!s) continue;
		const uint8_t *rc = s->rec[l];
		for (unsigned p = 0; p < s->npal[l]; p++, rc += 15) {
			if (!all) {                             /* (only a palette whose colours' lines changed) */
				unsigned m = 0;
				for (unsigned k = 0; k < 15; k++) {
					unsigned id = rc[k];
					if (!id) continue;
					if (s != SC->bscreen) m |= line_bit(id);
					else m |= line_bit(SC->pairs[2 * id - 2]) | line_bit(SC->pairs[2 * id - 1]);
				}
				if (!(m & ln)) continue;
			}
			for (unsigned k = 0; k < 15; k++) words[k] = rc[k] ? cps_colour(fixed_math(pen_rgb(s, rc[k]), 1u << l)) : 0;
			words[15] = 0;
			cps2_palette(2 + l, p * 16, words, 16);
		}
	}
	for (unsigned p = 0; p < 8; p++) {              /* BG3 (2 bpp) -> scroll1 16-23; the OBJ lines -> sprites 0-7 */
		if (all || (ln & line_bit(p * 4))) {
			words[0] = 0;                           /* (the font keeps its pens 1-3: CPS pen k is CGRAM 4 p + k) */
			for (unsigned k = 1; k < 4; k++) words[k] = cps_colour(fixed_math(SC->cg[p * 4 + k], 4));
			for (unsigned k = 4; k < 16; k++) words[k] = 0;
			cps2_palette(1, (16 + p) * 16, words, 16);
		}
		if (all || (ln & line_bit(128 + p * 16))) {
			for (unsigned k = 0; k < 15; k++)
				words[k] = cps_colour(p >= 4 ? fixed_math(SC->cg[128 + p * 16 + k + 1], 0x10) : SC->cg[128 + p * 16 + k + 1]);
			words[15] = 0;
			cps2_palette(0, p * 16, words, 16);
			const uint16_t *cw = cloth_words(p);
			if (cw) {                               /* (the continue's clothes in a copy's colours) */
				for (unsigned k = 0; k < 15; k++) words[k] = cps_colour(fixed_math(cw[k + 1], 0x10));
				cps2_palette(0, (8 + p - 4) * 16, words, 16);
			}
		}
	}
	if (SC->crawl && (all || (ln & 1))) {           /* the plane: CGRAM 1-15 as scroll2's palette 0 */
		for (unsigned k = 0; k < 15; k++) words[k] = cps_colour(SC->cg[k + 1]);
		words[15] = 0;
		cps2_palette(2, 0, words, 16);
	}
	if (SC->crawl && (all || (ln & line_bit(0xc0)))) /* the text's levels: OBJ palette 4 less the fixed colour */
		for (unsigned v = 0; v < SC->nlvl; v++) {
			for (unsigned k = 0; k < 15; k++) {
				unsigned w = SC->cg[0xc0 + k + 1], o = 0;
				for (unsigned c = 0; c < 3; c++) {
					int x = (int)(w >> 5 * c & 31) - SC->lvl_i[v];
					if (SC->lvl_h[v]) x >>= 1;
					o |= (unsigned)(x < 0 ? 0 : x) << 5 * c;
				}
				words[k] = cps_colour(o);
			}
			words[15] = 0;
			cps2_palette(0, (8 + v) * 16, words, 16);
		}
	if (all) {
		for (unsigned k = 0; k < SC->nband; k++) {  /* the gradient's runs: sprite palettes 8-31, pen 0 */
			words[0] = cps_colour(SC->line_rgb[SC->band_y[k]]);
			cps2_palette(0, (8 + k) * 16, words, 1);
		}
		words[0] = cps_colour(fixed_math(0, 0x20)); /* scroll1 24 and sprites 31: the backdrop (the windows; black
		                                             * but where colour math adds the fixed colour to it: the
		                                             * continue's flash, $EC:A94A) */
		cps2_palette(0, 31 * 16, words, 1);
		cps2_palette(1, 24 * 16, words, 1);
	}
	SC->cg_dirty = 0;
	SC->cg_lines = 0;
}

/* ---------------------------------------------------------------- the shell's hooks */
static void text_layout(void);
static int shown(int l);
static int layer_u(int l);
static void layer_cols(int l);
/* the palettes made whole before a blank copies them (cps2_pal_hold: that blank leaves the copy to the next one): a
 * pass over many, longer than a frame's rest (scene 4's blend: 190 by colour math, its new picture's cells due after
 * the blank), was cut by the blank, a frame of half the blend's palettes over BG2's old cells (the sky in bands) */
static void pal_whole(void)
{
	if (!SC->cg_dirty && !SC->cg_lines) return;
	cps2_pal_hold = 1;
	palettes();
	cps2_pal_hold = 0;
}
static void sprites(void);
static void frame_out(void);
void shell_wait_frame(void)
{
	/* (the continue: its step $24 fades the screen in inside the step, its sprites, window and scrolls set: the list
	 * and the scrolls made at each of those waits too, not only after the shell's frame. Only until that step's frame
	 * is over (cont_in): in the count the shell's wait comes after its new OAM and before the new pose's tiles are
	 * sent, so a list made there is a frame of the new entries on the old tiles: the head scrambled at each move) */
	if (SC->joy && !SC->blank && !SC->cont_in && r16(0x0429) == 0x25) { sprites(); shell_scroll(); frame_out(); }
	if (SC->text_dirty[0] | SC->text_dirty[1]) text_layout();
	pal_whole();
	scene_frame_wait();
	if (SC->lay_new) {                              /* (a new picture's cells, in this blank: draw_layer) */
		unsigned n = SC->lay_new;
		SC->lay_new = 0;
		for (int l = 0; l < 2; l++)                 /* (at the scroll latched in this blank: shell_scroll's, made
			                                         * with the list) */
			if (n >> l & 1 && shown(l)) {
				if (SC->col_x[l] == 0xffff) layer_u(l);
				layer_cols(l);
			}
	}
	if (SC->leave && !SC->left && SC->leave()) SC->left = 1;
#ifdef SCENE_STATS
	(*(volatile uint16_t *)0xFFF81A)++;             /* (a debug build: the shell's waits, in the meter) */
#endif
}
static const struct scene_screen *screen_of(unsigned n, unsigned at)
{
	for (unsigned k = 0; k < SCENE_SCREENS; k++)
		if (scene_screens[k].scene == n && scene_screens[k].at == at) return &scene_screens[k];
	return 0;
}
/* the widened grid (the ruling "Widen, text 1:1"; the playfield's rules, M1): a BG's pixel at SNES world x
 * spans CPS world x ceil(1.5 x) on (an even pixel 2 CPS pixels, an odd one 1), so a layer's CPS scroll is
 * floor(1.5 scroll); a sprite (or a window's or the gradient's edge) at SNES screen x s sits at
 * ceil(1.5 (s + cam)) - floor(1.5 cam), cam BG1's x scroll: on BG1's grid */
static int wx(int s) { return (3 * s + 1 + (SC->cam & 1)) >> 1; }   /* (the same, by cam's parity alone) */
/* a sprite's: on the continue's screen (its picture never scrolls: cam even) an odd one rounded down. Up, a piece whose
 * first column is clear leaves a pixel open beside an even neighbour: Lucia's head at one of its moves, the wall
 * through her for 26 rows, the one such place in the continue's frames; down, none has any */
static int ox(int s) { return wx(s) - (SC->joy && !(SC->cam & 1) ? s & 1 : 0); }
/* a layer's picture streamed into its tilemap: the widened picture repeats every 1.5 x its SNES width (768 pixels
 * for a 512-pixel BG), not a divisor of the tilemap's 1024 (scroll2) / 2048 (scroll3) pixels, so the columns the
 * screen shows (25 / 13 at the scroll) are written as it scrolls, each tilemap column the picture's column at its
 * place (SC->col_held: what each holds) */
static void layer_col(int l, unsigned tc, unsigned pc)   /* tilemap column tc := the picture's column pc */
{
	const struct scene_screen *s = SC->drawn[l];
	unsigned nr = s->rows[l], lb = l ? 3 : 4, b = 1u << lb, bs = l ? 9 : 10;
	const uint16_t *w = s->img[l] + 2 * nr * pc;
	volatile uint32_t *m = (volatile uint32_t *)(l ? CPS2_SCROLL3 : CPS2_SCROLL2) + (tc << (l ? 3 : 4));
	if (!(nr & (b - 1)) && (nr == 8 || nr == 16 || nr == 32 || nr == 64))   /* (the usual: runs of b rows copied
	                                                                          * whole, the picture's rows 64's divisor) */
		for (unsigned rb = 0; rb < nr; rb += b) {
			uint32_t v[16];
			for (unsigned k = 0; k < b; k++) v[k] = (uint32_t)w[2 * (rb + k)] << 16 | w[2 * (rb + k) + 1];
			for (unsigned row = rb; row < 64; row += nr) {
				volatile uint32_t *d = m + ((row >> lb) << bs);
				for (unsigned k = 0; k < b; k++) d[k] = v[k];
			}
		}
	else
		for (unsigned row = 0; row < 64; row++) {
			unsigned r = row % nr;
			m[l ? cps2_s3_off(0, (int)row) : cps2_s2_off(0, (int)row)] = (uint32_t)w[2 * r] << 16 | w[2 * r + 1];
		}
	SC->col_held[l][tc] = (uint8_t)pc;
}
static unsigned layer_x(int l)                     /* the layer's CPS x scroll (floor(1.5 x), x within the picture:
                                                    * its SNES width, 512 or 256: 48 / 24 cells, 24 / 12) */
{
	unsigned ws = SC->drawn[l]->cols[l] == (l ? 24 : 48) ? 512 : 256;
	return 3 * (r16(l ? 0x0406 : 0x0404) & (ws - 1)) >> 1;
}
static int shown(int l) { return SC->drawn[l] && SC->drawn[l] != (const struct scene_screen *)1; }
static int layer_u(int l)                          /* the layer's scroll unwrapped (col_u): 1 when it moved */
{
	const struct scene_screen *s = SC->drawn[l];
	unsigned x = layer_x(l);
	if (x == SC->col_x[l]) return 0;                /* (the same scroll: the same columns) */
	/* the scroll unwrapped: a picture's period (768 or 384) is no divisor of the tilemap's width, so where the SNES's
	 * scroll wraps (its picture's edge: 511 to 0) the columns on screen would all change at once, written now while
	 * the old scroll shows to the vertical blank: a frame of a block of other columns at the screen's edge (the
	 * Lucia ending's pan). Unwrapped, each step only brings in the column at the edge it moves to. */
	unsigned nc = s->cols[l], per = nc << (l ? 5 : 4), lcm = l ? 6144 : 3072, u = x;
	if (SC->col_x[l] != 0xffff) {
		int d = (int)x - (int)SC->col_x[l], v;
		if (d > (int)per / 2) d -= (int)per;
		else if (d < -(int)(per / 2)) d += (int)per;
		v = (int)SC->col_u[l] + d;
		u = (unsigned)(v < 0 ? v + (int)lcm : v >= (int)lcm ? v - (int)lcm : v);
	}
	SC->col_x[l] = (uint16_t)x;
	SC->col_u[l] = (uint16_t)u;
	return 1;
}
static void layer_cols(int l)                      /* the columns on screen at col_u, those not held written */
{
	unsigned nc = SC->drawn[l]->cols[l], u = SC->col_u[l];
	unsigned a = u >> (l ? 5 : 4), n = l ? 13 : 25;   /* (384 / tile + 1) */
	unsigned pc = a;
	while (pc >= nc) pc -= nc;                      /* (a < 8 nc: no division on the 68000's hot path) */
	for (unsigned i = 0; i <= n; i++, pc = pc + 1 == nc ? 0 : pc + 1) {
		unsigned tc = (a + i) & 63;
		if (SC->col_held[l][tc] != pc) layer_col(l, tc, pc);
	}
}
static void layer_stream(int l)
{
	if (!shown(l) || !layer_u(l)) return;
	if (!(SC->lay_new >> l & 1)) layer_cols(l);     /* (a new picture's: in the next blank, shell_wait_frame) */
}
static void draw_layer(int l, const struct scene_screen *s)   /* the picture streamed in (none: blank) */
{
	volatile uint32_t *m = (volatile uint32_t *)(l ? CPS2_SCROLL3 : CPS2_SCROLL2);   /* (a cell: code and attribute
	                                                                                * in one long) */
	if (!s) for (unsigned i = 0; i < 64 * 64; i++) m[i] = 0;
	for (unsigned c = 0; c < 64; c++) SC->col_held[l][c] = 0xff;
	SC->col_x[l] = 0xffff;
	SC->drawn[l] = s;
	/* a picture's cells written in the vertical blank its palettes are copied in (shell_wait_frame), as the SNES's
	 * NMI sends a screen's map and CGRAM together: written now, they showed with the palettes there were till then,
	 * a frame or two on a busy frame (scene 4's clouds: black squares over the gradient for two frames) */
	if (s) SC->lay_new |= (uint8_t)(1u << l);
}
/* what each layer shows: BG1 / BG2 when the main screen has them ($212C); BG2 as the blend variant while colour math
 * adds the sub screen to it ($2130 bit 1, $2131 bit 1, not subtracting) and the sub screen has BG1 ($212D bit 0: op
 * $99 sets the main screen and the colour math a pass before the effect $99 puts BG1 there; that frame the SNES adds
 * the sub screen's backdrop, black: BG2 as it was) */
static void layers(void)
{
	if (SC->crawl) { SC->cg_dirty = 1; return; }
	const struct scene_screen *s = SC->screen;
	int blend = SC->bscreen && (SC->cgwsel & 0x02) && (SC->cgadsub & 0x82) == 0x02 && (SC->ts & 1);
	const struct scene_screen *want[2] = { SC->tm & 1 ? s : 0, SC->tm & 2 ? (blend ? SC->bscreen : s) : 0 };
	for (int l = 0; l < 2; l++)
		if (want[l] != SC->drawn[l]) draw_layer(l, want[l]);
	SC->cg_dirty = 1;
}
static void screen_on(void)
{
	unsigned n = r16(0x05a4) & 0xff, at = r16(0x05aa);
	if (!n && !at && r16(0x0429) == 1) at = 1;      /* (the intro's CAPCOM, step 0: keyed scene 0 at 1) */
	if (r8(0x1f00) == 0x10) at = r16(0x0429);       /* (the continue: keyed scene 0 at its step, $25: the press and
	                                                 * the wall; $2C, GAME OVER alone, none) */
	SC->crawl = 0;
	SC->screen = screen_of(n, at);
	SC->bscreen = screen_of(n | 0x80, at);
	const struct shell_block *b = SC->bscreen ? block_of(0x1000000u | n << 16 | at) : 0;
	if (!b) SC->bscreen = 0;
	else SC->pairs = b->data;
	SC->drawn[0] = SC->drawn[1] = (const struct scene_screen *)1;   /* (redrawn whatever they were) */
	layers();
}
/* the colour window's gradient ($EC:60F1: HDMA channel 6 writes $2132 per line from a table in the cart; colour
 * math adds that fixed colour to the backdrop between window 2's edges ($2125 = $C3: the colour window is window 2
 * inverted, $2130 = $20: no colour math inside it), on every line: the table's lines 47-142 are the ones not black,
 * a row more than scene 2's rectangle (from line 48), where window 1 shows the backdrop): its runs of one colour,
 * drawn as bars of sprites under the BGs, over window 1's mask outside its rectangle (sprites()) */
static void gradient(void)
{
	const uint8_t *h = SC->hdma6;
	uint32_t t = (uint32_t)h[4] << 16 | h[3] << 8 | h[2];
	unsigned r = 0, g = 0, b = 0, line = 0;
	if (h[0] != 0 || h[1] != 0x32) not_ported(0xec60f1);   /* (only mode 0 to $2132) */
	while (line < 224) {
		unsigned n = cart8(t++);
		if (!n) break;
		unsigned rep = n & 0x80;
		n &= 0x7f;
		for (unsigned k = 0; k < n && line < 224; k++, line++) {
			if (!k || rep) {
				unsigned v = cart8(t);
				if (rep) t++;
				if (v & 0x20) r = v & 31;
				if (v & 0x40) g = v & 31;
				if (v & 0x80) b = v & 31;
			}
			SC->line_rgb[line] = (uint16_t)(r | g << 5 | b << 10);
		}
		if (!rep) t++;
	}
	for (; line < 224; line++) SC->line_rgb[line] = 0;
	SC->gx0 = SC->w2l; SC->gx1 = SC->w2r;
	SC->nband = 0;
	SC->bands++;
	for (unsigned y = 0; y < 224 && SC->nband < 24; ) {   /* (a table's line n is row n: win_row) */
		unsigned e = y + 1;
		while (e < 224 && SC->line_rgb[e] == SC->line_rgb[y]) e++;
		if (SC->line_rgb[y]) { SC->band_y[SC->nband] = (uint8_t)y; SC->band_h[SC->nband++] = (uint8_t)(e - y); }
		y = e;
	}
	SC->cg_dirty = 1;
}
static void crawl_start(void);
static void fixed_colour(unsigned v)                /* a $2132 write: the channels its bits 5-7 name */
{
	for (unsigned c = 0; c < 3; c++)
		if (v & 0x20u << c && SC->fix[c] != (v & 31)) { SC->fix[c] = (uint8_t)(v & 31); SC->cg_dirty = 1; }
}
void shell_ppu(unsigned reg, unsigned v)
{
	if (reg == 0x2105) { SC->mode7 = (uint8_t)((v & 7) == 7); return; }
	if (reg == 0x2132) { fixed_colour(v); return; }
	if (SC->mode7 && (reg == 0x420c || (reg >= 0x4300 && reg < 0x4380))) return;   /* (the crawl's HDMA: its matrix
	                                                                                 * and colour math, drawn here) */
	if (reg == 0x420c || reg == 0x212e || reg == 0x2101 || reg == 0x212c) SC->spr_dirty = 1;
	if (reg >= 0x4360 && reg <= 0x436a) { SC->hdma6[reg - 0x4360] = (uint8_t)v; return; }
	if (reg == 0x420c) {                            /* the HDMA channels: 4-5 window 1, 6 the gradient, 7 with 5
		                                                 * the effect $97's closing windows */
		unsigned on = v >> 6 & 1;
		if (on && !SC->grad_on) gradient();
		SC->grad_on = (uint8_t)on;
		SC->win_on = (uint8_t)((v & 0x30) != 0);   /* (its rectangle from the tables: $00-$06 are scratch by
		                                             * then at the effect $97's write) */
		return;
	}
	if (reg == 0x212e) { SC->tmw = (uint8_t)v; return; }   /* the layers window 1 masks outside it */
	if (reg == 0x2128) { SC->w2l = (uint8_t)v; return; }
	if (reg == 0x2129) { SC->w2r = (uint8_t)v; return; }
	if (reg == 0x2109) {                            /* BG3's map: a new one, the text cleared */
		unsigned base = (v & 0xfc) << 8, rows = v & 2 ? 64 : 32;
		if (base != SC->bg3_map || rows != SC->bg3_rows) {
			SC->bg3_map = (uint16_t)base; SC->bg3_rows = (uint16_t)rows;
			text_clear_all();
		}
		return;
	}
	if (reg == 0x210c) { SC->bg3_chr = (uint16_t)((v & 0x0f) << 12); return; }
	if (reg >= 0x4340 && reg <= 0x4353 && (reg & 0x0f) < 4) { SC->hd[reg >> 4 & 1][reg & 3] = (uint8_t)v; return; }
	if (reg == 0x2101) { SC->obsel = (uint8_t)v; return; }
	if (reg == 0x212c || reg == 0x212d || reg == 0x2130 || reg == 0x2131) {
		if (reg == 0x212c) SC->tm = (uint8_t)v;
		else if (reg == 0x212d) SC->ts = (uint8_t)v;
		else if (reg == 0x2130) SC->cgwsel = (uint8_t)v;
		else SC->cgadsub = (uint8_t)v;
		if (!SC->blank) layers();               /* (while blank the next screen-on draws them) */
		return;
	}
	if (reg != 0x2100) return;                      /* (the modes, maps and DMA registers: the converted art's) */
	if (SC->blank && !(v & 0x80)) { if (SC->mode7) crawl_start(); else screen_on(); }
	shell_brightness(v);
}
void shell_brightness(unsigned v)                   /* (the loop sends it every frame: dirty on a change) */
{
	unsigned bl = v >> 7 & 1, br = v & 15;
	if (bl == SC->blank && br == SC->bright) return;
	SC->blank = (uint16_t)bl;
	SC->bright = (uint16_t)br;
	SC->cg_dirty = 1;
}
void shell_scroll(void)                             /* $0404-$0418: BG1-3's scrolls (x, then y at +$10; the
                                                    * SNES's first row shows a BG's line y + 1, its sprites' y as is) */
{
	{                                               /* ($EC:03DB: $2132 = $E0, then $043F) */
		unsigned v = r8(0x043f);
		for (unsigned c = 0; c < 3; c++) {
			unsigned f = v & 0x20u << c ? v & 31 : 0;
			if (SC->fix[c] != f) { SC->fix[c] = (uint8_t)f; SC->cg_dirty = 1; }
		}
	}
	if (SC->crawl) cps2_scroll(2, 0, 0);            /* (the key frames are the screen's rows, widened) */
	else {
		layer_stream(0);
		cps2_scroll(2, shown(0) ? (int)SC->col_u[0] & 1023 : 0,
		            (r16(0x0414) + 1) & 1023);
	}
	layer_stream(1);
	cps2_scroll(3, shown(1) ? (int)SC->col_u[1] & 2047 : 0, (r16(0x0416) + 1) & 1023);
	cps2_scroll(1, r16(0x0408) & 511, (r16(0x0418) + 1) & 511);   /* (the text 1:1: its rows placed, text_cell) */
}
static unsigned obj_code_of(uint32_t src)           /* the sprite tile for the 8x8 at src (binary search) */
{
	unsigned lo = 0, hi = SCENE_OBJS;
	while (lo < hi) {
		unsigned m = (lo + hi) >> 1;
		if (scene_obj_src[m] < src) lo = m + 1; else hi = m;
	}
	return lo < SCENE_OBJS && scene_obj_src[lo] == src ? SC_OBJ + lo : 0;
}
static unsigned obj_base(void) { return (SC->obsel & 7) << 13; }   /* the sprites' tiles ($2101) */
/* the OBJ tile of an entry at tile t, dx / dy 8x8s on (its row wraps within 16 tiles, its rows within the page) */
static unsigned tile_at(unsigned t, unsigned dx, unsigned dy) { return (t & 0x100) | ((t + 16 * dy) & 0xf0) | ((t + dx) & 0x0f); }
/* an entry's 8x8s as one of the frames' entries made whole at build time: binary search of the w x w codes from t
 * (as k of SC_OBJ + k) in the sorted table (n rows of w * w); its row, or -1 */
static int entry_whole(unsigned t, unsigned w, const uint16_t *tab, unsigned n)
{
	uint16_t key[16];
	unsigned sh = w == 2 ? 2 : 4, m = 1u << sh;     /* (a row's words: 4 or 16) */
	for (unsigned dy = 0, i = 0; dy < w; dy++)
		for (unsigned dx = 0; dx < w; dx++, i++) {
			unsigned c = SC->obj_code[tile_at(t, dx, dy)];
			if (!c) return -1;
			key[i] = (uint16_t)(c - SC_OBJ);
		}
	unsigned lo = 0, hi = n;
	while (lo < hi) {
		unsigned mid = (lo + hi) >> 1, i = 0;
		const uint16_t *r = tab + (mid << sh);
		while (i < m && r[i] == key[i]) i++;
		if (i == m) return (int)mid;
		if (r[i] < key[i]) lo = mid + 1; else hi = mid;
	}
	return -1;
}
static inline __attribute__((always_inline)) unsigned row_of(unsigned t, unsigned dy) { return (t >> 4 & 0x10) | ((t >> 4) + dy & 0x0f); }   /* (in the page) */
static __attribute__((noinline)) unsigned e16_find(unsigned t)
{
	int j = entry_whole(t, 2, &scene_e16[0][0], SCENE_E16);
	SC->e16s[t] = SC->stamp;
	return SC->e16[t] = (uint16_t)(j < 0 ? 0 : SC_E16 + (unsigned)j / 8 * 16 + (unsigned)j % 8 * 2);
}
static __attribute__((noinline)) unsigned e32_find(unsigned t)
{
	int j = entry_whole(t, 4, &scene_e32[0][0], SCENE_E32);
	SC->e32s[t] = SC->stamp;
	return SC->e32[t] = (uint16_t)(j < 0 ? 0 : SC_E32 + (unsigned)j / 5 * 32 + (unsigned)j % 5 * 3);
}
static inline __attribute__((always_inline)) unsigned e16_code(unsigned t)   /* (looked up again when a row it spans
                                                                              * changed since) */
{
	unsigned s = SC->e16s[t];
	if (s < SC->row_st[row_of(t, 0)] || s < SC->row_st[row_of(t, 1)]) return e16_find(t);
	return SC->e16[t];
}
static inline __attribute__((always_inline)) unsigned e32_code(unsigned t)
{
	unsigned s = SC->e32s[t];
	if (s < SC->row_st[row_of(t, 0)] || s < SC->row_st[row_of(t, 1)] || s < SC->row_st[row_of(t, 2)]
	    || s < SC->row_st[row_of(t, 3)]) return e32_find(t);
	return SC->e32[t];
}
static void obj_changed(unsigned t, unsigned c)     /* OBJ tile t now shows code c (0 none) */
{
	SC->row_n[t >> 4] = (uint8_t)(SC->row_n[t >> 4] + (c != 0) - (SC->obj_code[t] != 0));
	SC->obj_code[t] = (uint16_t)c;
	SC->spr_dirty = 1;
	if (SC->stamp == 0xffff) {                      /* (the stamps wrap: every look-up made again) */
		for (unsigned i = 0; i < 512; i++) SC->e16s[i] = SC->e32s[i] = 0;
		for (unsigned i = 0; i < 32; i++) SC->row_st[i] = 1;
		SC->stamp = 1;
	}
	SC->row_st[t >> 4] = ++SC->stamp;
}
void shell_vram_dma(unsigned v, uint32_t src, unsigned n)
{
	if (src == 0x7e2000 && (SC->unp7e == 0xef3a2a || SC->unp7e == 0xedba31)) {   /* a font (BG3's tiles) */
		SC->font_v = (uint16_t)v;
		SC->font_code = (uint16_t)(SC->unp7e == 0xef3a2a ? S1_SFONT : S1_EFONT);
		return;
	}
	if (in_bg3(v) && (src >> 16 & 0x40) == 0 && (src & 0xffff) < 0x2000) {   /* BG3's map words from work RAM (the
		                                                                      * continue's numbers, $EC:18FB) */
		for (unsigned i = 0; i + 1 < n && in_bg3(v + i / 2); i += 2)
			text_cell(v + i / 2, r16((src + i) & 0x1fff));
		return;
	}
	unsigned ob = obj_base();
	if (v < ob || v >= ob + 0x2000) return;          /* the pictures, BG3's map: converted / words */
	if (SC->unp7e == 0xecb800 && src >= 0x7e2000 && src < 0x7f0000) src = src - 0x7e0000 + 0x7c0000;   /* (the
	                                                 * continue's set at set 0's place: its keys, scene_assets) */
	if (SC->crawl_font && src >= 0x7f4000 && src < 0x7fc000) src = src - 0x7f4000 + 0x7d0000;   /* (the crawl's
	                                                                                    * letters: scene_assets) */
	unsigned c = 0;
	for (unsigned i = 0; i < n / 32; i++) {
		unsigned t = ((v - ob) >> 4) + i;
		if (t >= 512) continue;
		uint32_t a = src + 32 * i;                     /* (a piece's tiles run on in the sorted sources: the next
		                                                * one first) */
		if (!(c && c + 1 - SC_OBJ < SCENE_OBJS && scene_obj_src[c + 1 - SC_OBJ] == a && ++c)) c = obj_code_of(a);
		if (SC->obj_code[t] != c) {                    /* (a new frame: the list again, the entries looked up again) */
			obj_changed(t, c);
		}
	}
}
void shell_cgram_dma(unsigned i, uint32_t src, unsigned n)
{
	unsigned bank = src >> 16;                      /* (bank $EB is not in the program's, $EE past $0100 neither: their
	                                                 * palettes from blocks) */
	const struct shell_block *eb = bank == 0xeb || (bank == 0xee && (src & 0xffff) >= 0x0100) ? block_of(bank << 16) : 0;
	unsigned left = 0;
	const uint8_t *p = eb ? 0 : shell_span(src, &left);   /* (the colours in one place: read straight) */
	if (!p || left < n) p = 0;
	for (unsigned k = 0; k + 1 < n; k += 2) {
		uint32_t a = src + k;
		unsigned lo, hi;
		if (p) { lo = p[k]; hi = p[k + 1]; }
		else {
			lo = eb ? block8(eb, a & 0xffff) : sl8(a);
			hi = eb ? block8(eb, (a + 1) & 0xffff) : sl8(a + 1);
		}
		SC->cg[(i + k / 2) & 0xff] = (uint16_t)(lo | hi << 8);
		SC->cg_lines |= (uint16_t)line_bit((i + k / 2) & 0xff);
	}
	if (SC->joy && (i & 0xff) >= 0xc0) SC->spr_dirty = 1;   /* (the continue: the clothes by the line's palette) */
}
/* a BG3 map word (its map: 32 columns, 32 or 64 rows) on scroll1: its tile in the font the shell sent (the
 * scenes' $EF:3A2A at $7000, the ending's $ED:BA31 at $6800 / $4800), 1:1 (the ruling "text 1:1"), each row placed
 * where the widened layout puts it: its text centred where the widened text's centre would be (CPS x 1.5 m for a
 * text centred at SNES x m: row_off cells right of the SNES's place), a dialogue box's rows by the box as a whole
 * (its left column and longest line, from the script when it starts: kept while it types), other rows by what they
 * hold (text_layout, after the frame's writes) */
static int in_bg3(unsigned v) { return SC->bg3_rows && v - SC->bg3_map < SC->bg3_rows * 32u; }
static uint32_t text_word(unsigned w)               /* a map word's scroll1 cell (code << 16 | attribute) */
{
	unsigned k = (SC->bg3_chr + (w & 0x3ff) * 8 - SC->font_v) & 0xffff;
	if (!(w & 0x3ff) || !SC->font_code || k >= 256 * 8) return 0;
	return (uint32_t)(SC->font_code + k / 8) << 16 | ((16 + (w >> 10 & 7)) | (w >> 14 & 1) << 5 | (w >> 15 & 1) << 6);
}
static volatile uint32_t *s1_row(unsigned row) { return (volatile uint32_t *)CPS2_SCROLL1 + cps2_s1_off(0, (int)row); }
static void text_row(unsigned row)                  /* the row's 32 cells at its offset, the rest of scroll1's row
                                                    * clear */
{
	volatile uint32_t *m = s1_row(row);
	const uint16_t *w = SC->bg3w + 32 * row;
	unsigned o = (unsigned)SC->row_off[row];
	for (unsigned c = 0; c < 64; c++) m[c << 5] = 0;   /* (a column on: 32 cells, cps2_s1_off) */
	for (unsigned c = 0; c < 32; c++) if (w[c]) m[((c + o) & 63) << 5] = text_word(w[c]);
}
/* a dialogue box starting (its first letter at its origin $0466): its lines from the script ($0460 on, to the end
 * or a box clear: shell_091b's codes), its rows' offset round(c0 / 2 + n / 4) cells (c0 its left column, n its
 * longest line's letters: the widened box's centre 12 c0 + 6 n, the 1:1 one's 8 c0 + 4 n) */
static void text_box(unsigned row0)
{
	unsigned x = r16(0x0460), n = 0, len = 0, lines = 1;
	for (unsigned guard = 0; guard < 2048; guard++) {
		unsigned c = r7f(x);
		if (!c) break;
		if (c != 0xff) { len++; x++; continue; }
		c = r7f(x + 1);
		if (c == 0x08) { if (len > n) n = len; len = 0; lines++; x += 2; }
		else if (c == 0x09 || c == 0x0b) x += 3;
		else if (c == 0x0a) break;
		else x += 2;
	}
	if (len > n) n = len;
	unsigned c0 = r16(0x0466) & 31, off = (2 * c0 + n + 2) / 4;
	for (unsigned r = row0; r < row0 + 2 * lines && r < 64; r++) {
		SC->row_fix[r] = 1;
		if (SC->row_off[r] != (int8_t)off) { SC->row_off[r] = (int8_t)off; text_row(r); }
	}
}
static void text_cell(unsigned v, unsigned w)
{
	unsigned row = (v - SC->bg3_map) >> 5 & 63, col = v & 31;
	if ((r16(0x045c) & 0x8000) && v == r16(0x0466) && w) text_box(row);   /* (the printer's first letter) */
	SC->bg3w[32 * row + col] = (uint16_t)w;
	s1_row(row)[((col + (unsigned)SC->row_off[row]) & 63) << 5] = text_word(w);
	if (!SC->row_fix[row]) SC->text_dirty[row >> 5] |= 1u << (row & 31);
}
static unsigned row_ext(unsigned row, unsigned *c0, unsigned *c1)   /* a row's text: its cells [c0, c1); 0: none */
{
	const uint16_t *w = SC->bg3w + 32 * row;
	unsigned a = 32, e = 0;
	for (unsigned c = 0; c < 32; c++) if (w[c] & 0x3ff) { if (c < a) a = c; e = c + 1; }
	if (e) { if (a < *c0) *c0 = a; if (e > *c1) *c1 = e; }
	return e != 0;
}
static void text_layout(void)                       /* the rows written this frame, not a box's: each run of rows
                                                    * with text (a tall font's halves, a block of lines) centred by
                                                    * its extent as one (round((c0 + c1) / 4) cells for its middle) */
{
	for (unsigned row = 0; row < 64; row++) {
		if (!(SC->text_dirty[row >> 5] >> (row & 31) & 1)) continue;   /* (no __builtin_ctz: libgcc's is the
		                                                                 * 68020's bfffo) */
		unsigned c0 = 32, c1 = 0, r0 = row, r1 = row + 1;
		if (!row_ext(row, &c0, &c1)) { SC->row_off[row] = 8; text_row(row); continue; }
		while (r0 > 0 && !SC->row_fix[r0 - 1] && row_ext(r0 - 1, &c0, &c1)) r0--;
		while (r1 < 64 && !SC->row_fix[r1] && row_ext(r1, &c0, &c1)) r1++;
		int off = (int)(c0 + c1 + 2) / 4;
		for (unsigned r = r0; r < r1; r++) {
			if (SC->row_off[r] != off) { SC->row_off[r] = (int8_t)off; text_row(r); }
			SC->text_dirty[r >> 5] &= ~(1u << (r & 31));
		}
	}
	SC->text_dirty[0] = SC->text_dirty[1] = 0;
}
static void text_clear_all(void)                    /* scroll1's text cleared, the rows' offsets back to the
                                                    * middle's */
{
	for (unsigned i = 0; i < 64 * 64; i++) ((volatile uint32_t *)CPS2_SCROLL1)[i] = 0;
	for (unsigned i = 0; i < 64 * 32; i++) SC->bg3w[i] = 0;
	for (unsigned r = 0; r < 64; r++) { SC->row_off[r] = 8; SC->row_fix[r] = 0; }
	SC->text_dirty[0] = SC->text_dirty[1] = 0;
}
void shell_vram_word(unsigned v, unsigned w)
{
	if (in_bg3(v)) text_cell(v, w);
}
void shell_vram_fill(unsigned v, unsigned n)       /* (by ranges: BG3's map words cleared, then the OBJ tiles with a
                                                    * word cleared outside it) */
{
	unsigned ob = obj_base(), words = n / 2;
	unsigned m0 = SC->bg3_map, m1 = SC->bg3_rows ? m0 + SC->bg3_rows * 32u : m0;
	for (unsigned i = 0; i < words; ) {
		unsigned a = (v + i) & 0x7fff, run = words - i;
		if (run > 0x8000 - a) run = 0x8000 - a;     /* (up to the address's wrap) */
		unsigned e = a + run;
		for (unsigned w = a > m0 ? a : m0; w < e && w < m1; w++) {   /* (a cell cleared: text_cell's of 0) */
			unsigned row = (w - m0) >> 5 & 63;
			SC->bg3w[32 * row + (w & 31)] = 0;
			s1_row(row)[(((w & 31) + (unsigned)SC->row_off[row]) & 63) << 5] = 0;
			SC->row_fix[row] = 0;                   /* (a box's rows cleared: laid out again by what they get) */
		}
		if (e > ob && a < ob + 0x2000) {
			unsigned lo = a > ob ? a : ob, hi = e < ob + 0x2000 ? e : ob + 0x2000;
			for (unsigned t = (lo - ob) >> 4; t <= (hi - 1 - ob) >> 4; t++) {
				if (!SC->obj_code[t]) continue;
				unsigned w0 = ob + 16 * t, w1 = w0 + 16;   /* (its words filled: one outside BG3's map clears it) */
				if (w0 < lo) w0 = lo;
				if (w1 > hi) w1 = hi;
				if (w0 >= m0 && w1 <= m1) continue;
				obj_changed(t, 0);
			}
		}
		i += run;
	}
}
unsigned shell_vram_read(unsigned v) { (void)v; return 0; }   /* (op $96's mirror: the converted screens have it) */
void shell_vram_byte(unsigned v, unsigned b, int hi) { (void)v; (void)b; (void)hi; }   /* (the crawl's plane: key
                                                                                        * frames) */
void shell_cgram_fill(unsigned i, unsigned n)
{
	for (unsigned k = 0; k + 1 < n; k += 2) SC->cg[(i + k / 2) & 0xff] = 0;
	SC->cg_dirty = 1;
}
unsigned shell_joy(unsigned x)                      /* $4218 + x: pad 1 low, high, pad 2 low, high */
{
	if (SC->nopads) return 0;                       /* (the attract's intro: the platform's coin and Start) */
	unsigned w = SC->joy ? SC->joy(x >> 1 & 1) : pad_snes(x >> 1 & 1);
	return x & 1 ? w >> 8 & 0xff : w & 0xff;
}

/* ---------------------------------------------------------------- the frame */
/* window 1's mask (the SNES hides the layers $212E names outside the rectangle; the shell's windows invert window 1):
 * black sprites over the screen outside it, at priority 4 (over the BGs, under scroll1's text); its edges on the
 * widened grid (wx), each run of black a block sprite placed to end or start at its edge (CPS screen x from here on;
 * the list's x is 64 more) */
static volatile uint16_t *black(volatile uint16_t *o, int x, int y, unsigned h)
{
	if (o >= cps2_obj_end) return o;
	o[0] = (uint16_t)(((x + 64) & 0x3ff) | 0x8000);
	o[1] = (uint16_t)((y + 16) & 0x3ff);
	o[2] = (uint16_t)(SC_BAR + h - 1);
	o[3] = 31;
	return o + 4;
}
/* the windows' and the gradient's HDMA: a table's line n is the picture's row n (the first transfer, in scanline
 * 0's H-blank, holds for the first row shown, scanline 1: Mesen's shots of the ending's windows, rows [y0, y1); the
 * BGs' first row is their line y + 1 all the same, shell_scroll) (a window's x right edge inclusive) */
static unsigned win_row(unsigned scanline) { return scanline < 224 ? scanline : 224; }
/* window 1 from its HDMA tables in work RAM (channel 4: the left edges to $2126, channel 5: the right edges to $2127;
 * mode 0: a count n then an edge, n < $80 one edge for n lines, from $80 n - $80 lines of their own edges; 0 ends):
 * the scanlines where left <= right, the rectangle they make (the shell's: $EC:5FE5's from $84 / $85, the effect
 * $97's ($EC:794A) closing a line at a time from the top and the bottom by channel 5's table $0576); 1 when it moved */
struct wrun { unsigned a, n, rep, e; };            /* (a table's place, its run's lines left, repeat, the edge) */
static void wrun_next(struct wrun *w)
{
	unsigned n = r8(w->a);
	if (!n) { w->n = 0x200; w->rep = 0; return; }   /* (the end: the last edge stays) */
	w->rep = n & 0x80;
	w->n = n & 0x7f ? n & 0x7f : 0x80;
	w->e = r8(w->a + 1);
	w->a += 2;                                      /* (a repeat's next lines: their own bytes on) */
}
static int window_rect(void)
{
	struct wrun w[2];
	for (int c = 0; c < 2; c++) { w[c].a = SC->hd[c][2] | SC->hd[c][3] << 8; w[c].e = c ? 0 : 0xff; wrun_next(&w[c]); }
	unsigned s = 0, s0 = 0, s1 = 0, x0 = 0, x1 = 0, open = 0;
	while (s < 225) {
		unsigned n0 = w[0].rep ? 1 : w[0].n, n1 = w[1].rep ? 1 : w[1].n, n = n0 < n1 ? n0 : n1;   /* (a repeat: a
		                                                                                     * line at a time) */
		if (n > 225 - s) n = 225 - s;
		if (w[0].e <= w[1].e) {                     /* (open: left <= right) */
			if (!open) { s0 = s; x0 = w[0].e; x1 = w[1].e; open = 1; }
			if (w[0].e > x0) x0 = w[0].e;
			if (w[1].e < x1) x1 = w[1].e;
			s1 = s + n;
		}
		s += n;
		for (int c = 0; c < 2; c++) {
			if (w[c].n >= 0x200) continue;
			w[c].n -= n;
			if (w[c].rep && w[c].n) { w[c].e = r8(w[c].a); w[c].a++; }   /* (a line's own edge) */
			if (!w[c].n) wrun_next(&w[c]);
		}
	}
	if (!open || x1 < x0) s0 = s1 = x0 = x1 = 0;    /* (shut: every row outside it) */
	if (s0 > 255) s0 = 255;
	if (s1 > 255) s1 = 255;
	int moved = SC->wx0 != x0 || SC->wx1 != x1 || SC->wy0 != s0 || SC->wy1 != s1;
	SC->wx0 = (uint8_t)x0; SC->wx1 = (uint8_t)x1; SC->wy0 = (uint8_t)s0; SC->wy1 = (uint8_t)s1;
	return moved;
}
/* n black 16-pixel columns of h rows from (x, y): one block sprite of the bars' rows (SC_ROWS) */
static volatile uint16_t *blacks(volatile uint16_t *o, int x, int y, unsigned h, unsigned n)
{
	if (o >= cps2_obj_end) return o;
	o[0] = (uint16_t)(((x + 64) & 0x3ff) | 0x8000);
	o[1] = (uint16_t)((y + 16) & 0x3ff);
	o[2] = (uint16_t)(SC_ROWS + 16 * (h - 1));
	o[3] = (uint16_t)(31 | (n - 1) << 8);
	return o + 4;
}
static volatile uint16_t *black_rect(volatile uint16_t *o, int x, int y, unsigned n, unsigned h)   /* n columns,
                                                                                                 * h rows */
{
	for (; h; ) {
		unsigned hh = h > 16 ? 16 : h;
		for (unsigned k = 0; k < n; k += 16) o = blacks(o, x + 16 * (int)k, y, hh, n - k > 16 ? 16 : n - k);
		y += (int)hh; h -= hh;
	}
	return o;
}
/* black over CPS x [x0, x1) in rows [y, y + h): from x0 when `from_left`, else ending at x1 (the side that is a
 * window's edge exact, the other past it) */
static volatile uint16_t *black_span(volatile uint16_t *o, int x0, int x1, int y, unsigned h, int from_left)
{
	if (x1 <= x0 || !h) return o;
	unsigned n = (unsigned)(x1 - x0 + 15) / 16;
	return black_rect(o, from_left ? x0 : x1 - 16 * (int)n, y, n, h);
}
/* the backdrop: black but where colour math adds the fixed colour to it ($2131 bit 5): then the whole screen in its
 * colour (sprite palette 31's pen 0), under every layer (priority 1, as the gradient's bars) */
static int bd_on(void)
{
	return (SC->cgadsub & 0xa0) == 0x20 && !(SC->cgwsel & 0x02) && (SC->fix[0] | SC->fix[1] | SC->fix[2]);
}
static volatile uint16_t *bd_fill(volatile uint16_t *o)
{
	for (int y = 0; y < 224 && o < cps2_obj_end; y += 16)
		for (int x = 0; x < 384 && o < cps2_obj_end; x += 256) {
			o[0] = (uint16_t)(((x + 64) & 0x3ff) | 1 << 13);
			o[1] = (uint16_t)((y + 16) & 0x3ff);
			o[2] = (uint16_t)(SC_ROWS + 16 * 15);
			o[3] = (uint16_t)(31 | 15 << 8);
			o += 4;
		}
	return o;
}
static volatile uint16_t *window_mask(volatile uint16_t *o)
{
	unsigned y0 = win_row(SC->wy0), y1 = win_row(SC->wy1);
	int x0 = wx(SC->wx0), x1 = wx(SC->wx1 + 1);    /* (its columns [wx0, wx1] widened) */
	if (y1 < y0) y1 = y0;
	o = black_span(o, 0, 384, 0, y0, 1);            /* (the rows above and below it, then each side of it) */
	o = black_span(o, 0, 384, (int)y1, 224 - y1, 1);
	o = black_span(o, 0, x0, (int)y0, y1 - y0, 0);
	o = black_span(o, x1, 384, (int)y0, y1 - y0, 1);
	return o;
}
/* the gradient's runs in rows [r0, r1) at a priority: each 16 rows across one block sprite */
static volatile uint16_t *bars(volatile uint16_t *o, unsigned r0, unsigned r1, unsigned prio)
{
	if (SC->gx0 > SC->gx1) return o;
	int x0 = wx(SC->gx0), x1 = wx(SC->gx1 + 1);    /* (window 2's columns [gx0, gx1] widened: blocks of 16 tiles
	                                                 * from x0, the last one ending at x1) */
	for (unsigned b = 0; b < SC->nband; b++) {
		unsigned y = win_row(SC->band_y[b]), e = y + SC->band_h[b];
		if (y < r0) y = r0;
		if (e > r1) e = r1;
		for (; y < e && o < cps2_obj_end; ) {
			unsigned hh = e - y > 16 ? 16 : e - y;
			for (int x = x0; x < x1 && o < cps2_obj_end; ) {
				unsigned n = (unsigned)(x1 - x) / 16;  /* (whole tiles from x; the rest one tile ending at x1) */
				int at = x;
				if (n > 16) n = 16;
				if (!n) { n = 1; if (x1 - 16 >= x0) at = x1 - 16; }
				o[0] = (uint16_t)(((at + 64) & 0x3ff) | prio << 13);
				o[1] = (uint16_t)((y + 16) & 0x3ff);
				o[2] = (uint16_t)(SC_ROWS + 16 * (hh - 1));
				o[3] = (uint16_t)((8 + b) | (n - 1) << 8);
				o += 4;
				x = at + 16 * (int)n;
			}
			y += hh;
		}
	}
	return o;
}
/* the shell's OAM ($0100: 4 bytes an entry, x, y, tile, attribute; $0300 the high bits) as sprites: each 16x16
 * entry is four of the shell's 8x8 tiles, each drawn as a 16x16 sprite tile holding it at its top left */
static int cut_of(unsigned code)                    /* a shell 8x8's cut tiles (SC_CUT + 14 j), -1: none */
{
	unsigned i = code - SC_OBJ, lo = 0, hi = SCENE_CUTS;
	while (lo < hi) { unsigned m = (lo + hi) >> 1; if (scene_obj_cut[m] < i) lo = m + 1; else hi = m; }
	return lo < SCENE_CUTS && scene_obj_cut[lo] == i ? (int)lo : -1;
}
/* (the speed pass 6) the crawl's list in 68000: in the crawl, with no window clipping the sprites and no entry shown
 * flipped (always, in the intro), sprites()'s two loops below as one pass over the OAM (each entry's line, the lines'
 * edges; an entry's line by a map of the lines' y: a byte per y, good when it names a line of that y) and one over the
 * entries it kept, from the last (the letters by rows, as the C's crawl path makes them). The C's loops took ~740 per
 * mille in a frame the lines rise (every third), the frame over a blank in the crawl since the speed pass 5's calling
 * convention. Returns the list's end, or 0 (an entry shown flipped: the C's loops make the list). CRAWL_TEST builds
 * check it against the C in every list made. */
#if !defined(CRAWL_C) && defined(__mc68000__)
#define CRAWL_ASM 1
_Static_assert(__builtin_offsetof(struct crawl_tmp, map) == 0, "crawl_list's map first (its base after the first pass)");
#define CRAWL_TMP ((struct crawl_tmp *)0xFFF172)
_Static_assert(0xFFF172 + sizeof(struct crawl_tmp) <= 0xFFF7C0, "crawl_list's scratch past the free page");
static __attribute__((noinline)) volatile uint16_t *crawl_list(volatile uint16_t *o, const uint8_t *szs)
{
	struct crawl_tmp *tmp = CRAWL_TMP;
	tmp->rec[3] = 0;
	register volatile uint16_t *ra0 __asm__("a0") = o;
	register volatile uint16_t *ra1 __asm__("a1") = cps2_obj_end;
	register struct crawl_tmp *ra2 __asm__("a2") = tmp;
	register uint8_t *ra3 __asm__("a3") = ram;
	register unsigned rd6 __asm__("d6") = szs[0] | (unsigned)szs[1] << 8;
	__asm__ volatile(
		"	move.l %%a0,%c[to](%%a2)\n"
		"	move.l %%a1,%c[te](%%a2)\n"
		"	move.l %%a3,%c[tr](%%a2)\n"
		"	lea 0x100(%%a3),%%a0\n"              /* the OAM ($0100: x | y << 8, the tile and attribute) */
		"	lea 0x300(%%a3),%%a1\n"              /* its high bits ($0300: a word 8 entries, 2 bits each) */
		"	lea %c[ty](%%a2),%%a4\n"
		"	lea %c[tx](%%a2),%%a5\n"
		"	lea %c[tm](%%a2),%%a3\n"
		"	lea %c[tc]+8(%%a2),%%a2\n"
		"	moveq #0,%%d7\n"                     /* the lines */
		"	moveq #0,%%d5\n"                     /* the entry */
		"	move.w (%%a1)+,%%d4\n"
		"1:	move.w (%%a0)+,%%d0\n"
		"	move.w (%%a0)+,%%d1\n"
		"	cmp.w #0xe000,%%d0\n"
		"	jcc 9f\n"                            /* (hidden) */
		"	move.w %%d1,%%d2\n"
		"	and.w #0xc000,%%d2\n"
		"	jne 30f\n"                           /* (flipped: the C) */
		"	move.w %%d1,2(%%a2)\n"
		"	moveq #0,%%d2\n"
		"	move.b %%d0,%%d2\n"
		"	btst #0,%%d4\n"
		"	jeq 2f\n"
		"	sub.w #256,%%d2\n"
		"2:	lsr.w #8,%%d0\n"
		"	move.w %%d2,(%%a2)\n"
		"	move.w %%d0,4(%%a2)\n"
		"	move.w %%d6,%%d1\n"                  /* the size: szs[hi >> 1 & 1] */
		"	btst #1,%%d4\n"
		"	jeq 3f\n"
		"	lsr.w #8,%%d1\n"
		"3:	and.w #0xff,%%d1\n"
		"	move.b %%d1,7(%%a2)\n"
		"	lsl.w #3,%%d1\n"
		"	add.w %%d2,%%d1\n"                   /* (its right edge) */
		"	moveq #0,%%d3\n"
		"	move.b 0(%%a3,%%d0.w),%%d3\n"        /* a line of its y? */
		"	cmp.w %%d7,%%d3\n"
		"	jcc 5f\n"
		"	cmp.b 0(%%a4,%%d3.w),%%d0\n"
		"	jne 5f\n"
		"	move.b %%d3,6(%%a2)\n"
		"	add.w %%d3,%%d3\n"
		"	cmp.w 0(%%a5,%%d3.w),%%d2\n"
		"	jge 4f\n"
		"	move.w %%d2,0(%%a5,%%d3.w)\n"
		"4:	cmp.w 66(%%a5,%%d3.w),%%d1\n"
		"	jle 8f\n"
		"	move.w %%d1,66(%%a5,%%d3.w)\n"
		"	jra 8f\n"
		"5:	moveq #32,%%d3\n"                    /* a new line (32 of them: none) */
		"	cmp.w %%d3,%%d7\n"
		"	jne 6f\n"
		"	move.b %%d3,6(%%a2)\n"
		"	jra 8f\n"
		"6:	move.b %%d7,0(%%a3,%%d0.w)\n"
		"	move.b %%d0,0(%%a4,%%d7.w)\n"
		"	move.b %%d7,6(%%a2)\n"
		"	move.w %%d7,%%d3\n"
		"	add.w %%d3,%%d3\n"
		"	move.w %%d2,0(%%a5,%%d3.w)\n"
		"	move.w %%d1,66(%%a5,%%d3.w)\n"
		"	addq.w #1,%%d7\n"
		"8:	addq.l #8,%%a2\n"
		"9:	lsr.w #2,%%d4\n"
		"	addq.b #1,%%d5\n"
		"	jmi 10f\n"
		"	moveq #7,%%d3\n"
		"	and.b %%d5,%%d3\n"
		"	jne 1b\n"
		"	move.w (%%a1)+,%%d4\n"
		"	jra 1b\n"
		/* each line's place: 64 + (left + right + 2) / 4 (the C's division: toward 0); none: 64 */
		"10:	moveq #0,%%d3\n"
		"	add.w %%d7,%%d7\n"
		"	jra 12f\n"
		"11:	move.w 0(%%a5,%%d3.w),%%d0\n"
		"	add.w 66(%%a5,%%d3.w),%%d0\n"
		"	addq.w #2,%%d0\n"
		"	jpl 13f\n"
		"	addq.w #3,%%d0\n"
		"13:	asr.w #2,%%d0\n"
		"	add.w #64,%%d0\n"
		"	move.w %%d0,0(%%a5,%%d3.w)\n"
		"	addq.w #2,%%d3\n"
		"12:	cmp.w %%d7,%%d3\n"
		"	jlt 11b\n"
		"	move.w #64,64(%%a5)\n"
		/* each entry's x: its line's place added, the list's 10 bits, priority 4 (0x8000: over the plane) */
		"	lea %c[tc]+8(%%a3),%%a4\n"
		"	jra 15f\n"
		"14:	moveq #0,%%d0\n"
		"	move.b 6(%%a4),%%d0\n"
		"	add.w %%d0,%%d0\n"
		"	move.w 0(%%a5,%%d0.w),%%d0\n"
		"	add.w (%%a4),%%d0\n"
		"	and.w #0x3ff,%%d0\n"
		"	or.w #0x8000,%%d0\n"
		"	move.w %%d0,(%%a4)\n"
		"	addq.l #8,%%a4\n"
		"15:	cmpa.l %%a2,%%a4\n"
		"	jcs 14b\n"
		/* the entries from the last: per row of 8x8s with any code (row_n), its level's palette, its codes */
		"	move.l %c[to](%%a3),%%a0\n"
		"	move.l %c[te](%%a3),%%a1\n"
		"	move.l %c[tr](%%a3),%%a3\n"
		"	move.l %%a3,%%a4\n"
		"	adda.l %[rn],%%a4\n"
		"	move.l %%a3,%%a5\n"
		"	adda.l %[rl],%%a5\n"
		"	adda.l %[oc],%%a3\n"
		"20:	subq.l #8,%%a2\n"
		"	moveq #0,%%d6\n"
		"	move.b 7(%%a2),%%d6\n"
		"	jeq 31f\n"                           /* (none: the first) */
		"	subq.w #1,%%d6\n"
		"	move.w 2(%%a2),%%d7\n"
		"	and.w #0x1f0,%%d7\n"
		"	add.w %%d7,%%d7\n"                   /* its row's offset in obj_code: (t >> 4) * 32 */
		"	move.w 4(%%a2),%%d5\n"
		"	add.w #16,%%d5\n"                    /* (the list's y: y + 16) */
		"21:	move.w %%d7,%%d0\n"
		"	lsr.w #5,%%d0\n"
		"	tst.b 0(%%a4,%%d0.w)\n"
		"	jeq 25f\n"
		"	move.w 2(%%a2),%%d4\n"
		"	lsr.w #8,%%d4\n"
		"	lsr.w #1,%%d4\n"
		"	and.w #7,%%d4\n"                     /* the palette (no flips) */
		"	btst #2,%%d4\n"
		"	jeq 23f\n"
		"	move.w %%d5,%%d0\n"
		"	subq.w #8,%%d0\n"                    /* its middle line: y + 8, at most 223 */
		"	cmp.w #223,%%d0\n"
		"	jls 22f\n"
		"	move.w #223,%%d0\n"
		"22:	moveq #8,%%d4\n"
		"	add.b 0(%%a5,%%d0.w),%%d4\n"
		"23:	move.w 2(%%a2),%%d1\n"
		"	and.w #15,%%d1\n"
		"	add.w %%d1,%%d1\n"
		"	move.w (%%a2),%%d2\n"
		"	moveq #0,%%d3\n"
		"	move.b 7(%%a2),%%d3\n"
		"	subq.w #1,%%d3\n"
		"24:	move.w %%d1,%%d0\n"
		"	add.w %%d7,%%d0\n"
		"	move.w 0(%%a3,%%d0.w),%%d0\n"
		"	jeq 26f\n"
		"	cmpa.l %%a1,%%a0\n"
		"	jcc 31f\n"                           /* (the list full) */
		"	move.w %%d2,(%%a0)+\n"
		"	move.w %%d5,(%%a0)+\n"
		"	move.w %%d0,(%%a0)+\n"
		"	move.w %%d4,(%%a0)+\n"
		"26:	addq.w #2,%%d1\n"
		"	and.w #30,%%d1\n"
		"	addq.w #8,%%d2\n"
		"	and.w #0x83ff,%%d2\n"
		"	dbra %%d3,24b\n"
		"25:	addq.w #8,%%d5\n"
		"	move.w %%d7,%%d0\n"
		"	add.w #32,%%d0\n"
		"	and.w #0x1e0,%%d0\n"
		"	and.w #0x200,%%d7\n"
		"	or.w %%d0,%%d7\n"
		"	dbra %%d6,21b\n"
		"	jra 20b\n"
		"30:	suba.l %%a0,%%a0\n"
		"31:\n"
		: "+a"(ra0), "+a"(ra1), "+a"(ra2), "+a"(ra3), "+d"(rd6)
		: [to] "i"(__builtin_offsetof(struct crawl_tmp, o)), [te] "i"(__builtin_offsetof(struct crawl_tmp, end)),
		  [tr] "i"(__builtin_offsetof(struct crawl_tmp, ram)), [ty] "i"(__builtin_offsetof(struct crawl_tmp, ln_y)),
		  [tx] "i"(__builtin_offsetof(struct crawl_tmp, ln_x)), [tm] "i"(__builtin_offsetof(struct crawl_tmp, map)),
		  [tc] "i"(__builtin_offsetof(struct crawl_tmp, rec)),
		  [rn] "i"(0x2000 + __builtin_offsetof(struct scratch, row_n)),
		  [rl] "i"(0x2000 + __builtin_offsetof(struct scratch, row_lvl)),
		  [oc] "i"(0x2000 + __builtin_offsetof(struct scratch, obj_code))
		: "d0", "d1", "d2", "d3", "d4", "d5", "d7", "a4", "a5", "cc", "memory");
	return ra0;
}
#endif
/* the clothes of an entry just drawn (sz x sz 8x8s from tile t at sx, sy) over it, in its line's copy's palette: its
 * 8x8s' clothing pixels (scene_cloth), each placed as its 8x8 (the entries drawn after it cover them as they cover it) */
static volatile uint16_t *cloth_over(volatile uint16_t *o, unsigned t, unsigned sz, int sx, int sy, unsigned a3,
                                     unsigned pr, int clip, int cx0, int cy0, int cx1, int cy1)
{
	unsigned fx = a3 >> 5 & 1, fy = a3 >> 6 & 1;
	for (unsigned dy = 0; dy < sz; dy++)
		for (unsigned dx = 0; dx < sz; dx++) {
			unsigned k = SC->obj_code[tile_at(t, dx, dy)] - (SC_OBJ + SC_CLOTH_LO);
			if (k >= SC_CLOTH_N || !scene_cloth[k]) continue;
			int px = sx + 8 * (int)(fx ? sz - 1 - dx : dx), py = sy + 8 * (int)(fy ? sz - 1 - dy : dy);
			if (clip && (px + 8 <= cx0 || px >= cx1 || py + 8 <= cy0 || py >= cy1)) continue;
			if (o >= cps2_obj_end) return o;
			o[0] = (uint16_t)(((ox(px) - (fx ? 4 : 0) + 64) & 0x3ff) | pr);
			o[1] = (uint16_t)((py - (fy ? 8 : 0) + 16) & 0x3ff);
			o[2] = (uint16_t)(SC_CLOTH + scene_cloth[k] - 1);
			o[3] = (uint16_t)((a3 & 0x60) | (8 + (a3 & 7) - 4));
			o += 4;
		}
	return o;
}
static void sprites(void)
{
	/* the list as it was while the shell's OAM and the rest stay (most frames: the 68000 has no time to spare) */
	const uint32_t *oam = (const uint32_t *)&ram[0x0100];
	unsigned same = !SC->spr_dirty;
	if (SC->win_on && window_rect()) same = 0;      /* (window 1 as its tables now show it: the list again when it
	                                                 * moves, as the effect $97 closes it) */
#ifdef CRAWL_ASM
	{   /* (the speed pass 6) by CMPM to the first long that differs, the rest copied (~43 -> ~21 per mille a frame) */
		register const uint32_t *pa __asm__("a0") = oam;
		register uint32_t *pb __asm__("a1") = SC->oam_seen;
		register unsigned n __asm__("d0") = 0x220 / 4 - 1;
		unsigned d;
		__asm__ volatile(
			"	moveq #0,%[d]\n"
			"1:	cmpm.l (%[a])+,(%[b])+\n"
			"	dbne %[n],1b\n"
			"	jeq 3f\n"
			"	moveq #1,%[d]\n"
			"	move.l -4(%[a]),-4(%[b])\n"
			"	jra 2f\n"
			"4:	move.l (%[a])+,(%[b])+\n"
			"2:	dbra %[n],4b\n"
			"3:\n"
			: [a] "+a"(pa), [b] "+a"(pb), [n] "+d"(n), [d] "=&d"(d) : : "cc", "memory");
		if (d) same = 0;
	}
#else
	for (unsigned i = 0; i < 0x220 / 4; i++)
		if (SC->oam_seen[i] != oam[i]) { SC->oam_seen[i] = oam[i]; same = 0; }
#endif
	if ((r16(0x0404) ^ SC->cam) & 1) same = 0;      /* (the widened grid's parity: BG1's x scroll's, wx) */
	if (bd_on() != SC->bd_was) { SC->bd_was = (uint8_t)bd_on(); same = 0; }
	SC->cam = (uint16_t)r16(0x0404);
	if (same) return;
	SC->spr_dirty = 0;
	cps2_sprites_begin();
	volatile uint16_t *o = cps2_obj;
	/* the list's head (the gradient's bars, the window's mask) stays in each bank of object RAM while what it is
	 * drawn from stays (its key): only the entries after it are written again */
	struct prekey hk;
	hk.grad = SC->grad_on; hk.nband = SC->grad_on ? SC->nband : 0; hk.gx0 = SC->gx0; hk.gx1 = SC->gx1;
	hk.win = (uint8_t)(SC->win_on && (SC->tmw & 0x03));
	hk.wx0 = SC->wx0; hk.wx1 = SC->wx1; hk.wy0 = SC->wy0; hk.wy1 = SC->wy1;
	hk.bands = SC->grad_on ? SC->bands : 0;
	hk.odd = (uint8_t)(SC->cam & 1);
	hk.bd = SC->bd_was; hk.pad = 0;
	unsigned bank = (unsigned)cps2_sprites_bank() & 1;
	typedef uint16_t __attribute__((may_alias)) u16a;
	const u16a *k1 = (const u16a *)&hk, *k2 = (const u16a *)&SC->pre[bank];
	unsigned i = 0;
	while (i < sizeof hk / 2 && k1[i] == k2[i]) i++;
	if (i == sizeof hk / 2) o += 4 * SC->pre_len[bank];
	else {
		/* the gradient's bars first (priority 1, at or under every layer's: MAME cps2 primasks 0xfe, under any
		 * layer's pixel; 0 would be hidden everywhere); their rows outside window 1 after its mask, over it
		 * (priority 4: the BGs masked there show the backdrop) */
		unsigned m0 = hk.win ? win_row(SC->wy0) : 0, m1 = hk.win ? win_row(SC->wy1) : 224;
		if (hk.bd) o = bd_fill(o);
		if (SC->grad_on) o = bars(o, m0, m1, 1);
		if (hk.win) {
			o = window_mask(o);                     /* (the BGs masked: under the sprites) */
			if (SC->grad_on) { o = bars(o, 0, m0, 4); o = bars(o, m1, 224, 4); }
		}
		for (i = 0; i < sizeof hk / 2; i++) ((u16a *)&SC->pre[bank])[i] = k1[i];   /* (no memcpy here) */
		SC->pre_len[bank] = (uint16_t)((o - cps2_obj) / 4);
	}
	unsigned clip = SC->win_on && (SC->tmw & 0x10);   /* (the sprites masked: their 8x8s outside it dropped) */
#ifdef SCENE_STATS
	unsigned nwhole = 0, npart = 0, ncut = 0;
#endif
	static const uint8_t size[8][2] = {             /* $2101's sizes (small, large) in 8x8s across */
		{ 1, 2 }, { 1, 4 }, { 1, 8 }, { 2, 4 }, { 2, 8 }, { 4, 8 }, { 2, 4 }, { 2, 4 } };
	int cx0 = SC->wx0, cx1 = SC->wx1 + 1, cy0 = (int)win_row(SC->wy0), cy1 = (int)win_row(SC->wy1);
	int16_t st_x[32], st_y[32], cb_x[32], cb_y[32];
	uint8_t cb_s[32];
	unsigned nst = 0, ncb = 0;
	int cut_whole = clip && hk.win;                 /* (the mask's edges exact on the widened grid: any rectangle) */
	const uint8_t *szs = size[SC->obsel >> 5 & 7];
	int16_t ln_y[32], ln_x0[32], ln_x1[32];         /* the crawl's lines (its text, 1:1: each line centred where the
	                                                 * widened line's centre is, x + m / 2 for its middle m) */
	unsigned nln = 0;
#ifdef CRAWL_ASM
#ifdef CRAWL_TEST
	volatile uint16_t *c0 = o, *c1 = 0;             /* (a test build: the 68000's list, then the C's over it) */
	uint32_t ch = 0;
#endif
	if (SC->crawl && !clip) {
		volatile uint16_t *f = crawl_list(o, szs);
#ifdef CRAWL_TEST
		if (f) { c1 = f; for (volatile uint16_t *p = o; p < f; p++) ch = (ch ^ *p) * 0x01000193u; }
#else
		if (f) { o = f; goto drawn; }
#endif
	}
#endif
	if (SC->crawl)
		for (int e = 0; e < 128; e++) {
			unsigned xy = r16e(0x0100 + 4 * e);
			if (xy >= 0xe000) continue;
			unsigned hi = r8(0x0300 + (e >> 2)) >> ((e & 3) * 2), k = 0;
			int sx = (int)(xy & 0xff) - (hi & 1 ? 0x100 : 0), sy = (int)(xy >> 8), w = 8 * szs[hi >> 1 & 1];
			while (k < nln && ln_y[k] != sy) k++;
			if (k == nln) { if (nln == 32) continue; ln_y[k] = (int16_t)sy; ln_x0[k] = (int16_t)sx; ln_x1[k] = (int16_t)(sx + w); nln++; }
			if (sx < ln_x0[k]) ln_x0[k] = (int16_t)sx;
			if (sx + w > ln_x1[k]) ln_x1[k] = (int16_t)(sx + w);
		}
	unsigned cloth = 0;                             /* (the lines whose clothes show a copy's colours: the continue) */
	for (unsigned p = 4; p < 8; p++) if (cloth_words(p)) cloth |= 1u << p;
	for (int e = SC->tm & 0x10 ? 127 : -1; e >= 0; e--) {   /* (entry 0 on top on the SNES: drawn last here; none
		                                                     * while the main screen has no sprites: $212C bit 4,
		                                                     * the continue's GAME OVER) */
		unsigned xy = r16e(0x0100 + 4 * e);         /* (x | y << 8; hidden at y $E0 on) */
		if (xy >= 0xe000) continue;
		unsigned ta = r16e(0x0102 + 4 * e), t = ta & 0x1ff;   /* (the tile, the attribute's bit 0 its 9th bit) */
		unsigned hi = r8(0x0300 + (e >> 2)) >> ((e & 3) * 2);
		int sx = (int)(xy & 0xff) - (hi & 1 ? 0x100 : 0), sy = (int)(xy >> 8);
		unsigned sz = szs[hi >> 1 & 1];
		uint16_t a3 = (uint16_t)(ta >> 9 & 0x67);   /* (the palette, the x and y flips at bits 5 and 6) */
		/* its priority against the BGs, as mode 1's order (the scenes' BG1 tiles all of priority 1, BG2's 0: the
		 * picture ops'): OBJ 3 over both (CPS 4: over scroll2 at 3), OBJ 2 under BG1, over BG2 (CPS 2), OBJ 0-1
		 * under both (CPS 1); the crawl's letters over its plane (mode 7). Over every layer as one before: the
		 * ending's city page showed the blond man's arm (OBJ 2) over Dean's arm, which the SNES draws over him */
		unsigned op = ta >> 12 & 3;
		uint16_t pr = (uint16_t)(SC->crawl || op == 3 ? 0x8000 : op == 2 ? 0x4000 : 0x2000);
		int span = 8 * (int)sz;
		/* (a sprite reaching outside a window that masks the BGs but not the sprites: over the mask's black there, as
		 * the SNES shows it over the backdrop; under scroll2 the mask would hide it) */
		if (hk.win && !clip && (sx < cx0 || sx + span > cx1 || sy < cy0 || sy + span > cy1)) pr = 0x8000;
		if (clip && (sx + span <= cx0 || sx >= cx1 || sy + span <= cy0 || sy >= cy1)) continue;   /* (all outside) */
		if (SC->crawl && !clip && !(a3 & 0x60)) {   /* the crawl's lines (32x32 entries, no flip, no window): their
			                                         * letters by rows, each its level's palette (the list is made
			                                         * again each time the lines rise: a lean loop) */
			const uint16_t *page = SC->obj_code + (t & 0x100);
			int lo = 64;                            /* (its line's place: the list's x 64 + m / 2) */
			for (unsigned k = 0; k < nln; k++) if (ln_y[k] == sy) lo += (ln_x0[k] + ln_x1[k] + 2) / 4;
			for (unsigned dy = 0; dy < sz; dy++) {
				if (!SC->row_n[row_of(t, dy)]) continue;   /* (a row of nothing: the letters' bottoms, the gaps) */
				int py = sy + 8 * (int)dy;
				unsigned r = (unsigned)(py + 8) < 224 ? (unsigned)(py + 8) : 223;
				uint16_t at = (uint16_t)(a3 & 4 ? 8 + SC->row_lvl[r] : a3), y1 = (uint16_t)((py + 16) & 0x3ff);
				const uint16_t *row = page + ((t + 16 * dy) & 0xf0);
				for (unsigned dx = 0; dx < sz; dx++) {
					unsigned code = row[(t + dx) & 0x0f];
					if (!code || o >= cps2_obj_end) continue;
					o[0] = (uint16_t)(((sx + 8 * (int)dx + lo) & 0x3ff) | pr);
					o[1] = y1; o[2] = (uint16_t)code; o[3] = at;
					o += 4;
				}
			}
			continue;
		}
		/* the entry whole when its 8x8s are one of the frames' (scene_assets: one 16x16 sprite tile for a 16x16 entry,
		 * a 2 x 2 block for a 32x32; flipped as a whole by the CPS sprite as on the SNES) unless the window cuts it:
		 * the same pixels as its 8x8s, one sprite instead of 4 or 16 */
		int cut = clip && (sx < cx0 || sx + span > cx1 || sy < cy0 || sy + span > cy1);
		/* (an entry the window cuts: whole too while the window's mask blacks the BGs outside it, 16-aligned across,
		 * its part outside then black on top as its 8x8s' would be: their bars, the mask under the dropped ones) */
		if ((sz == 2 || sz == 4) && (!cut || (cut_whole && ncb < 32))) {
			unsigned code = sz == 2 ? e16_code(t) : e32_code(t);
			if (code) {
				if (cut) { cb_x[ncb] = (int16_t)sx; cb_y[ncb] = (int16_t)sy; cb_s[ncb++] = (uint8_t)span; }
				if (o >= cps2_obj_end) break;
				/* (widened: a 16x16 entry 24 pixels in a 2 x 1 block, its last 8 empty: flipped, they come first;
				 * a 32x32 one 48 in a 3 x 2) */
				o[0] = (uint16_t)(((ox(sx) - (sz == 2 && (a3 & 0x20) ? 8 : 0) + 64) & 0x3ff) | pr);
				o[1] = (uint16_t)((sy + 16) & 0x3ff);
				o[2] = (uint16_t)code;
				o[3] = (uint16_t)(a3 | (sz == 4 ? 0x1200 : 0x0100));
				o += 4;
				if (cloth >> (a3 & 7) & 1) o = cloth_over(o, t, sz, sx, sy, a3, pr, clip, cx0, cy0, cx1, cy1);
#ifdef SCENE_STATS
				nwhole++;
#endif
				continue;
			}
		}
#ifdef SCENE_STATS
		if (cut) ncut++; else npart++;
#endif
		unsigned fx = a3 >> 5 & 1, fy = a3 >> 6 & 1;
		int stx = fx ? -8 : 8, sty = fy ? -8 : 8;     /* (the 8x8s' steps; flipped, from the far side) */
		int px0 = sx + (fx ? 8 * (int)(sz - 1) : 0), py = sy + (fy ? 8 * (int)(sz - 1) : 0);
		const uint16_t *page = SC->obj_code + (t & 0x100);
		for (unsigned dy = 0; dy < sz; dy++, py += sty) {
			const uint16_t *row = page + ((t + 16 * dy) & 0xf0);
			int px = px0;
			for (unsigned dx = 0; dx < sz; dx++, px += stx) {
				unsigned code = row[(t + dx) & 0x0f];       /* (the row wraps) */
				if (!code) continue;
				if (clip) {
					if (px + 8 <= cx0 || px >= cx1 || py + 8 <= cy0 || py >= cy1) continue;
					int k = py < cy0 ? cy0 - py : py + 8 > cy1 ? py + 8 - cy1 : 0, j = -1;
					if (k && !hk.win && px >= cx0 && px + 8 <= cx1) j = cut_of(code);
					if (j >= 0)
						/* (the window masks only the sprites, the BGs show outside it (scene 4): its rows outside
						 * cut from the tile, not a black bar over the BG there: scene 4's spire on row 47) */
						code = SC_CUT + 14 * (unsigned)j + ((py < cy0) ^ fy ? 0 : 7) + (unsigned)k - 1;
					else if ((px < cx0 || px + 8 > cx1 || py < cy0 || py + 8 > cy1) && nst < 32) {
						st_x[nst] = (int16_t)px; st_y[nst++] = (int16_t)py;   /* (across an edge) */
					}
				}
				if (o >= cps2_obj_end) break;
				/* (the 8x8, widened to 12 pixels, sits at the CPS tile's top left: flipped, at its right; down,
				 * 8 rows at its bottom) */
				o[0] = (uint16_t)(((ox(px) - (fx ? 4 : 0) + 64) & 0x3ff) | pr);   /* (the list's x 64) */
				o[1] = (uint16_t)((py - (fy ? 8 : 0) + 16) & 0x3ff);
				o[2] = (uint16_t)code;
				o[3] = a3;
				o += 4;
			}
		}
		if (cloth >> (a3 & 7) & 1) o = cloth_over(o, t, sz, sx, sy, a3, pr, clip, cx0, cy0, cx1, cy1);
	}
#if defined(CRAWL_ASM) && !defined(CRAWL_TEST)
drawn:;
#endif
	int ex0 = wx(cx0), ex1 = wx(cx1);               /* (the window's edges widened) */
	for (unsigned k = 0; k < ncb; k++) {            /* the cut entries drawn whole: their part outside it black */
		int x0 = cb_x[k], y0 = cb_y[k], x1 = x0 + cb_s[k], y1 = y0 + cb_s[k];
		int m0 = y0 > cy0 ? y0 : cy0, m1 = y1 < cy1 ? y1 : cy1;   /* (the rows inside: left and right of it) */
		if (y0 < cy0) o = black_span(o, ox(x0), wx(x1), y0, (unsigned)((y1 < cy0 ? y1 : cy0) - y0), 1);
		if (y1 > cy1) o = black_span(o, ox(x0), wx(x1), y0 > cy1 ? y0 : cy1, (unsigned)(y1 - (y0 > cy1 ? y0 : cy1)), 1);
		if (m0 < m1 && x0 < cx0) o = black_span(o, ox(x0), ex0, m0, (unsigned)(m1 - m0), 0);
		if (m0 < m1 && x1 > cx1) o = black_span(o, ex1, wx(x1), m0, (unsigned)(m1 - m0), 1);
	}
	for (unsigned k = 0; k < nst; k++) {            /* the 8x8s across the window's edges: their part outside it
		                                         * black (16-pixel bars: up to 4 more pixels outside too) */
		int px = st_x[k], py = st_y[k];
		if (py < cy0) o = black(o, ox(px), py, (unsigned)(cy0 - py));
		if (py + 8 > cy1) o = black(o, ox(px), cy1, (unsigned)(py + 8 - cy1));
		if (px < cx0) o = black(o, ex0 - 16, py, 8);
		if (px + 8 > cx1) o = black(o, ex1, py, 8);
	}
#ifdef CRAWL_TEST
	if (c1) {                                        /* (the checks at $FFF8F4, the misses at $FFF8F6) */
		uint32_t h = 0;
		for (volatile uint16_t *p = c0; p < o; p++) h = (h ^ *p) * 0x01000193u;
		if (h != ch || o - c0 != c1 - c0) (*(volatile uint16_t *)0xFFF8F6)++;
		(*(volatile uint16_t *)0xFFF8F4)++;
	}
#endif
#ifdef SCENE_STATS
	/* (a debug build: the last list's entries drawn whole, and by their 8x8s, in the meter's words) */
	(*(volatile uint16_t *)0xFFF802) = (uint16_t)nwhole;
	(*(volatile uint16_t *)0xFFF818) = (uint16_t)(npart | ncut << 8);   /* (not one of the frames' entries; across
	                                                                     * the window's edge) */
#endif
	cps2_obj = o;
	SC->spr_flip = 1;                               /* (shown with the frame's palettes: frame_out) */
}
/* the frame the shell made to the screen at the next vertical blank together, as the SNES's NMI sends OAM, CGRAM and
 * the scroll registers at once: the palettes made now, then the list (the list flipped first while the palettes
 * were made after the game's next slice, a vertical blank between them on a busy frame: a frame of the new list in
 * the old palettes, the ending's portraits drawn in the colours of the one before) */
static void frame_out(void)
{
	pal_whole();
	if (SC->spr_flip) { SC->spr_flip = 0; cps2_sprites_end(); }
}

/* ---------------------------------------------------------------- the intro's crawl */
/* the crawl's screen at its lift: scroll2 / 3 blank, the text's levels from the HDMA tables (row r: line r + 1) */
static void crawl_draw(void);
static void crawl_start(void)
{
	for (int l = 0; l < 2; l++) {
		volatile uint32_t *m = (volatile uint32_t *)(l ? CPS2_SCROLL3 : CPS2_SCROLL2);
		for (unsigned i = 0; i < 64 * 64; i++) m[i] = 0;
	}
	SC->drawn[0] = SC->drawn[1] = 0;
	SC->screen = 0;
	SC->crawl = 1;
	SC->crawl_key = -1;
	SC->nlvl = 0;
	uint32_t ti = 0xec592b, th = 0xec595d;          /* (both mode 0: a count, a byte held) */
	unsigned ni = 0, nh = 0, vi = 0, vh = 0;
	for (unsigned line = 0; line <= 224; line++) {
		/* (a table's end: the channel stops, its register keeps the last value: $2131's covers 224 lines, row 223 is
		 * the PPU's line 224) */
		if (!ni) { unsigned n = cart8(ti); if (n) { ni = n; vi = cart8(ti + 1); ti += 2; } else ni = 999; }
		if (!nh) { unsigned n = cart8(th); if (n) { nh = n; vh = cart8(th + 1); th += 2; } else nh = 999; }
		ni--; nh--;
		if (!line) continue;
		unsigned i = vh & 0x10 ? vi & 31 : 0, h = (vh & 0x50) == 0x50, k = 0;
		while (k < SC->nlvl && (SC->lvl_i[k] != i || SC->lvl_h[k] != h)) k++;
		if (k == SC->nlvl && k < 23) { SC->lvl_i[k] = (uint8_t)i; SC->lvl_h[k] = (uint8_t)h; SC->nlvl++; }
		SC->row_lvl[line - 1] = (uint8_t)(k < SC->nlvl ? k : 0);
	}
	crawl_draw();                                   /* (the plane at once: step $0C fades it in before its
	                                                 * first frame) */
	SC->cg_dirty = 1;
}
/* the key frame nearest the plane's scale (the screen shows the tables of $053C + 4: two frames late) */
static void crawl_draw(void)
{
	unsigned s = r16(0x053c) + 4, lo = 0, hi = CRAWL_KEYS - 1;
	while (lo < hi) {                               /* (the first key at or past s) */
		unsigned m = (lo + hi) >> 1;
		if (crawl_keys[m].s < s) lo = m + 1; else hi = m;
	}
	if (lo && s - crawl_keys[lo - 1].s < crawl_keys[lo].s - s) lo--;
	if ((int)lo == SC->crawl_key) return;
	volatile uint32_t *m = (volatile uint32_t *)CPS2_SCROLL2;
	if (SC->crawl_key >= 0) {                       /* (the last one's box cleared) */
		const struct crawl_key *k = &crawl_keys[SC->crawl_key];
		for (unsigned y = 0; y < k->h; y++)
			for (unsigned x = 0; x < k->w; x++) m[cps2_s2_off((int)(k->x0 + x), (int)(k->y0 + y))] = 0;
	}
	const struct crawl_key *k = &crawl_keys[lo];
	uint32_t c = (uint32_t)k->code << 16;
	for (unsigned y = 0; y < k->h; y++)
		for (unsigned x = 0; x < k->w; x++, c += 0x10000) m[cps2_s2_off((int)(k->x0 + x), (int)(k->y0 + y))] = c;
	SC->crawl_key = (int16_t)lo;
}

/* the scene's screen: scroll1's text cleared, the pictures blank (widened, they fill the screen: no sides) */
static void screen_init(void)
{
	text_clear_all();
	for (int l = 0; l < 2; l++) {
		volatile uint32_t *m = (volatile uint32_t *)(l ? CPS2_SCROLL3 : CPS2_SCROLL2);
		for (unsigned i = 0; i < 64 * 64; i++) m[i] = 0;
	}
}

#if defined(SCENE_PAUSE) || defined(SCENE_PAUSE_AT)
/* a debug build: every SCENE_PAUSE shell frames the scene holds that frame's picture for 8 frames (its number at
 * $FFF8F6, req << 8 | the held frame at $FFF8F4; mame_play.lua SNAP_PAUSE=1 snaps each), so builds of different
 * speeds can be compared picture by picture; SCENE_PAUSE_AT=req << 16 | n,...: at those shell frames instead (the
 * frames of Mesen's shots: compared with the SNES's) */
static void scene_pause(unsigned req)
{
	volatile uint16_t *p = (volatile uint16_t *)0xFFF8F4;
#ifdef SCENE_PAUSE_AT
	static const uint32_t at[] = { SCENE_PAUSE_AT };
	unsigned k = ++p[1], hit = 0;
	for (unsigned i = 0; i < sizeof at / sizeof at[0]; i++) if (at[i] == ((uint32_t)req << 16 | k)) hit = 1;
	if (!hit) return;
#else
	if (++p[1] % SCENE_PAUSE) return;
#endif
	if (SC->cg_dirty || SC->cg_lines) palettes();
	for (unsigned k = 1; k <= 8; k++) { p[0] = (uint16_t)(req << 8 | k); scene_frame_wait(); }
	p[0] = 0;
}
#endif

/* a scene ($1F00 = req: $20-$22 after stages 1-3, $23 the last scene, $30 the ending), from the game's stage clear
 * to its end (Start skips the scenes after stages 1-3; the last scene and the ending play through) */
/* one entry of the shell ($1F00 = req) on a fresh scratch, to its exit; with a leave hook (the attract's intro) the
 * shell gets no pads and the run ends when the hook asks (it is called each vertical blank: the cabinet's coins) or
 * at step stop (0: none). Returns 1 when left by the hook. */
static unsigned (*run_joy)(int pad);               /* (the next shell_run's pads and after-frame hook: the continue) */
static void (*run_after)(void);
static int shell_run(unsigned req, int (*leave)(void), unsigned stop)
{
	/* what the screen showed (the game, a shell screen) goes at once, as the SNES's screen is black there (its fade,
	 * then the shell's forced blank): the three tilemaps off and no sprites from the next frame, and only then the
	 * layers cleared and set up unseen (else a frame of them half cleared, or of the HUD's sprites alone). First of
	 * all: the scratch's clearing takes two frames, and the game's palettes are back at full brightness by then
	 * (main.c area_change, after the area's fade: two frames of the play again). (Not the palettes blacked: the
	 * game's HUD keeps palettes the shell never writes and scene_after never reloads.) */
	cps2_sprites_begin();
	cps2_sprites_end();
	scene_frame_wait();                             /* (the empty list latched at this blank) */
	CPS2_CPSB(0x26) = LAYERS & ~0x0E;               /* (in the same blank: at once, the list's frame too; before
	                                                 * it, a frame of the HUD's sprites alone) */
	{                                               /* scroll2 / 3's palettes black until the shell makes its
		                                         * screen's (at its brightness): not the play's colours on the
		                                         * first picture's columns, shown before the window's mask is in
		                                         * the list (scene 2: two frames of them at the left edge). The
		                                         * game reloads its own after (scene_after: bg_pal_seen). */
		static const uint16_t black16[16] = { 0xF000, 0xF000, 0xF000, 0xF000, 0xF000, 0xF000, 0xF000, 0xF000,
		                                      0xF000, 0xF000, 0xF000, 0xF000, 0xF000, 0xF000, 0xF000, 0xF000 };
		for (int p = 0; p < 64; p++) cps2_palette(2 + (p >> 5), (p & 31) * 16, black16, 16);
	}
	for (unsigned i = 0; i < sizeof(struct scratch); i++) ((uint8_t *)SC)[i] = 0;
	SC->blank = 1;
	SC->obsel = 0x62;                               /* ($8B's: 16 x 16 and 32 x 32, the tiles at $4000) */
	SC->tm = 0x17;
	SC->leave = leave;
	SC->joy = run_joy;
	SC->after = run_after;
	SC->nopads = leave != 0 && !run_joy;
	level_b = 99;
	SC->cg_dirty = 1;                               /* (every palette the shell uses made at once, black while
	                                                 * blank: not the game's left there, a frame of a sprite in its
	                                                 * colours before the shell's first CGRAM) */
	scene_frame_wait();
	scene_no_split();
	CPS2_OUT(0x04) = (7 << 4) | (3 << 8) | (1 << 12);   /* scroll2 (BG1) at 3, scroll3 (BG2) at 1, scroll1 at 7: the
	                                                     * gradient's sprites (1) under both, the shell's by their
	                                                     * OBJ priority (sprites()), the windows' black (4) over both */
	screen_init();
	CPS2_CPSB(0x26) = LAYERS;                       /* (cleared: on again, the shell's palettes black while blank) */
	w8(0x1f00, req);
#if defined(SCENE_PAUSE) || defined(SCENE_PAUSE_AT)
	((volatile uint16_t *)0xFFF8F4)[1] = 0;
#endif
	if (!__builtin_setjmp(game_np_buf)) {           /* (a path not ported: not_ported lands here, the scene ends) */
		shell_enter();
		shell_scroll();
		while (shell_frame(0xec027f)) {
			if (r16(0x0429) == 0x25) SC->cont_in = 1;   /* (the continue's fade-in done: shell_wait_frame) */
			if (SC->after) SC->after();
			if (SC->crawl) crawl_draw();
			sprites();
			shell_scroll();
			frame_out();
#if defined(SCENE_PAUSE) || defined(SCENE_PAUSE_AT)
			scene_pause(req);
#endif
			if (SC->left || (stop && r16(0x0429) == stop)) break;

			/* the ending's last step ($41, PRESENTED BY CAPCOM) waits for nothing on the SNES (the screen stays until
			 * a reset): here it is left after $0444's frames (300, set by step $40 and read by nothing else), or on
			 * Start, then the shell's exit ($42) */
			if (r16(0x0429) == 0x41 && (++SC->held > r16(0x0444) || ((pad_snes(0) | pad_snes(1)) & 0x1000)))
				w16(0x0429, 0x42);
		}
	}
	SC->leave = 0;
	SC->joy = 0;
	SC->after = 0;
	run_joy = 0;
	run_after = 0;
	SC->blank = 1;                                  /* ($EC:024B: the screen blanked) */
	palettes();
	scene_frame_wait();
	return SC->left;
}
void cutscene(unsigned req) { shell_run(req, 0, 0); }
/* the continue ($1F00 = $10: game/shell/shell_cont.c), for arcade.c: joy gives the SNES's pads 1 / 2 (the seats'
 * players', Start only when it can be paid), vblank is called each vertical blank (the coins; nonzero: the screen
 * ends there), after after each shell frame (the credits, the arcade's lines). Its result in $1F15 / $1F16. */
void scene_continue(unsigned (*joy)(int pad), int (*vblank)(void), void (*after)(void))
{
	run_joy = joy;
	run_after = after;
	shell_run(0x10, vblank, 0);
}
/* (arcade.c: a line of text in the shell's BG3 map, its font's letters, palette p: the continue's INSERT COIN) */
void scene_bg3_text(unsigned v, const char *t, unsigned p)
{
	for (; *t; t++, v++) text_cell(v, ((unsigned)(unsigned char)*t | 0x100 | p << 10 | 0x2000) & 0xffff);
}
/* the attract's intro (FF2AE's CAPCOM and story): the SNES's power-on entries from its second ($C0:0000): CAPCOM
 * ($1F00 = 0), the crawl's music (sound command 1, set 2: $C0:0073), the crawl and the story ($1F00 = 1) to the
 * SNES's title (step $10). leave: the cabinet's coin / Start / test (arcade.c), each vertical blank. Returns 1 when
 * left that way. */
int scene_intro(int (*leave)(void))
{
	if (shell_run(0x00, leave, 0)) return 1;
	snd_command(0x01, 0x02);
	return shell_run(0x01, leave, 0x10);
}
