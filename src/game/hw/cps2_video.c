/* CPS-2 video (docs/cps2_hw.md section 2 "Video"): the values the M0 test ROM proved in MAME 0.264 and on jtcps2. */
#include "cps2.h"

#define OBJRAM ((volatile uint16_t *)0x708000)    /* writes go to the bank not on display */

volatile uint16_t *cps2_obj = OBJRAM;
volatile uint16_t *cps2_obj_end = OBJRAM + 4 * (CPS2_OBJ_MAX - 1);   /* one entry kept for the end marker */
static uint16_t bank;
static volatile uint8_t flip_due;          /* the bank swap waits for the vertical blank (cps2_sprites_hold) */
volatile uint8_t cps2_sprites_hold;
uint32_t cps2_sprites_ends;                 /* the lists ended (main.c: was the last one play's) */
static volatile uint16_t sx[3], sy[3];   /* scroll register values, written in vblank */

void cps2_video_init(void)
{
	CPS2_CPSA(0x02) = CPS2_SCROLL1 >> 8; CPS2_CPSA(0x04) = CPS2_SCROLL2 >> 8; CPS2_CPSA(0x06) = CPS2_SCROLL3 >> 8;
	CPS2_CPSA(0x08) = CPS2_ROWSCRL >> 8; CPS2_CPSA(0x20) = 0; CPS2_CPSA(0x22) = 0x000E;
	/* draw order bottom to top: scroll3, scroll2, sprites, scroll1; all three tilemaps on */
	CPS2_CPSB(0x26) = (3 << 6) | (2 << 8) | (0 << 10) | (1 << 12) | 0x0E;
	CPS2_CPSB(0x28) = 0; CPS2_CPSB(0x2A) = 0; CPS2_CPSB(0x2C) = 0; CPS2_CPSB(0x2E) = 0;
	CPS2_CPSB(0x30) = 0x000F;
	CPS2_OUT(0x02) = 0x807D;
	CPS2_OUT(0x04) = (7 << 4) | (1 << 8) | (0 << 12);   /* scroll1 7, scroll2 1, scroll3 0: sprites at 2 sit between */
	CPS2_OUT(0x06) = 0;
	CPS2_OUT(0x08) = 0x0040; CPS2_OUT(0x0A) = 0x0010;
	cps2_scroll(1, 0, 0); cps2_scroll(2, 0, 0); cps2_scroll(3, 0, 0);
}

/* the visible picture starts at x 64, y 16 of the CPS raster: scroll registers carry that offset; the values are
   written at the next cps2_vblank() so a frame never shows half a scroll change */
void cps2_scroll(int layer, int x, int y)
{
	sx[layer - 1] = (uint16_t)(x - 64);
	sy[layer - 1] = (uint16_t)(y - 16);
}

/* the raster interrupt (level 4, CPS-B scanline 1: cps2_raster_line): a program's own raster() takes it */
__attribute__((weak)) void raster(void) { }
/* the raster's counters (jtcps2 jtcps2_raster.v, the hardware's: a line counter restarted late in each frame's
 * blank (jtcps1_timing.v: line 255 of 262) counts lines down, the interrupt when it and the pixel counter (+$0E)
 * are both 0; MAME cps2.cpp compares the line with the raster's own line number instead). RASTER_ORIGIN picks the
 * count: 16 (MAME's line numbers, visible lines from 16) or 21 (jtcps2's: 262 - 255 + 14, visible from 14). */
#ifndef RASTER_ORIGIN
#define RASTER_ORIGIN 21                               /* the board's (jtcps2): MAME draws the split 5 lines lower */
#endif
void cps2_raster_line(int line)
{
	CPS2_CPSB(0x0E) = 0;                                   /* the pixel counter: 0, at each line's start */
	CPS2_CPSB(0x10) = (uint16_t)(line < 0 ? 0x1ff : line + RASTER_ORIGIN);
}
/* the CPS-B +$10 value that, written from raster(), arms the next raster interrupt of the same frame (a chain: a
 * line effect; line < 0: none). MAME (cps2.cpp: the written line compared with its own line numbers, RASTER_ORIGIN
 * 16) takes the line; jtcps2 (bit 15: the counter loaded at once, then counted down a line at a time) the lines
 * from now. The board's form is not checked yet. */
uint16_t cps2_raster_chain(int line, int lines_from_now)
{
	if (line < 0) return 0x1ff;
#if RASTER_ORIGIN == 16
	(void)lines_from_now;
	return (uint16_t)(line + RASTER_ORIGIN);
#else
	(void)line;
	return (uint16_t)(0x8000 | lines_from_now);
#endif
}

void cps2_vblank(void)
{
	if (flip_due) { CPS2_REG16(0x8040E0) = bank; flip_due = 0; }   /* (a swap held for the blank: cps2_sprites_end) */
	for (int k = 0; k < 3; k++) { CPS2_CPSA(0x0C + 4 * k) = sx[k]; CPS2_CPSA(0x0E + 4 * k) = sy[k]; }
	if (!cps2_pal_hold) CPS2_CPSA(0x0A) = CPS2_PALETTE >> 8;    /* the palette copy, every frame (but one held) */
}
volatile uint8_t cps2_pal_hold;

volatile uint8_t cps2_pal_written;
void cps2_palette(int page, int index, const uint16_t *words, int n)
{
	volatile uint16_t *p = (volatile uint16_t *)CPS2_PALETTE + 0x200 * page + index;
	if (n > 0) {
		uint32_t m = cps2_pal_bits((unsigned)index >> 4, (unsigned)(index + n - 1) >> 4);
		cps2_pal_dirty[page] |= m;
		cps2_pal_stage[page] &= ~m;
	}
	while (n--) { p[CPS2_PAL_BASE] = *words; *p++ = *words++; }   /* copied into the palette RAM at the next
	                                                                * cps2_vblank(); the colours as made kept too */
	cps2_pal_written = 1;
}
uint32_t cps2_pal_dirty[4], cps2_pal_stage[4];

void cps2_sprites_begin(void)
{
	while (flip_due) ;                                /* (the swap not made yet: the writes would go to the list held) */
	cps2_obj = OBJRAM;
}
int cps2_sprites_used(void) { return (int)(cps2_obj - OBJRAM) / 4; }
int cps2_sprites_bank(void) { return bank; }       /* the bank the writes go to now (it flips at each end) */

/* The swap's time. MAME takes the shown bank whole at line 240 (cps2.cpp cps2_objram_latch); jtcps2 (the board's,
 * jtcps2_obj_frame.v) copies it a word every 17 pixels from line 64 (vdump $40, 50 lines into the picture) for 136
 * lines, from the bank the register names at that moment: a swap in those lines gives the copy the old list's start
 * and the new list's rest. Harmless while the two lists' last entries (the HUD block, the black bands) stand at the
 * same places and the new list's start there is not earlier (main.c bg3_sprites); a list that can't keep that sets
 * cps2_sprites_hold and its swap is made in the vertical blank (shown a frame later: MAME's latch comes first). The
 * next list's writes wait for that swap (cps2_sprites_begin). */
void cps2_sprites_end(void)
{
	volatile uint16_t *o = cps2_obj;
	o[0] = 0; o[1] = 0x8000; o[2] = 0; o[3] = 0xFF00;     /* end of list */
	bank ^= 1;
	cps2_sprites_ends++;
	if (cps2_sprites_hold) { cps2_sprites_hold = 0; flip_due = 1; return; }
	CPS2_REG16(0x8040E0) = bank;                       /* the new list is displayed from the next latch (line 240) */
}
