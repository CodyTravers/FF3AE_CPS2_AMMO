#ifndef FF3_STEP_H
#define FF3_STEP_H
#include "mem.h"

unsigned step_pieces(unsigned o, unsigned x);   /* $C0:A019 */
void step_pieces_call(Regs *r);
void obj_step(unsigned o);                     /* $C0:9D81 */
unsigned obj_sprite(unsigned o);               /* its sprite half */
#if !FF3_SNES_VIDEO && defined(__mc68000__) && !defined(SPRITE_C)
#define OBJ_SPRITE_C obj_sprite_c                /* (the 68000: obj_sprite in 68000, main.c; the C its reference) */
unsigned obj_sprite_c(unsigned o);
#else
#define OBJ_SPRITE_C obj_sprite
#endif

#endif
