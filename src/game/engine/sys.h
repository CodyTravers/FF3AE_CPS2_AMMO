#ifndef FF3_SYS_H
#define FF3_SYS_H

unsigned rng(void);                    /* $C0:EC75 */
void sfx_push(void);                   /* $C0:AD76, the effect in $0000 */
void hud_push(unsigned o, unsigned x); /* $C0:AD0F */

void score_add(unsigned p);            /* $C0:36FC */
void score_extend(unsigned p);         /* $C0:8E55 */
void meter_add(unsigned x, unsigned n);/* $C0:9D60 */
void score_hit(unsigned o, unsigned x);  /* $C0:9D08 */
void score_kill(unsigned o, unsigned x); /* $C0:9D2E */

/* The CPS-2 build keeps no sprite DMA queue ($0FC0: an object's frame change queues its chunks there on the SNES, the
 * main loop sends and clears it each pass). The BG animation task waits while it is busy; the platform follows it
 * (game/cps2/main.c): sprite_queue_note when a frame change would queue chunks, sprite_queue_busy for the task.
 * Weak defaults (scenery.c): nothing, and not busy (the harness gives the task the SNES's own $0FC0). */
void sprite_queue_note(void);
int sprite_queue_busy(void);

#endif
