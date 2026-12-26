#ifndef FF3_FRAME_H
#define FF3_FRAME_H

void rng_churn(void);     /* $C0:14AA */
void ai_turn(void);       /* $C0:1572 */
void stage_clock(void);   /* $C0:1623 */
void sfx_consume(void);   /* $C0:277E */
void bg_copy_step(void);  /* $C0:245B: the sequence's BG copies, a step a frame */
void bg_copy_done(unsigned kind, unsigned vram);   /* the platform's (weak default: nothing) */

#endif
