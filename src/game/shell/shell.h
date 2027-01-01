#pragma once
#include <stdint.h>
#include "../engine/mem.h"
/* The SNES's shell (bank $EC): the cutscenes' frame loop, ported for M3 (docs/m3.md). */
void shell_enter(void);                  /* $EC:0000: the entry from the game ($1F00 the request) */
uint32_t shell_frame(uint32_t resume);   /* one pass of the loop $EC:027F: $EC:027F next, 0 when it ends */

/* The shell's reads of what it unpacked (its script and sprite pieces in bank $7F, its sprite set from $7E:2000 on,
 * the pictures): work RAM on the host (mem.h long8); on CPS-2 (work RAM up to $8000) the platform's shell_hi8,
 * from the blocks' pre-unpacked ranges in ROM (shell_unpack records where each block went) */
#if RAM_SIZE > 0x10000u
static inline unsigned sl8(uint32_t a) { return long8(a); }
#else
unsigned shell_hi8(uint32_t a);
static inline unsigned sl8(uint32_t a)
{
	unsigned bank = a >> 16 & 0xff;
	if (bank == 0x7f || (bank == 0x7e && (a & 0xffff) >= 0x2000)) return shell_hi8(a);
	return long8(a);
}
#endif
static inline unsigned sl16(uint32_t a) { return sl8(a) | sl8((a + 1) & 0xffffff) << 8; }
/* the bytes the shell reads from a on (sl8 of a + i, i < *n): where the platform has them in one place (CPS-2:
 * shell_span, one of the blocks' ranges or one bank of the cart) a pointer to them and how many in *n, else 0; sl_run:
 * n of them (n <= 8), else copied into buf by sl8 */
#if RAM_SIZE > 0x10000u
static inline const uint8_t *shell_span(uint32_t a, unsigned *n) { (void)a; (void)n; return 0; }
#else
const uint8_t *shell_span(uint32_t a, unsigned *n);
#endif
static inline const uint8_t *sl_run(uint32_t a, unsigned n, uint8_t *buf)
{
	unsigned k;
	const uint8_t *p = shell_span(a, &k);
	if (p && k >= n) return p;
	for (unsigned i = 0; i < n; i++) buf[i] = (uint8_t)sl8((a + i) & 0xffffff);
	return buf;
}
static inline unsigned r7f(unsigned o) { return sl8(0x7f0000u | (o & 0xffffu)); }
void shell_unpack(uint32_t src, uint32_t dst);  /* CPS-2 only (RAM_SIZE <= $10000): the unpack of src to dst */

/* the platform's side (no-ops in the host harness): the PPU writes the shell makes */
void shell_wait_frame(void);                               /* $EC:023B's wait for the vertical blank */
void shell_ppu(unsigned reg, unsigned v);                  /* a PPU / DMA register write ($21xx, $42xx, $43xx) */
void shell_scroll(void);                                   /* $EC:03DB: the BG scrolls from $0404-$0419, $043F */
void shell_brightness(unsigned v);                         /* $2100: bit 7 forced blank, bits 0-3 brightness */
void shell_vram_dma(unsigned vaddr, uint32_t src, unsigned bytes);   /* $EC:1687 */
void shell_cgram_dma(unsigned index, uint32_t src, unsigned bytes);  /* $EC:16BE */
void shell_vram_fill(unsigned vaddr, unsigned bytes);                /* $EC:16EF: zeros */
void shell_vram_word(unsigned vaddr, unsigned v);                    /* a map word ($2116 / $2118) */
void shell_vram_byte(unsigned vaddr, unsigned v, int hi);            /* one byte of a word ($2118 / $2119 alone: the
                                                                      * intro's mode-7 map and tiles) */
void shell_cgram_fill(unsigned index, unsigned bytes);               /* CGRAM zeros ($EC:020B) */
unsigned shell_vram_read(unsigned vaddr);                            /* a word read back ($2139 / $213A) */
unsigned shell_joy(unsigned x);                                      /* the pads' auto-read bytes $4218 + x (x 0-3:
                                                                        * pad 1 low, high, pad 2 low, high) */

