#ifndef FF3_CHR_H
#define FF3_CHR_H
#include <stdint.h>

uint32_t chr_task(uint32_t resume);   /* $C0:4E7E, one slice */

int grab_reach(unsigned o, unsigned x);   /* $C0:6920 (reach in $0000, depth in $0002) */

#endif
