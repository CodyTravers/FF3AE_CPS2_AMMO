#pragma once
#include <stdint.h>

uint16_t eeprom_read(unsigned addr);          /* word 0-63 */
int eeprom_write(unsigned addr, uint16_t v);  /* 1 when the part reported ready afterwards */
