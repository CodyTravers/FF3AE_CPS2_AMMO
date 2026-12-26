#ifndef FF3_STAGE_H
#define FF3_STAGE_H

void unpack(void);        /* $C0:E81D */
void load_script(void);   /* $C0:E0FA */
void bg_scroll(void);     /* $C0:15AA */
void stage_load(void);    /* $C0:1687 */
void curtain_step(void);     /* $C0:30A2: the picture's lines open from the middle ($0415 / $0416) */
void hdma_strip_ptr(void);   /* $C0:222C: the strip effect's table pointers ($0463: area $0A) */
void hdma_strip(void);       /* $C0:2266: the strip effect's next buffer (BG2HOFS a line, $1400 / $1600) */
void snd_command(unsigned cmd, unsigned arg);   /* the platform's: $C0:E09C */
/* the platform's: the SNES writes straight to VRAM in the stage's scene lists ($C0:D49D): a word at a VRAM word
 * address, a copy from the cart (the DMA) */
void vram_put(unsigned vaddr, unsigned v);
void vram_copy(unsigned long src, unsigned vaddr, unsigned bytes);

#endif
