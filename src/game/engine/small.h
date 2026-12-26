#ifndef FF3_SMALL_H
#define FF3_SMALL_H
#include <stdint.h>

/* the small objects: items and thrown weapons at $0B00-$0C50 (small.c) */
unsigned small_find(void);              /* $C0:CEDB: a free slot, 0 none */
void small_create(unsigned s);          /* $C0:CEF9: from the scratch $0002-$001D; $0000 the slot or $FFFF */
void small_vram(void);                  /* $C0:CFB1 */
uint32_t small_task(uint32_t resume);   /* $C0:C869 / $C0:C9B3, one slice */

#endif
