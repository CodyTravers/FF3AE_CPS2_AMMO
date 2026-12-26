#ifndef FF3_SCRIPT_H
#define FF3_SCRIPT_H
#include <stdint.h>

void vram_slot(void);                        /* $C0:747F */
uint32_t anim_script_task(uint32_t resume);  /* $C0:7AEA, one slice */

#endif
void held_spawn(unsigned o);                 /* $C0:7692 */
