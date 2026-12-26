/* The stage sequence ($C0:B3AA): a task on the camera object $0D80 whose +00-02 is a pointer into the area's
 * sequence script. Each command is a byte (1-33, a jump table at $C0:B3E6) and its operands; a command that waits
 * yields and, when resumed, goes on only if the byte under the pointer is still its own (else it dispatches
 * whatever is there now). Command 0 ends the area: the next area's number into $0406, the task ends.
 * Commands not reached in the recordings stay not_ported (and $1B-$1D / > $21 are the game's own
 * "Stage Sequence Error"). */
#include "seq.h"
#include "stage.h"
#include "mem.h"
#include "obj.h"
#include "p3.h"

static inline int minus16(unsigned a, unsigned m) { return ((a - m) & 0x8000) != 0; }

static uint32_t sp(unsigned s) { return r8(s) | r8(s + 1) << 8 | (uint32_t)r8(s + 2) << 16; }
static unsigned sb(unsigned s, unsigned i) { return long8((sp(s) + i) & 0xFFFFFF); }
static unsigned sw(unsigned s, unsigned i) { return long16((sp(s) + i) & 0xFFFFFF); }
static void advance(unsigned s, unsigned n)           /* $B3B5: the pointer + n (24-bit) */
{
	unsigned c = r8(s) + n;
	w8(s, c);
	c = r8(s + 1) + (c >> 8);
	w8(s + 1, c);
	w8(s + 2, r8(s + 2) + (c >> 8));
}

/* the camera field a wait or a set looks at: $0D80 (bit 0) or $0D98, +04 (x) / +06 (y) */
static unsigned cam(unsigned b) { return b & 1 ? 0x0d80 : 0x0d98; }

