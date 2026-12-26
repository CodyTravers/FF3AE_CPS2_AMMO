#ifndef FF3_SPAWN_H
#define FF3_SPAWN_H
#include <stdint.h>

void chr_init(unsigned x);             /* $C0:1DF4 */
uint32_t spawn_task(uint32_t resume);  /* $C0:6F63, one slice */

#endif