/* the shell's parts, each file its own (shell.c: the steps and the script; shell_fx.c: the effects and the
 * sprites, $EC:7024; shell_loop.c: the frame loop's other parts) */
void shell_effects(void);                       /* $EC:7024: the effect slots $05BD-$05DC */
unsigned shell_fx_alloc(unsigned type);         /* $EC:7097: a slot for effect type (A): its index (Y, $05BB) */
void shell_fx_free(void);                       /* $EC:7118: the slot $05BB freed */
void shell_cgram_queue(void);                   /* $EC:1B71: a CGRAM queue entry from $00 (colour), $02 (size),
                                                 * $04 / $06 (source) */
void shell_ab84(void);                          /* the loop's parts, in order (shell.c shell_frame) */
void shell_0b9c(void);
void shell_0cb0(void);
void shell_0e40(void);
void shell_0e74(void);
void shell_0eca(void);
void shell_02f0(void);                          /* the pads ($20-$2C) */
void shell_04aa(void);
void shell_0635(void);
void shell_06f7(void);
void shell_543a(void);
void shell_091b(void);
void shell_0fda(void);
void shell_047d(void);
/* shell.c's routines the ending's steps share (shell_end.c) */
void shell_vblank(void);                        /* $EC:023B */
void shell_fade_out(unsigned a, unsigned y);    /* $EC:038E */
void shell_0fa6(void);
void shell_0fbb(void);
void shell_0f1a(void);
void shell_unpack_to(uint32_t src, uint32_t dst);
void shell_dma_params(unsigned a, unsigned src, unsigned bank, unsigned n);
int shell_end_step(unsigned at);                /* shell_end.c: the ending's steps ($0429 $39-$42) by their routine;
                                                 * 0 when at is none of them */
unsigned shell_mul8(unsigned a, unsigned y);    /* $EC:0604: (A & $FF) x (Y & $FF) by the SNES multiplier */
unsigned shell_div(unsigned a, unsigned y, unsigned *rem);   /* $EC:0618: A / (Y & $FF) by the SNES divider */
/* shell_end.c's helpers the intro's steps share */
void shell_vram_fill_p(unsigned v, unsigned n);  /* $EC:16EF (its parameters in $00 / $02) */
void shell_vram_dma_p(unsigned v, uint32_t src, unsigned n);    /* $EC:1687 / $EC:16BE with $18-$1E set */
void shell_cgram_dma_p(unsigned c, uint32_t src, unsigned n);
void shell_regs_1d6b(void);                     /* $EC:1D6B: the menus' BG registers */
void shell_text_line(unsigned at, unsigned src, unsigned pal);  /* $EC:1783 */
void shell_picture_0(void);                     /* $EC:19AB: the picture at $7F:0000 placed */
void shell_fade_in(unsigned y);                 /* $EC:0321 */
/* shell_intro.c: the power-on entry's PPU set-up ($EC:00AD, $01BE, $020B, $018D), the intro's steps ($43 / $44, 0 / 1,
 * $0C-$0F) by their routine (0 when at is none of them) */
void shell_power_on(void);
int shell_intro_step(unsigned at);
/* shell_cont.c: the continue's steps ($1F00 = $10: $0429 $24-$2C) by their routine (0 when at is none of them) */
int shell_cont_step(unsigned at);
/* the parts of shell.c / shell_fx.c the continue shares */
void shell_window_tables(void);                 /* $EC:5FE5: window 1's rectangle $00-$06 by HDMA */
void shell_dma_entry(void);                     /* $EC:7412: a DMA queue entry ($00 the offset, $0533 the slot) */
void shell_pieces(unsigned f);                  /* $EC:74CD: frame f's pieces into the list ($05BB the slot) */
