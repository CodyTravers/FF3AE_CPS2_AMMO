#pragma once
#include <stdint.h>

uint32_t scenery_task(uint32_t resume);   /* $C0:BBCC: breakable scenery / floor triggers, one slice */
uint32_t bg_anim_task(uint32_t resume);   /* $C0:BA9F: the BG animation task (animated BG pieces), one slice */