uint32_t seq_task(uint32_t resume)
{
	unsigned s = task_obj();
	unsigned n = 0;
	switch (resume) {
	case 0xc0b3aa: goto dispatch;
	case 0xc0b4a6: if (sb(s, 0) != 0x02) goto next; goto op02_wait;
	case 0xc0b4e4: if (sb(s, 0) != 0x02) goto next; goto op02_back;
	case 0xc0b5b1: if (sb(s, 0) != 0x06) goto next; goto op06_wave;
	case 0xc0b5d0: if (sb(s, 0) != 0x06) goto next; goto op06_clear;
	case 0xc0b609: if (sb(s, 0) != 0x07) goto next; goto op07_wait;
	case 0xc0b65a: if (sb(s, 0) != 0x08) goto next; goto op08_wait;
	case 0xc0b69b: if (sb(s, 0) != 0x09) goto next; goto op09_wait;
	case 0xc0b819: if (sb(s, 0) != 0x10) goto next; goto op10_wait;
	case 0xc0b849: if (sb(s, 0) != 0x11) goto next; goto op11_wait;
	case 0xc0b9bd: if (sb(s, 0) != 0x19) goto next; goto op19_wait;
	case 0xc0b93c: if (sb(s, 0) != 0x17) goto next; goto op17_wait;
	case 0xc0ba0a: if (sb(s, 0) != 0x18) goto next; goto op1e_test;   /* (the 65816 tests $18 here: kept) */
	default: not_ported(resume);
	}
next:
	advance(s, n);
dispatch:
	for (;;) {
		unsigned op = sb(s, 0);
		switch (op) {
		case 0x00:                                    /* the area ends: the next area */
			w16(0x0406, sw(s, 1));
			return 0;
		case 0x02: {                                  /* wait for the camera to pass a point: bits 3-4 the field (+04
			                                         * / +06) and the way (up to it, or back down to it) */
			unsigned b = sb(s, 1), k = b & 0x18;
			w16(0x0dbc, cam(b) + (k == 0x00 || k == 0x08 ? 4 : 6));
			if (k == 0x08 || k == 0x10) goto op02_back;
		op02_wait:
			if (!minus16(r16(r16(0x0dbc)), sw(s, 2))) { n = 4; goto next; }
			return 0xc0b4a6;
		op02_back:                                    /* $B4D6: until the field is down to the point */
			if (!minus16(sw(s, 2), r16(r16(0x0dbc)))) { n = 4; goto next; }
			return 0xc0b4e4;
		}
		case 0x04: {                                  /* lock the camera's axes ($0F into +03) */
			unsigned b = sb(s, 1);
			if (b & 1) w8(0x0d83, 0x0f);
			if (b & 2) w8(0x0d9b, 0x0f);
			n = 2; goto next;
		}
		case 0x05:                                    /* the camera's locks */
			w8(0x0d83, sb(s, 1));
			w8(0x0d9b, sb(s, 2));
			n = 3; goto next;
		case 0x06:                                    /* wait for a wave ($0E26) to be cleared */
		op06_wave:
			if (sb(s, 1) != r8(0x0e26)) return 0xc0b5b1;
		op06_clear:
			if (r8(0x0e37)) return 0xc0b5d0;
			n = 2; goto next;
		case 0x07:                                    /* wait n frames */
			w16(0x0dbc, sw(s, 1));
		op07_wait: {
			unsigned a = (r16(0x0dbc) - 1) & 0xFFFF;
			if (a & 0x8000) { n = 3; goto next; }
			w16(0x0dbc, a);
			return 0xc0b609;
		}
		case 0x08:                                    /* start a BG copy (a $7E source + $8000) and wait for it */
			w16(0x0db6, sw(s, 1));
			w16(0x0db3, sw(s, 3) + 0x8000);
			w16(0x0db8, sw(s, 5));
			w8(0x0db5, 0x7e);
			w8(0x0dba, 0x07);
			return 0xc0b65a;
		op08_wait:
			if (r8(0x0dba)) return 0xc0b65a;
			n = 7; goto next;
		case 0x09:                                    /* a BG job of the main loop's mode 6 ($0DB6 / $0DB8), waited for */
			w16(0x0db6, sw(s, 1));
			w16(0x0db8, sw(s, 3));
			w8(0x0dba, 0x06);
			return 0xc0b69b;
		op09_wait:
			if (r8(0x0dba)) return 0xc0b69b;
			n = 5; goto next;
		case 0x0a: {                                  /* an entry in the main loop's BG queue ($0DC8 + $0DC4, 7 bytes) */
			unsigned x = r16(0x0dc4);
			if (minus16(x, 0x0038)) {
				w8(0x0dca + x, sb(s, 1));
				w16(0x0dcb + x, sw(s, 2));
				w16(0x0dcd + x, sw(s, 4));
				w16(0x0dc8 + x, sw(s, 6));
				w16(0x0dc4, x + 7);
			}
			n = 8; goto next;
		}
		case 0x0b: {                                  /* palette words into the buffer $1800 */
			w8(0x0000, sb(s, 1));
			w8(0x0001, sb(s, 2));
			w8(0x0002, sb(s, 3));
			unsigned x = (sb(s, 4) << 1) & 0xFF;
			w8(0x0004, sb(s, 5));
			w8(0x0005, 0);
			uint32_t src = r8(0) | r8(1) << 8 | (uint32_t)r8(2) << 16;
			unsigned y = 0;
			do {
				w16(0x1800 + x, long16((src + y) & 0xFFFFFF));
				y += 2;
				x += 2;
			} while (minus16(y, r16(0x0004)));
			w8(0x049a, r8(0x049a) + 1);
			n = 6; goto next;
		}
		case 0x0c:                                    /* $B741: two PPU register writes for the main loop ($1E88-$1E8C) */
			w8(0x1e88, 0x07);
			w8(0x1e89, sb(s, 1) | 0x40);
			w8(0x1e8a, 0x08);
			w8(0x1e8b, sb(s, 2) | 0x48);
			w8(0x1e8c, 0);
			n = 3; goto next;
		case 0x0d: {                                  /* set a camera field: +0A / +08 / +0C / +0E by bits 3-4 */
			static const uint8_t field[4] = { 0x0a, 0x08, 0x0c, 0x0e };
			unsigned b = sb(s, 1);
			unsigned f = field[(b >> 3) & 3];
			w16(0x0000, f);
			w16(cam(b) + f, sw(s, 2));
			n = 4; goto next;
		}
		case 0x0f: {                                  /* scripted players: their AI script, +00 bit 3 */
			unsigned b = sb(s, 1);
			w8(0x05aa, b);
			w8(0x06aa, b + 1);
			if (r8(0x0500) & 1) set8(0x0500, 0x08);
			if (r8(0x0600) & 1) set8(0x0600, 0x08);
			if (p3_on()) { so8(P3, 0xaa, b); set8(P3, 0x08); }   /* (arcade: P3 walks with P1's script) */
			n = 2; goto next;
		}
		case 0x10:                                    /* wait for the stage trigger $0DBE */
		op10_wait:
			if (sb(s, 1) != r8(0x0dbe)) return 0xc0b819;
			n = 2; goto next;
		case 0x11:                                    /* an event ($0424: run by its own task) and wait for its end */
			w8(0x0424, sb(s, 1));
			return 0xc0b849;                      /* (it yields before the first look) */
		op11_wait:
			if (r8(0x0424)) return 0xc0b849;
			n = 2; goto next;
		case 0x19:                                    /* the same with $0426 */
			w8(0x0426, sb(s, 1));
			return 0xc0b9bd;
		op19_wait:
			if (r8(0x0426)) return 0xc0b9bd;
			n = 2; goto next;
		case 0x12: {                                  /* $B86E: a byte into $041C and every object slot's +0E */
			unsigned b = sb(s, 1);
			w8(0x041c, b);
			for (unsigned o = 0x0500; o <= 0x0a00; o += 0x100) w8(o + 0x0e, b);
			if (p3_game()) w8(P3 + 0x0e, b);           /* (arcade: P3 too) */
			n = 2; goto next;
		}
		case 0x0e: {                                  /* $B7B3: a word into $040C / $0410 (+2: byte 1 bit 2) */
			unsigned b = sb(s, 1), x = b & 0x01 ? 0x040c : 0x0410;
			if (b & 0x04) x += 2;
			w16(x, sw(s, 2));
			n = 4; goto next;
		}
		case 0x13: {                                  /* $B88F: 9 bytes into $0436-$0440 (the stage's limits / params) */
			static const uint16_t to[9] = { 0x0436, 0x0437, 0x0438, 0x043a, 0x043b, 0x043c, 0x043e, 0x043f, 0x0440 };
			for (unsigned i = 0; i < 9; i++) w8(to[i], sb(s, 1 + i));
			n = 10; goto next;
		}
		case 0x14:                                    /* $B8CE: 3 bytes into $0439 / $043D / $0441 */
			w8(0x0439, sb(s, 1)); w8(0x043d, sb(s, 2)); w8(0x0441, sb(s, 3));
			n = 4; goto next;
		case 0x15:                                    /* $B8E9: the music ($1F0D, sound command 1) */
			w8(0x1f0d, sb(s, 1));
			snd_command(0x01, sb(s, 1));
			n = 2; goto next;
		case 0x16:                                    /* $B8FF: a sound effect (command $0A, a word) */
			snd_command(0x0a, sw(s, 1));
			n = 3; goto next;
		case 0x1a:                                    /* $B9E2: the music fades out (command 8: the driver's master
		                                               * volume to 0 over $3C steps) */
			snd_command(0x08, 0);
			n = 1; goto next;
		case 0x17: {                                  /* $B915: wait for the stage trigger $0DBE = byte 1 (then a jump to
		                                                 * bytes 2-4) or wave byte 5 cleared ($0E26, $0E37 0: bytes 6-8);
		                                                 * $FF: not that one */
		op17_wait:;
			unsigned y;
			if (sb(s, 1) != 0xff && sb(s, 1) == r8(0x0dbe)) y = 2;
			else if (sb(s, 5) != 0xff && sb(s, 5) == r8(0x0e26) && !r8(0x0e37)) y = 6;
			else return 0xc0b93c;
			w8(0x0000, sb(s, y)); w8(0x0001, sb(s, y + 1)); w8(0x0002, sb(s, y + 2));
			w8(s, r8(0x0000)); w8(s + 1, r8(0x0001)); w8(s + 2, r8(0x0002));
			n = 0; goto next;
		}
		case 0x18:                                    /* $B980: $0450-$0452 (a 24-bit pointer); set: $041B bit 6 */
			w8(0x0450, sb(s, 1)); w8(0x0451, sb(s, 2)); w8(0x0452, sb(s, 3));
			if (r8(0x0450) | r8(0x0451) | r8(0x0452)) set8(0x041b, 0x40);
			else clr8(0x041b, 0x40);
			n = 4; goto next;
		case 0x1e:                                    /* $B9EF: wait until the word at an address, masked, is a value */
		op1e_test:
			if ((r16(sw(s, 1)) & sw(s, 3)) == sw(s, 5)) { n = 7; goto next; }
			return 0xc0ba0a;
		case 0x20:                                    /* $BA46: OR a byte into work RAM */
			w8(sw(s, 1), r8(sw(s, 1)) | sb(s, 3));
			n = 4; goto next;
		case 0x21:                                    /* $BA60: a work RAM byte's bits set: a jump to a 24-bit address */
			if (r8(sw(s, 1)) & sb(s, 3)) {
				w8(0x0000, sb(s, 4)); w8(0x0001, sb(s, 5)); w8(0x0002, sb(s, 6));
				w8(s, r8(0x0000)); w8(s + 1, r8(0x0001)); w8(s + 2, r8(0x0002));
				n = 0; goto next;
			}
			n = 7; goto next;
		case 0x1f:                                    /* a byte into work RAM */
			w8(sw(s, 1), sb(s, 3));
			n = 4; goto next;
		default:
			if (op > 0x21 || (op >= 0x1b && op <= 0x1d)) not_ported(0xc0b428);   /* the game's own error */
			{
				static const uint16_t at[0x21] = {
					0xb43b, 0xb466, 0xb50c, 0xb56c, 0xb58c, 0xb5a1, 0xb5f2, 0xb62e, 0xb67f, 0xb6c0, 0xb6f7,
					0xb741, 0xb767, 0xb7b3, 0xb7de, 0xb809, 0xb83b, 0xb86e, 0xb88f, 0xb8ce, 0xb8e9, 0xb8ff,
					0xb915, 0xb980, 0xb9af, 0xb9e2, 0xb428, 0xb428, 0xb428, 0xb9ef, 0xba2f, 0xba46, 0xba60 };
				not_ported(0xc00000 | at[op - 1]);
			}
		}
	}
}
