#ifndef FF3_ANIM_H
#define FF3_ANIM_H
#include <stdint.h>

void anim_start(unsigned o);      /* $C0:7A1D */
void anim_boxes(unsigned o);      /* $C0:7A78 */
void anim_release(unsigned o);    /* $C0:7995 */
uint32_t anim_ctl_task(uint32_t resume);     /* $C0:7504, one slice */

#endif
