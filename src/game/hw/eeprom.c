/* The CPS-2 board's 93C46 serial EEPROM, 16-bit words (64 of them): MAME 0.264 cps2.cpp (EEPROM_93C46_16BIT; the
 * EEPROMOUT port: $804040 bits 12 DI, 13 CLK, 14 CS; IN2 bit 0 DO) and machine/eepromser.cpp (a start bit on a rising
 * clock after CS rose, 2 opcode bits and 6 address bits; READ: a dummy 0 then 16 bits, MSB first, one per rising
 * clock; WRITE after EWEN; the busy / ready state on DO while CS is high). The low byte of $804040 is the Z80's
 * release (bit 3) and the coin counters: every write keeps bit 3 set (the sound runs). */
#include "cps2.h"
#include "eeprom.h"

#define EE_DI  0x1000
#define EE_CLK 0x2000
#define EE_CS  0x4000
#define EE_KEEP 0x00F8                         /* the Z80 running (bit 3), coins 1-4 not locked out (bits 4-7) */

static void out(unsigned v)
{
	CPS2_REG16(0x804040) = (uint16_t)(EE_KEEP | v);
	for (volatile int i = 0; i < 4; i++) ;   /* (a few us: the part's timing; MAME needs only distinct writes) */
}
static unsigned do_bit(void) { return CPS2_IN2 & 1; }
static void send(unsigned v, int n)          /* n bits of v, MSB first, CS held */
{
	for (int i = n - 1; i >= 0; i--) {
		unsigned di = (v >> i) & 1 ? EE_DI : 0;
		out(EE_CS | di);
		out(EE_CS | di | EE_CLK);
		out(EE_CS | di);
	}
}
static void command(unsigned bits9)           /* start bit, opcode, address: 9 bits */
{
	out(0);
	out(EE_CS);
	send(bits9, 9);
}
static int wait_ready(void)
{
	out(0);
	out(EE_CS);
	for (int i = 0; i < 20000; i++) if (do_bit()) { out(0); return 1; }
	out(0);
	return 0;
}

uint16_t eeprom_read(unsigned addr)
{
	command(0x180 | (addr & 0x3f));            /* 1 10 aaaaaa */
	unsigned v = 0;
	for (int i = 0; i < 16; i++) {
		out(EE_CS | EE_CLK);
		v = v << 1 | do_bit();
		out(EE_CS);
	}
	out(0);
	return (uint16_t)v;
}

int eeprom_write(unsigned addr, uint16_t v)
{
	command(0x130);                             /* 1 00 11xxxx: EWEN */
	out(0);
	command(0x140 | (addr & 0x3f));            /* 1 01 aaaaaa */
	send(v, 16);
	return wait_ready();
}
