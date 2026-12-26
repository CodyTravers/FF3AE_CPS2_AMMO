/* CPS-2 hardware layer for FF3 Arcade Edition (docs/cps2_hw.md: MAME 0.264 cps2.cpp / cps1_v.cpp; checked on MiSTer
 * jtcps2 by the M0 test ROM). Everything that touches the board goes through here. */
#ifndef CPS2_H
#define CPS2_H
#include <stdint.h>

#define CPS2_REG16(a) (*(volatile uint16_t *)(a))
#define CPS2_CPSA(o)  CPS2_REG16(0x804100 + (o))   /* CPS-A: +2/4/6 scroll1/2/3 base, +8 row scroll base, +A palette
                                                      base (a write copies the palette), +C..+16 scroll x/y, +22 video */
#define CPS2_CPSB(o)  CPS2_REG16(0x804140 + (o))   /* CPS-B (CPS_B_21_DEF layout): +26 layer order, +28..2E prio masks,
                                                      +30 palette pages */
#define CPS2_OUT(o)   CPS2_REG16(0x400000 + (o))   /* object output: +4 layer priorities, +8/+A sprite x/y offset */

/* GFX RAM layout used by the game */
#define CPS2_SCROLL1  0x900000u                    /* 64x64 8x8,  16 KB */
#define CPS2_SCROLL2  0x904000u                    /* 64x64 16x16 */
#define CPS2_SCROLL3  0x908000u                    /* 64x64 32x32 */
#define CPS2_ROWSCRL  0x90C000u
#define CPS2_PALETTE  0x910000u                    /* pages: sprites, scroll1, scroll2, scroll3 (512 words each) */

/* tilemap offsets (MAME tilemap0/1/2_scan) */
static inline int cps2_s1_off(int col, int row) { return (row & 0x1f) + ((col & 0x3f) << 5) + ((row & 0x20) << 6); }
static inline int cps2_s2_off(int col, int row) { return (row & 0x0f) + ((col & 0x3f) << 4) + ((row & 0x30) << 6); }
static inline int cps2_s3_off(int col, int row) { return (row & 0x07) + ((col & 0x3f) << 3) + ((row & 0x38) << 6); }
static inline void cps2_tile(uint32_t base, int off, uint16_t code, uint16_t attr)
{
	volatile uint16_t *m = (volatile uint16_t *)base;
	m[2 * off] = code;
	m[2 * off + 1] = attr;   /* bits 0-4 palette, 5 flip x, 6 flip y, 7-8 group */
}

/* inputs (active low): IN0 P1 bits 0-7 (R L D U B1-B4), P2 bits 8-15; IN1 P3/P4; IN2 starts 8-11, coins 12-15 */
#define CPS2_IN0 CPS2_REG16(0x804000)
#define CPS2_IN1 CPS2_REG16(0x804010)
#define CPS2_IN2 CPS2_REG16(0x804020)

/* sound: $804040 bit 3 releases the Z80 (and the QSound DSP with it; bits 4-7 the coin lockouts, 1 open, as the shell
 * writes them); 68000 $618000 + 2k = Z80 $C000 + k */
#define CPS2_Z80_RUN() (CPS2_REG16(0x804040) = 0x00F8)
#define CPS2_QRAM(k)   CPS2_REG16(0x618000 + 2 * (k))

void cps2_video_init(void);                                         /* layers, priorities, palette pages */
void cps2_scroll(int layer, int x, int y);                          /* screen (0,0) = the tilemap's (x, y) */
void cps2_raster_line(int line);   /* the raster interrupt at that visible line (raster(); < 0: none), set each vblank */
uint16_t cps2_raster_chain(int line, int lines_from_now);   /* +$10 from raster(): the next one this frame */
void cps2_vblank(void);                                             /* call from the vblank interrupt */
void cps2_palette(int page, int index, const uint16_t *words, int n);  /* page 0 sprites, 1-3 scroll1-3 */
/* the palettes as made, kept at CPS2_PALETTE + $2000 (words: + CPS2_PAL_BASE) for an effect over them all (main.c
 * screen_fx: the SNES's brightness, the screen flash); cps2_pal_written: a palette was written since it was cleared */
#define CPS2_PAL_BASE 0x1000
extern volatile uint8_t cps2_pal_written;
/* cps2_pal_dirty: per page (bit p: palette p) the palettes written since main.c screen_fx last made them through an
 * effect's table (the speed pass 4: an effect makes again only those, and the rest only when its table changed);
 * cps2_pal_bits: palettes a to b's bits (a <= b <= 31) */
extern uint32_t cps2_pal_dirty[4];
/* cps2_pal_stage: per page the palettes main.c's fade stage holds as made from the copy (every writer of the copy
 * clears its bits: the speed pass 8) */
extern uint32_t cps2_pal_stage[4];
static inline uint32_t cps2_pal_bits(unsigned a, unsigned b) { return ((2u << b) - 1) & ~((1u << a) - 1); }
/* cps2_pal_hold: set while palettes are being written that must show together (cps2_vblank leaves the palette copy
 * for the next blank: none half made) */
extern volatile uint8_t cps2_pal_hold;

/* sprites: begin, add (screen coordinates, 384 x 224 from the top left), end (marker + object RAM bank swap).
   cps2_sprite is inline: an engine adds hundreds a frame and a 68000 call with 32-bit arguments doubles the cost
   (M0 measure: about 3.5 against 1.6 per mille of a frame per 17 sprites). code 18 bits; attr: palette 0-4,
   flips 5-6, block width-1 8-11, height-1 12-15; prio 0-7 against the layers' priorities ($400004). */
#define CPS2_OBJ_MAX 1024
extern volatile uint16_t *cps2_obj;     /* the next free entry in the object RAM bank being written */
extern volatile uint16_t *cps2_obj_end;
void cps2_sprites_begin(void);
void cps2_sprites_end(void);
int cps2_sprites_used(void);
int cps2_sprites_bank(void);
extern uint32_t cps2_sprites_ends;
extern volatile uint8_t cps2_sprites_hold;   /* set before cps2_sprites_end: the swap in the next vertical blank */
static inline void cps2_sprite(int x, int y, uint32_t code, uint16_t attr, int prio)
{
	volatile uint16_t *o = cps2_obj;
	if (o >= cps2_obj_end) return;
	o[0] = (uint16_t)(((x + 64) & 0x3ff) | (prio << 13));
	o[1] = (uint16_t)(((y + 16) & 0x3ff) | (((uint16_t)(code >> 16) & 3) << 13));
	o[2] = (uint16_t)code;
	o[3] = attr;
	cps2_obj = o + 4;
}

#endif
