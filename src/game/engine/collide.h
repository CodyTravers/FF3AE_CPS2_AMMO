#ifndef FF3_COLLIDE_H
#define FF3_COLLIDE_H
#include "mem.h"

void obj_screen_pos(unsigned o);   /* $C0:A0DD */
unsigned map_at(void);             /* $C0:AA39 */
unsigned body_in_way(unsigned o);  /* $C0:A6B7 */
void obj_probe(unsigned o);        /* $C0:A229 */
void obj_bounds(unsigned o);       /* $C0:A24D */
void obj_move_check(unsigned o);   /* $C0:A2D2 */
void obj_edge(unsigned o);         /* $C0:A67F */
void obj_height(unsigned o);       /* $C0:A15B */
void obj_apply_move(unsigned o);   /* $C0:A76E */
void obj_ground(unsigned o);       /* $C0:AB26 */
void obj_move_by(unsigned o);      /* $C0:A827 */

#endif
