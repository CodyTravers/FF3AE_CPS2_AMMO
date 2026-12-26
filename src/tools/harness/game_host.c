/* The game on the host (game/engine/game.c, the CPS-2 build's configuration): the stage start and N frames with
 * a pad script, printing the players' and enemies' state, for debugging the 68000 program's logic away from MAME.
 * usage: game_host <cart> <frames> [every n] [pad1 schedule: from-to:hexbits,...] */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../game/engine/game.h"
#include "../../game/engine/mem.h"
#include "../../game/engine/obj.h"

uint8_t ram[RAM_SIZE] __attribute__((aligned(2)));
static uint8_t *cart;
static long cart_size;
uint8_t cart8(uint32_t a)
{
	long o = (long)(a >> 16 & 0x3F) << 16 | (a & 0xFFFF);
	return o < cart_size ? cart[o] : 0;
}
const uint8_t *cart_ptr(uint32_t a) { return cart + ((long)(a >> 16 & 0x3F) << 16 | (a & 0xFFFF)); }
static jmp_buf jb;
static uint32_t np_last;
static long np_n;
void not_ported(uint32_t pc) { np_last = pc; np_n++; longjmp(jb, 1); }
int run_slice(TaskFn fn, uint32_t pc, uint32_t *yield)
{
	if (setjmp(jb)) return 0;
	*yield = fn(pc);
	return 1;
}
void snd_command(unsigned c, unsigned a) { (void)c; (void)a; }
void vram_put(unsigned v, unsigned w) { (void)v; (void)w; }
void vram_copy(unsigned long s, unsigned v, unsigned n) { (void)s; (void)v; (void)n; }
void cps_object(unsigned o, unsigned f) { (void)o; (void)f; }
void cps_object2(unsigned o, unsigned f) { (void)o; (void)f; }

int main(int argc, char **argv)
{
	FILE *f = fopen(argv[1], "rb");
	fseek(f, 0, SEEK_END); cart_size = ftell(f); fseek(f, 0, SEEK_SET);
	cart = malloc(cart_size);
	if (fread(cart, 1, cart_size, f) != (size_t)cart_size) return 2;
	int frames = atoi(argv[2]), every = argc > 3 ? atoi(argv[3]) : 60;
	const char *sched = argc > 4 ? argv[4] : "";
	game_options();
	game_stage_start();
	for (int fr = 1; fr <= frames; fr++) {
		uint16_t p1 = 0;
		for (const char *s = sched; *s; ) {
			int a, b; unsigned v, n = 0;
			if (sscanf(s, "%d-%d:%x%n", &a, &b, &v, &n) == 3) { if (fr >= a && fr <= b) p1 |= v; s += n; if (*s == ',') s++; }
			else break;
		}
		game_frame(p1, 0, 0);
		if (fr % every == 0) {
			printf("f%5d time %02x/%02x 0404 %02x np %ld %06x |", fr, r8(0x0405), r8(0x0404), r8(0x0404), np_n, np_last);
			if (getenv("TRACE_P1")) {
				uint32_t e4 = o24(0x0500, 0xe4);
				printf(" e4 %06x [%02x %02x %02x %02x %02x %02x %02x] ab %04x 48 %02x 24 %04x 0002 %04x 0004 %04x\n", e4,
				       long8(e4), long8(e4 + 1), long8(e4 + 2), long8(e4 + 3), long8(e4 + 4), long8(e4 + 5), long8(e4 + 6),
				       o16(0x0500, 0xab), o8(0x0500, 0x48), o16(0x0500, 0x24), r16(2), r16(4));
			}
			for (unsigned o = 0x0500; o <= 0x0a00; o += 0x100)
				if (r8(o) & 1)
					printf(" %04x:%02x a%02x x%04x y%04x hp%d aa%02x a9%02x |", o, r8(o), o8(o, 0x02), o16(o, 0x34),
					       o16(o, 0x36), o16(o, 0x58), o8(o, 0xaa), o8(o, 0xa9));
			printf("\n");
		}
	}
	return 0;
}
