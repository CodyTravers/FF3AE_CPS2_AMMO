/* FF3 Arcade Edition for CPS-2: the game program (Milestone 1: stage 1).
 *
 * The game is FF3's own logic in C (game/engine: every routine matched against Mesen2 recordings), run the way the
 * SNES runs it: the stage load ($C0:1687) and its task table ($C0:1138), then each frame the main loop's logic
 * (the sound effects, the pads, the RNG churn, the AI's turn) and every task in table order through its port. The
 * presentation is the CPS-2's own: the objects from their frames converted from the cart (tools/cps2/
 * game_assets.py), widened 3/2; BG1 on scroll2 streamed by columns, BG2 on scroll3; the HUD on scroll1.
 * The frame meter and the engine's state go to $FFF800 for MAME Lua (tools/cps2/m0_meter.lua's layout).
 */
#include <stdint.h>
#include "assets.h"
#include "cps2.h"
#include "../engine/mem.h"
#include "../engine/p3.h"
#include "../arcade/dips.h"
#include "eeprom.h"
#include "../engine/obj.h"
#include "../engine/anim.h"
#include "../engine/script.h"
#include "../engine/chr.h"
#include "../engine/hit.h"
#include "../engine/camera.h"
#include "../engine/spawn.h"
#include "../engine/stage.h"
#include "../engine/frame.h"
#include "../engine/game.h"
#include "../engine/flow.h"
#include "../engine/collide.h"
#include "../engine/step.h"
#include "arcade.h"

extern void watchdog(void);
static volatile uint32_t vbl;
uint8_t ram[RAM_SIZE] __attribute__((aligned(2)));

struct meter { uint16_t load, objects; uint32_t frame; uint16_t worst, dropped; uint32_t np_pc, np_count; };
#define METER (*(volatile struct meter *)0xFFF800)
/* The LOAD line on screen (row 26: the load per mille, the last not-ported pc; read off the MiSTer's recordings) in
 * test builds only (the ruling "Hide in releases"): -DBOT, PROF_BENCH and the debug starts, or -DLOAD_METER=1;
 * -DLOAD_METER=0 hides it there too. The meter at $FFF800 is kept in every build (MAME Lua reads it). */
#ifndef LOAD_METER
#if defined(BOT) || defined(PROF_BENCH) || defined(START_AREA) || defined(TEST_WEAKEN) || defined(TEST_ENDING)
#define LOAD_METER 1
#else
#define LOAD_METER 0
#endif
#endif

/* the raster split (bg_draw: an area's IRQ line $0419 and routine $041A): scroll3's values below the line, set at
 * the line by raster(); the pending ones latched here with the frame's other scroll values */
static volatile uint16_t split_x, split_y;
static volatile int split_line = -1;
static uint16_t split_x_next, split_y_next;
static int split_line_next = -1;
/* the strip effect (area $0A: the SNES's HDMA writes BG2HOFS a line from the buffer $C0:2266 fills): scroll3's x
 * changed by a chain of raster interrupts at the lines where it changes; bg_draw builds the next frame's chain in
 * the strip not shown, the vertical blank takes it */
#define STRIP_MAX 96
/* per interrupt: scroll3's x, then CPS-B +$10 for the next one (cps2_raster_chain), precomputed: the handler is
 * a few moves (MAME: ~60 interrupts a frame in area $0A) */
static struct strip { int first; uint16_t n, w[2 * STRIP_MAX]; } strip[2];
static volatile uint8_t strip_cur, strip_next;
static const uint16_t *volatile strip_p;              /* the chain's next pair; 0: the split */
void raster(void)
{
	const uint16_t *p = strip_p;
	if (p) { CPS2_CPSA(0x14) = p[0]; CPS2_CPSB(0x10) = p[1]; strip_p = p + 2; return; }
	CPS2_CPSA(0x14) = split_x; CPS2_CPSA(0x16) = split_y;
}
void vblank(void)
{
	vbl++;
	cps2_vblank();
	split_x = split_x_next; split_y = split_y_next; split_line = split_line_next;
	strip_cur = strip_next;
	const struct strip *s = &strip[strip_cur];
	strip_p = split_line < 0 && s->n ? s->w : 0;
	cps2_raster_line(strip_p ? s->first : split_line);
}
static void strip_off(void)
{
	unsigned w = strip_cur ^ 1;
	strip[w].n = 0;
	strip_next = (uint8_t)w;
}

/* the cart's banks (game_assets.py): the engine reads them through these */
/* (cart_ptr / cart8 are inline in game/engine/mem.h: bank_base from game_assets.py; every bank the engine
   reads is there) */

/* a path the port does not cover yet: the slice is dropped (its task keeps its resume point) */
extern void *game_np_buf[5];                         /* game.c's guard, armed once a frame by run_tasks */
void not_ported(uint32_t pc)
{
	METER.np_pc = pc;
	METER.np_count++;
	__builtin_longjmp(game_np_buf, 1);
}

/* FF3's sound commands ($C0:E09C: A the command, Y the argument) to the QSound player on the Z80
 * (tools/sound/z80/qsgame.c): an entry in its ring (shared RAM $C020 + 4k: command, argument low / high), then
 * the head ($C001) */
static unsigned snd_head;
uint8_t snd_mute;                                        /* (arcade.c: the demo without DEMO SOUNDS) */
void snd_command(unsigned cmd, unsigned arg)
{
	if (snd_mute) return;
	unsigned k = snd_head & 15;
	CPS2_QRAM(0x20 + 4 * k) = (uint16_t)(cmd & 0xff);
	CPS2_QRAM(0x21 + 4 * k) = (uint16_t)(arg & 0xff);
	CPS2_QRAM(0x22 + 4 * k) = (uint16_t)(arg >> 8 & 0xff);
	snd_head = (snd_head + 1) & 15;
	CPS2_QRAM(0x01) = (uint16_t)snd_head;
}
/* The Z80 out of reset first: the shared RAM ($618000) is not reachable while it is held (MAME allows it, jtcps2's
 * 68000 stalls on the access for good). Then the ring emptied and $C01F = $5A: the player waits for that before
 * it reads the ring, so a stale head from power-on is never taken for commands. */
static void snd_init(void)
{
	CPS2_Z80_RUN();
	for (unsigned k = 0; k < 0x60; k++) CPS2_QRAM(k) = 0;
	snd_head = 0;
	CPS2_QRAM(0x1f) = 0x5a;
}

/* ---------------------------------------------------------------- objects to draw, by depth */
#define DRAW_MAX 48
static struct { int16_t x, y; uint16_t depth, sf; uint8_t pal, flip; } draws[DRAW_MAX];
/* (sf: the frame as one index, set * SPR_FRAMES + frame, into the flat tables below: no product a lookup; 0 not drawn,
 * set 0's frames being none) */
#define SPR_FIRST(sf) ((&spr_first[0][0])[sf])
#define SPR_CLIP_OF(sf) ((&spr_clip_of[0][0])[sf])
/* (flip: bit 7 x, bit 6 y; bit 0 the draw's SNES priority is 3, bit 1 it is 0 or 1: draw_hi_next) */
static int ndraws;
/* the blink (the SNES OAM builder $C0:2F53: a depth block with flag bit 1 counts its header's byte 2 up and shows only
 * when it comes out odd): per draw in the order made (the order the SNES allocates its headers, 8 bytes each from
 * $0350), bit 0 the flag, bit 1 a small object (its own clip rule); resolved in draw_blink before the sort */
static uint8_t draw_bl[DRAW_MAX];
static uint8_t draw_bl_any, draw_bl_next;
static void bg_front_layers(int top, int bottom);
/* the draw's SNES priority: 1 for 3 (over every BG's front pixels), 0 for 2 (under them), 2 for 0 or 1 (under every
 * BG1 / BG2 pixel: an enemy waiting behind a door, area $16 / $1B; an item a priority-0 object dropped): those the
 * SNES shows only where both BGs are clear, which FF3's areas never are where they stand, so not drawn */
static uint8_t draw_hi_next;
static const uint8_t draw_pri_of[4] = { 2, 2, 0, 1 };
static uint8_t draw_pri_seen;                        /* (the frame's draws: bit 0 one of priority 2, 1 of 3, 2 of 0-1) */
/* The draws CPS-2 could not make, at $FFF8C0 for MAME Lua (mame_play.lua's draws.tsv): counts by
 * why (a set past the converted ones, a frame past its set's table, a frame with nothing converted, the draw list
 * full, the sprite list full), the last one's object (its slot; a small object's $0Bxx), set << 8 | frame, why
 * (1-5 as the counts) and the frame (METER's). Only the rejecting paths count (no cost to a draw made). */
struct draw_miss { uint16_t n[5], obj, sf, why; uint32_t at; };
#define DRAW_MISS (*(volatile struct draw_miss *)0xFFF8C0)
static unsigned draw_o;                                /* the object being drawn (for the miss record) */
static __attribute__((noinline, cold)) void draw_missed(unsigned why, unsigned set, unsigned frame)
{
	DRAW_MISS.n[why - 1]++;
	DRAW_MISS.obj = (uint16_t)draw_o; DRAW_MISS.sf = (uint16_t)(set << 8 | (frame & 0xff)); DRAW_MISS.why = (uint16_t)why;
	DRAW_MISS.at = METER.frame;
}
/* an entry at the SNES screen position the object step left in $0002 / $0004 (flip: bit 7 x, bit 6 y) */
static inline __attribute__((always_inline)) void draw_add(unsigned set, unsigned frame, unsigned pal, unsigned flip,
	unsigned depth)   /* (inlined in its three callers: the speed pass 2) */
{
	if (!set) return;                                  /* (no frame shown yet) */
	if (set >= SPR_SETS) { draw_missed(1, set, frame); return; }
	if (frame >= SPR_FRAMES) { draw_missed(2, set, frame); return; }
	unsigned sf = set * SPR_FRAMES + frame;
	if (SPR_FIRST(sf) == 0xFFFFFFFF) { draw_missed(3, set, frame); return; }
	if (ndraws >= DRAW_MAX) { draw_missed(4, set, frame); return; }
	draws[ndraws].x = (int16_t)r16(0x0002);
	draws[ndraws].y = (int16_t)r16(0x0004);
	draws[ndraws].depth = (uint16_t)depth;
	draws[ndraws].sf = (uint16_t)sf;
	draws[ndraws].pal = pal;
	draws[ndraws].flip = (uint8_t)(flip | draw_hi_next);
	draw_pri_seen |= (uint8_t)(1u << draw_hi_next);
	draw_bl[ndraws] = draw_bl_next;
	if (draw_bl_next & 1) draw_bl_any = 1;
	ndraws++;
}
void cps_object(unsigned o, unsigned flip)
{
	draw_o = o;
	draw_hi_next = draw_pri_of[o8(o, 0x0e) & 3];        /* (+0E: the OAM priority, $C0:9Exx's attribute) */
	draw_bl_next = o16(o, 0x20) || (o8(o, O_FLAGS) & 0x02);   /* (the SNES's block flag: +20 / +21, +00 bit 1) */
	draw_add(o8(o, 0xc9), o8(o, 0xca), o == P3 ? 16 : o8(o, 0x0d) & 7, flip, o16(o, O_Y));   /* (P3: its own palette, 16) */
}
/* the second sprite (op $09): its palette +72 (P3's own, 16, when +72 is its +0D: the op's "the object's palette"),
 * its depth the object's + +6C ($9F5B) */
void cps_object2(unsigned o, unsigned flip)
{
	unsigned pal = o == P3 && o8(o, 0x72) == o8(o, 0x0d) ? 16 : o8(o, 0x72) & 7;
	draw_o = o | 1;                                    /* (odd: the second sprite) */
	draw_hi_next = draw_pri_of[o8(o, 0x0e) & 3];
	draw_bl_next = o16(o, 0x20) || ((o8(o, O_FLAGS) | o8(o, 0x08)) & 0x02);
	draw_add(o8(o, 0xf9), o8(o, 0xfa), pal, flip, o16(o, O_Y) + o16(o, 0x6c));
}
#ifndef SPRITE_C
/* (the speed pass 5) obj_sprite (step.c's C, obj_sprite_c, is the reference) in 68000: obj_screen_pos ($0002 / $0004,
 * +69's shake), the flip and attribute bits ($0000, $0006), then cps_object's draw (the C's ~1,600 cycles a call, ~5 a
 * frame: its 32-bit arithmetic, the set x 225 and the 10-byte entry by shifts, the globals by absolute longs). A draw
 * the C would not make, or would miss (no set, a set or frame past the tables', a frame not converted, the list full),
 * goes to cps_object in C with the scratch as written (its misses' records as before). draw_o, draw_hi_next and
 * draw_bl_next are draw_add's inputs only (and draw_missed's, which the fast path never reaches): not written there. */
unsigned obj_sprite(unsigned o)
{
	uint8_t *s = &ram[o];
	unsigned f;
	__asm__ volatile(
		/* obj_screen_pos: $0002 = (x +- +30 - camera x) >> 4 (12 bits, signed: the 16-bit word's arithmetic shift) */
		"	move.w 0x34(%[s]),%%d1\n"
		"	move.w 0x30(%[s]),%%d2\n"
		"	btst #7,1(%[s])\n"
		"	jeq 1f\n"
		"	neg.w %%d2\n"
		"1:	add.w %%d2,%%d1\n"
		"	sub.w 0xd84(%[r]),%%d1\n"
		"	asr.w #4,%%d1\n"
		"	move.b 0x68(%[s]),%%d2\n"            /* +69: a shake counts down; odd: 2 px against the facing */
		"	jeq 3f\n"
		"	subq.b #1,%%d2\n"
		"	move.b %%d2,0x68(%[s])\n"
		"	btst #0,%%d2\n"
		"	jeq 3f\n"
		"	subq.w #2,%%d1\n"
		"	btst #7,1(%[s])\n"
		"	jeq 3f\n"
		"	addq.w #4,%%d1\n"
		"3:	move.w %%d1,2(%[r])\n"
		/* $0004 = (y - camera y - +38 - +32, less $040E's low 12 bits with +09 bit 3) >> 4 */
		"	moveq #0,%%d2\n"
		"	btst #3,8(%[s])\n"
		"	jeq 4f\n"
		"	move.w 0x40e(%[r]),%%d2\n"
		"	and.w #0x0fff,%%d2\n"
		"	neg.w %%d2\n"
		"4:	add.w 0x36(%[s]),%%d2\n"
		"	sub.w 0xd86(%[r]),%%d2\n"
		"	sub.w 0x38(%[s]),%%d2\n"
		"	sub.w 0x32(%[s]),%%d2\n"
		"	asr.w #4,%%d2\n"
		/* the flips f = (+00 ^ +05) & $C0 into $0000; $0006: y flip $80 (and y up 128), x flip $40, +0E / +0D / +23 */
		"	moveq #0,%[f]\n"
		"	move.b 1(%[s]),%[f]\n"
		"	move.b 4(%[s]),%%d3\n"
		"	eor.b %%d3,%[f]\n"
		"	and.b #0xc0,%[f]\n"
		"	move.b %[f],1(%[r])\n"
		"	moveq #0,%%d3\n"
		"	btst #6,%[f]\n"
		"	jeq 5f\n"
		"	move.b #0x80,%%d3\n"
		"	sub.w #0x80,%%d2\n"
		"5:	move.w %%d2,4(%[r])\n"
		"	tst.b %[f]\n"
		"	jpl 6f\n"
		"	or.b #0x40,%%d3\n"
		"6:	move.b 0xf(%[s]),%%d4\n"
		"	lsl.b #3,%%d4\n"
		"	or.b 0xc(%[s]),%%d4\n"
		"	add.b %%d4,%%d4\n"
		"	or.b 0x22(%[s]),%%d4\n"
		"	or.b %%d4,%%d3\n"
		"	move.b %%d3,7(%[r])\n"
		/* cps_object's draw: set +C9, frame +CA, the frame converted, room in the list (else the C) */
		"	moveq #0,%%d3\n"
		"	move.b 0xc8(%[s]),%%d3\n"
		"	jeq 8f\n"
		"	cmp.w %[nsets],%%d3\n"
		"	jcc 8f\n"
		"	moveq #0,%%d4\n"
		"	move.b 0xcb(%[s]),%%d4\n"
		"	cmp.w %[nfr],%%d4\n"
		"	jcc 8f\n"
		"	mulu.w %[nfr],%%d3\n"
		"	add.w %%d4,%%d3\n"                  /* sf = set * SPR_FRAMES + frame */
		"	move.l %%d3,%%d4\n"
		"	lsl.l #2,%%d4\n"
		"	lea %[first],%%a1\n"
		"	moveq #-1,%%d5\n"
		"	cmp.l (%%a1,%%d4.l),%%d5\n"
		"	jeq 8f\n"
		"	move.l %[nd],%%d4\n"
		"	moveq %[dmax]-1,%%d5\n"
		"	cmp.l %%d5,%%d4\n"
		"	jgt 8f\n"
		"	move.w %%d4,%%d5\n"                  /* the entry: draws + 10 n */
		"	lsl.w #2,%%d5\n"
		"	add.w %%d4,%%d5\n"
		"	add.w %%d5,%%d5\n"
		"	lea %[draws],%%a1\n"
		"	adda.w %%d5,%%a1\n"
		"	move.w %%d1,(%%a1)+\n"               /* x, y: $0002, $0004 */
		"	move.w %%d2,(%%a1)+\n"
		"	move.w 0x36(%[s]),(%%a1)+\n"         /* depth: +36 */
		"	move.w %%d3,(%%a1)+\n"               /* sf */
		"	moveq #16,%%d5\n"                    /* pal: P3's own 16, else +0D & 7 */
		"	cmp.w #0x1c00,%[o]\n"
		"	jeq 9f\n"
		"	moveq #7,%%d5\n"
		"	and.b 0xc(%[s]),%%d5\n"
		"9:	move.b %%d5,(%%a1)+\n"
		"	moveq #3,%%d5\n"                     /* the priority (draw_pri_of[+0E & 3]) into flip, the frame's seen bits */
		"	and.b 0xf(%[s]),%%d5\n"
		"	lea %[pri],%%a2\n"
		"	move.b (%%a2,%%d5.w),%%d5\n"
		"	move.b %%d5,%%d3\n"
		"	or.b %[f],%%d3\n"
		"	move.b %%d3,(%%a1)\n"
		"	bset %%d5,%[seen]\n"
		"	moveq #1,%%d3\n"                     /* the blink's flag: +20 / +21, or +00 bit 1 */
		"	tst.w 0x20(%[s])\n"
		"	jne 10f\n"
		"	moveq #2,%%d3\n"
		"	and.b 1(%[s]),%%d3\n"
		"	lsr.b #1,%%d3\n"
		"10:	lea %[bl],%%a1\n"
		"	move.b %%d3,(%%a1,%%d4.w)\n"
		"	jeq 11f\n"
		"	move.b #1,%[bla]\n"
		"11:	addq.l #1,%[nd]\n"
		"	jra 12f\n"
		"8:	or.w #0x100,%[f]\n"                 /* (the C's draw) */
		"12:\n"
		: [f] "=&d"(f), [nd] "+m"(ndraws), [seen] "+m"(draw_pri_seen), [bla] "+m"(draw_bl_any)
		: [s] "a"(s), [r] "a"(ram), [o] "d"(o), [nsets] "i"(SPR_SETS), [nfr] "i"(SPR_FRAMES), [dmax] "i"(DRAW_MAX),
		  [first] "m"(spr_first), [draws] "m"(draws), [pri] "m"(draw_pri_of), [bl] "m"(draw_bl)
		: "d1", "d2", "d3", "d4", "d5", "a1", "a2", "cc", "memory");
	if (f & 0x100) { f &= 0xff; cps_object(o, f); }
	return f;
}
#ifdef SPRITE_TEST
/* (a test build) obj_sprite's 68000 against obj_sprite_c on random slots (P3's too), cameras and lists (some full,
 * some sets and frames past the tables, every slot field random): the scratch, the slot, the draw list, the blink's
 * bytes, the seen bits and the miss record compared; the checks at $FFF8F4, the misses at $FFF8F6 */
static uint32_t st_x = 88172645u;
static unsigned st_rnd(void) { st_x ^= st_x << 13; st_x ^= st_x >> 17; st_x ^= st_x << 5; return st_x; }
static void sprite_test(void)
{
	/* (the stack: the bss is full) */
	uint8_t slot[256], scr[16], dr[sizeof draws], bl[DRAW_MAX], got[256 + 16 + sizeof draws + DRAW_MAX + 32];
	for (unsigned i = 0; i < sizeof draws; i++) dr[i] = (uint8_t)st_rnd();
	for (unsigned i = 0; i < DRAW_MAX; i++) bl[i] = (uint8_t)st_rnd();
	for (unsigned t = 0; t < 3000; t++) {
		unsigned o = t % 7 == 6 ? P3 : 0x0500 + (t % 6) * 0x100;
		for (unsigned i = 0; i < 256; i++) slot[i] = (uint8_t)st_rnd();
		unsigned k = st_rnd();
		slot[0xc8] = (uint8_t)(k & 7 ? k % SPR_SETS : k % 256);      /* (+C9: mostly a set the tables hold) */
		k >>= 8;
		slot[0xcb] = (uint8_t)(k & 7 ? k % SPR_FRAMES : k % 256);
		if (st_rnd() & 3) {                                              /* (three in four: a frame converted) */
			unsigned a, b;
			do { a = 1 + st_rnd() % (SPR_SETS - 1); b = st_rnd() % SPR_FRAMES; } while (SPR_FIRST(a * SPR_FRAMES + b) == 0xFFFFFFFF);
			slot[0xc8] = (uint8_t)a; slot[0xcb] = (uint8_t)b;
		}
		if (st_rnd() & 1) slot[0x68] = 0;                                /* (+69: no shake, half the time) */
		for (unsigned i = 0; i < 16; i++) scr[i] = (uint8_t)st_rnd();
		uint16_t c0 = (uint16_t)st_rnd(), c1 = (uint16_t)st_rnd(), c2 = (uint16_t)st_rnd();
		int nd = (int)(st_rnd() % 56);
		if (nd > DRAW_MAX) nd = DRAW_MAX;
		dr[st_rnd() % sizeof draws] = (uint8_t)st_rnd();                   /* (the list's bytes: a few changed a check) */
		bl[st_rnd() % DRAW_MAX] = (uint8_t)st_rnd();
		uint8_t seen = (uint8_t)st_rnd(), bla = (uint8_t)(st_rnd() & 1);
		unsigned rv[2];
		for (int pass = 0; pass < 2; pass++) {
			for (unsigned i = 0; i < 256; i++) ram[o + i] = slot[i];
			for (unsigned i = 0; i < 16; i++) ram[i] = scr[i];
			w16(0x0d84, c0); w16(0x0d86, c1); w16(0x040e, c2);
			ndraws = nd;
			for (unsigned i = 0; i < sizeof draws; i++) ((uint8_t *)draws)[i] = dr[i];
			for (unsigned i = 0; i < DRAW_MAX; i++) draw_bl[i] = bl[i];
			draw_pri_seen = seen; draw_bl_any = bla;
			for (unsigned i = 0; i < sizeof(struct draw_miss) / 2; i++) ((volatile uint16_t *)&DRAW_MISS)[i] = 0;
			rv[pass] = pass ? obj_sprite(o) : obj_sprite_c(o);
			unsigned n = 0, bad = 0;
			for (unsigned i = 0; i < 256; i++, n++) bad |= pass ? got[n] != ram[o + i] : 0, got[n] = ram[o + i];
			for (unsigned i = 0; i < 16; i++, n++) bad |= pass ? got[n] != ram[i] : 0, got[n] = ram[i];
			for (unsigned i = 0; i < sizeof draws; i++, n++) {
				uint8_t v = ((uint8_t *)draws)[i];
				bad |= pass ? got[n] != v : 0; got[n] = v;
			}
			for (unsigned i = 0; i < DRAW_MAX; i++, n++) bad |= pass ? got[n] != draw_bl[i] : 0, got[n] = draw_bl[i];
			uint8_t tail[4] = { (uint8_t)ndraws, draw_pri_seen, draw_bl_any, 0 };
			for (unsigned i = 0; i < 4; i++, n++) bad |= pass ? got[n] != tail[i] : 0, got[n] = tail[i];
			for (unsigned i = 0; i < sizeof(struct draw_miss); i++, n++) {
				uint8_t v = ((volatile uint8_t *)&DRAW_MISS)[i];
				bad |= pass ? got[n] != v : 0; got[n] = v;
			}
			if (pass) {
				if (bad || rv[0] != rv[1]) (*(volatile uint16_t *)0xFFF8F6)++;
				(*(volatile uint16_t *)0xFFF8F4)++;
			}
		}
	}
	for (unsigned i = 0; i < RAM_SIZE; i++) ram[i] = 0;
	ndraws = 0; draw_pri_seen = 0; draw_bl_any = 0;
	for (unsigned k = 0; k < sizeof(struct draw_miss) / 2; k++) ((volatile uint16_t *)&DRAW_MISS)[k] = 0;
}
#endif
#endif
/* a small object (game/engine/small.c: an item, a weapon thrown or knocked out of a hand, debris): the frame its
 * script shows (+17: time, set, frame, palette, attributes; the graphics sets' own frames, converted with the
 * objects'), where $C0:CDA7 puts its pieces: the screen position as $C0:CEAB has it (1/16 px from the camera $0D84 /
 * $0D86, the height +0A raised), the attribute bits (+13 | +05: the x flip bit 6, the y flip bit 7, the palette bits
 * 1-3; no 128 px raise when upside down, unlike an object), its depth +08; its blink flag +02 bit 1 (draw_blink). */
#ifndef SPRITE_C
#define CPS_SMALL_C cps_small_c                         /* (the 68000's below; this C its reference: SPRITE_TEST) */
static void cps_small_c(unsigned s);
#else
#define CPS_SMALL_C cps_small
#endif
void CPS_SMALL_C(unsigned s)
{
	draw_bl_next = 2 | (o8(s, 0x02) >> 1 & 1);
	uint32_t p = o24(s, 0x17);
	unsigned v = ((o16(s, 0x06) - r16(0x0d84)) & 0xFFFF) >> 4;
	w16(0x0002, v & 0x0800 ? v | 0xf000 : v);
	v = ((o16(s, 0x08) - r16(0x0d86) - o16(s, 0x0a)) & 0xFFFF) >> 4;
	w16(0x0004, v & 0x0800 ? v | 0xf000 : v);
	unsigned at = o8(s, 0x13) | o8(s, 0x05);
	draw_o = s;
	draw_hi_next = draw_pri_of[at >> 4 & 3];           /* (+13's priority bits) */
	const uint8_t *q = cart_run((p + 1) & 0xFFFFFF, 2);   /* (the script in the cart: one decode) */
	draw_add(q ? q[0] : long8((p + 1) & 0xFFFFFF), q ? q[1] : long8((p + 2) & 0xFFFFFF), at >> 1 & 7,
	         (at & 0x40) << 1 | (at & 0x80) >> 1, o16(s, 0x08));
}
#ifndef SPRITE_C
/* (the speed pass 5) cps_small in 68000, as obj_sprite's draw: the script's set and frame through one decode where the
 * C's cart_run takes the cart (else, and for any draw the C would not make or would miss, cps_small_c with the scratch
 * as written: it writes the same) */
void cps_small(unsigned s)
{
	uint8_t *q = &ram[s];                              /* (a small slot: even, not $100-aligned; field f at f ^ 1) */
	unsigned c;
	__asm__ volatile(
		"	move.w 6(%[q]),%%d1\n"                /* $0002 = (x - camera x) >> 4, $0004 = (depth - camera y - height) >> 4 */
		"	sub.w 0xd84(%[r]),%%d1\n"
		"	asr.w #4,%%d1\n"
		"	move.w %%d1,2(%[r])\n"
		"	move.w 8(%[q]),%%d2\n"
		"	sub.w 0xd86(%[r]),%%d2\n"
		"	sub.w 10(%[q]),%%d2\n"
		"	asr.w #4,%%d2\n"
		"	move.w %%d2,4(%[r])\n"
		"	moveq #0,%%d3\n"                      /* the script +17 + 1 (24-bit): in the cart, its two bytes in one bank */
		"	move.b 0x19(%[q]),%%d3\n"
		"	lsl.w #8,%%d3\n"
		"	move.b 0x16(%[q]),%%d3\n"
		"	addq.w #1,%%d3\n"
		"	jeq 8f\n"
		"	cmp.w #0xfffe,%%d3\n"
		"	jhi 8f\n"
		"	moveq #0,%%d4\n"
		"	move.b 0x18(%[q]),%%d4\n"
		"	cmp.b #0xc0,%%d4\n"
		"	jcs 8f\n"
		"	and.w #0x3f,%%d4\n"
		"	add.w %%d4,%%d4\n"
		"	add.w %%d4,%%d4\n"
		"	move.l (%[bb],%%d4.w),%%a1\n"
		"	adda.l %%d3,%%a1\n"
		"	moveq #0,%%d3\n"
		"	move.b (%%a1)+,%%d3\n"                /* set */
		"	jeq 8f\n"
		"	cmp.w %[nsets],%%d3\n"
		"	jcc 8f\n"
		"	moveq #0,%%d4\n"
		"	move.b (%%a1),%%d4\n"                 /* frame */
		"	cmp.w %[nfr],%%d4\n"
		"	jcc 8f\n"
		"	mulu.w %[nfr],%%d3\n"
		"	add.w %%d4,%%d3\n"
		"	move.l %%d3,%%d4\n"
		"	lsl.l #2,%%d4\n"
		"	lea %[first],%%a1\n"
		"	moveq #-1,%%d5\n"
		"	cmp.l (%%a1,%%d4.l),%%d5\n"
		"	jeq 8f\n"
		"	move.l %[nd],%%d4\n"
		"	moveq %[dmax]-1,%%d5\n"
		"	cmp.l %%d5,%%d4\n"
		"	jgt 8f\n"
		"	move.w %%d4,%%d5\n"
		"	lsl.w #2,%%d5\n"
		"	add.w %%d4,%%d5\n"
		"	add.w %%d5,%%d5\n"
		"	lea %[draws],%%a1\n"
		"	adda.w %%d5,%%a1\n"
		"	move.w %%d1,(%%a1)+\n"               /* x, y */
		"	move.w %%d2,(%%a1)+\n"
		"	move.w 8(%[q]),(%%a1)+\n"            /* depth: +08 */
		"	move.w %%d3,(%%a1)+\n"               /* sf */
		"	move.b 0x12(%[q]),%%d1\n"            /* at = +13 | +05 */
		"	or.b 4(%[q]),%%d1\n"
		"	move.b %%d1,%%d2\n"                  /* pal: bits 1-3 */
		"	lsr.b #1,%%d2\n"
		"	and.b #7,%%d2\n"
		"	move.b %%d2,(%%a1)+\n"
		"	moveq #0,%%d2\n"                     /* the flips: x from bit 6, y from bit 7 */
		"	btst #6,%%d1\n"
		"	jeq 1f\n"
		"	moveq #-128,%%d2\n"
		"1:	tst.b %%d1\n"
		"	jpl 2f\n"
		"	or.b #0x40,%%d2\n"
		"2:	lsr.b #4,%%d1\n"                    /* the priority: draw_pri_of[at >> 4 & 3] */
		"	and.w #3,%%d1\n"
		"	lea %[pri],%%a2\n"
		"	move.b (%%a2,%%d1.w),%%d1\n"
		"	or.b %%d1,%%d2\n"
		"	move.b %%d2,(%%a1)\n"
		"	bset %%d1,%[seen]\n"
		"	moveq #2,%%d3\n"                     /* the blink's byte: 2 | +02 bit 1 */
		"	and.b 3(%[q]),%%d3\n"
		"	lsr.b #1,%%d3\n"
		"	lea %[bl],%%a1\n"
		"	move.b %%d3,%%d2\n"
		"	or.b #2,%%d2\n"
		"	move.b %%d2,(%%a1,%%d4.w)\n"
		"	tst.b %%d3\n"
		"	jeq 11f\n"
		"	move.b #1,%[bla]\n"
		"11:	addq.l #1,%[nd]\n"
		"	moveq #0,%[c]\n"
		"	jra 12f\n"
		"8:	moveq #1,%[c]\n"
		"12:\n"
		: [c] "=&d"(c), [nd] "+m"(ndraws), [seen] "+m"(draw_pri_seen), [bla] "+m"(draw_bl_any)
		: [q] "a"(q), [r] "a"(ram), [bb] "a"(bank_base), [nsets] "i"(SPR_SETS), [nfr] "i"(SPR_FRAMES),
		  [dmax] "i"(DRAW_MAX), [first] "m"(spr_first), [draws] "m"(draws), [pri] "m"(draw_pri_of), [bl] "m"(draw_bl)
		: "d1", "d2", "d3", "d4", "d5", "a1", "a2", "cc", "memory");
	if (c) cps_small_c(s);
}
#ifdef SPRITE_TEST
/* (a test build) cps_small's 68000 against cps_small_c, as sprite_test: random small slots, the script +17 at a cart
 * pair that is a converted frame three times in four (else anywhere: RAM, a bank's end, frames not converted) */
static void small_test(void)
{
	uint8_t slot[0x30], scr[16], dr[sizeof draws], bl[DRAW_MAX], got[0x30 + 16 + sizeof draws + DRAW_MAX + 32];
	for (unsigned i = 0; i < sizeof draws; i++) dr[i] = (uint8_t)st_rnd();
	for (unsigned i = 0; i < DRAW_MAX; i++) bl[i] = (uint8_t)st_rnd();
	for (unsigned t = 0; t < 2000; t++) {
		unsigned s = 0x0b00 + (t & 7) * 0x30;
		for (unsigned i = 0; i < 0x30; i++) slot[i] = (uint8_t)st_rnd();
		unsigned k = st_rnd() & 15;
		uint32_t a = st_rnd() & 0xffffff;
		if (k < 12) {                                    /* (a converted frame in the cart) */
			const uint8_t *c;
			do { a = 0xc00000u | (st_rnd() & 0x3ffffe); c = cart_ptr(a); }
			while (!c[0] || c[0] >= SPR_SETS || c[1] >= SPR_FRAMES || SPR_FIRST(c[0] * SPR_FRAMES + c[1]) == 0xFFFFFFFF);
		} else if (k == 12) a = 0xc0ffff;                /* (the pair across a bank's end) */
		else if (k == 13) a = 0x7e0000 | (st_rnd() & 0x1ffe);   /* (work RAM) */
		a = (a - 1) & 0xffffff;                          /* (+17: the script's byte before the pair) */
		slot[0x16] = (uint8_t)a; slot[0x19] = (uint8_t)(a >> 8); slot[0x18] = (uint8_t)(a >> 16);
		for (unsigned i = 0; i < 16; i++) scr[i] = (uint8_t)st_rnd();
		uint16_t c0 = (uint16_t)st_rnd(), c1 = (uint16_t)st_rnd();
		int nd = (int)(st_rnd() % 56);
		if (nd > DRAW_MAX) nd = DRAW_MAX;
		dr[st_rnd() % sizeof draws] = (uint8_t)st_rnd();
		bl[st_rnd() % DRAW_MAX] = (uint8_t)st_rnd();
		uint8_t seen = (uint8_t)st_rnd(), bla = (uint8_t)(st_rnd() & 1);
		for (int pass = 0; pass < 2; pass++) {
			for (unsigned i = 0; i < 0x30; i++) ram[s + i] = slot[i];
			for (unsigned i = 0; i < 16; i++) ram[i] = scr[i];
			w16(0x0d84, c0); w16(0x0d86, c1);
			ndraws = nd;
			for (unsigned i = 0; i < sizeof draws; i++) ((uint8_t *)draws)[i] = dr[i];
			for (unsigned i = 0; i < DRAW_MAX; i++) draw_bl[i] = bl[i];
			draw_pri_seen = seen; draw_bl_any = bla;
			for (unsigned i = 0; i < sizeof(struct draw_miss) / 2; i++) ((volatile uint16_t *)&DRAW_MISS)[i] = 0;
			if (pass) cps_small(s); else cps_small_c(s);
			unsigned n = 0, bad = 0;
			for (unsigned i = 0; i < 0x30; i++, n++) bad |= pass ? got[n] != ram[s + i] : 0, got[n] = ram[s + i];
			for (unsigned i = 0; i < 16; i++, n++) bad |= pass ? got[n] != ram[i] : 0, got[n] = ram[i];
			for (unsigned i = 0; i < sizeof draws; i++, n++) {
				uint8_t v = ((uint8_t *)draws)[i];
				bad |= pass ? got[n] != v : 0; got[n] = v;
			}
			for (unsigned i = 0; i < DRAW_MAX; i++, n++) bad |= pass ? got[n] != draw_bl[i] : 0, got[n] = draw_bl[i];
			uint8_t tail[4] = { (uint8_t)ndraws, draw_pri_seen, draw_bl_any, 0 };
			for (unsigned i = 0; i < 4; i++, n++) bad |= pass ? got[n] != tail[i] : 0, got[n] = tail[i];
			for (unsigned i = 0; i < sizeof(struct draw_miss); i++, n++) {
				uint8_t v = ((volatile uint8_t *)&DRAW_MISS)[i];
				bad |= pass ? got[n] != v : 0; got[n] = v;
			}
			if (pass) {
				if (bad) (*(volatile uint16_t *)0xFFF8F6)++;
				(*(volatile uint16_t *)0xFFF8F4)++;
			}
		}
	}
	for (unsigned i = 0; i < RAM_SIZE; i++) ram[i] = 0;
	ndraws = 0; draw_pri_seen = 0; draw_bl_any = 0;
	for (unsigned k = 0; k < sizeof(struct draw_miss) / 2; k++) ((volatile uint16_t *)&DRAW_MISS)[k] = 0;
}
#endif
#endif
#ifdef SHOT
/* a picture-taking build only (tools/cps2/bg3_compare): bit 0 holds the game (the last objects drawn again), bit 1
 * hides FF3's BG3 */
#define SHOT_CTL (*(volatile uint16_t *)0xFFF8F0)
#endif
/* draw_blink: in a frame with a blinking draw, the SNES's headers again: a draw gets one only when a piece of its
 * frame passes the SNES's clip ($C0:A019 for an object: its top left at -16 <= y < $E0 (upside down: y >= -16 only),
 * -32 <= x < $100; $C0:CDA7 for a small object: both y bounds either way), so the blinking one's header is the
 * count of those before it; its byte 2 (in the work RAM as the SNES's, $0352 + 8 n) counts up and the draw shows
 * only when it comes out odd. */
static inline int below(unsigned a, unsigned m) { return ((a - m) & 0x8000) != 0; }   /* (CMP's N: a < m signed) */
static const uint8_t *snes_pieces(unsigned set, unsigned frame)   /* the frame's SNES piece list (6 bytes a piece) */
{
	const uint8_t *e = cart_ptr(0xc10003 + 6 * (set - 1));   /* (the set's graphics base, then the frame's record) */
	uint32_t base = e[0] | e[1] << 8 | (uint32_t)e[2] << 16;
	e = cart_ptr(base + 3 + 6 * frame);
	const uint8_t *p = cart_ptr(base + (e[0] | e[1] << 8 | (uint32_t)e[2] << 16));
	while (*p != 0xff) p += 5;                        /* (the chunk list) */
	return p + 1;
}
static __attribute__((noinline)) int snes_walk(int k, int top);
static inline __attribute__((always_inline)) int snes_shows(int k)   /* (inlined in draw_blink; the walk its own) */
{
	unsigned fl = draws[k].flip;
	int top = !(fl & 0x40) || (draw_bl[k] & 2);       /* (the y < $E0 test: upright, or a small object) */
	/* the frame's SNES pieces' extents (the speed pass 2: game_sprites.py spr_clip: dy, dy - size, dx, dx + size,
	 * least and most; every offset within +-$2000): with the position within +-$4000 too the clip's CMP tests are the
	 * plain comparisons, so a frame wholly inside the clip shows and one wholly outside it in x or in y does not; only a
	 * frame across an edge is walked piece by piece (a 3P fight with ten objects and debris walked ~1,200
	 * instructions of piece lists a frame while anything blinked) */
	unsigned ci = SPR_CLIP_OF(draws[k].sf);
	int X = draws[k].x, Y = draws[k].y;
	/* (the speed pass 4: an upright frame first where it is wholly inside the clip mirrored or not, the y < $E0 test
	 * too: game_sprites.py spr_clipu, two unsigned compares; most draws of a fight are, and then the test below says 1) */
#ifndef NO_CLIPU
	if (ci != 0xFFFF && !(fl & 0x40)) {
		const int16_t *u = &spr_clipu[ci * 4];
		if ((uint16_t)(X - u[0]) < (uint16_t)u[1] && (uint16_t)(Y - u[2]) < (uint16_t)u[3]) return 1;
	}
#endif
	if (ci != 0xFFFF && X >= -0x4000 && X <= 0x4000 && Y >= -0x4000 && Y <= 0x4000) {
		const int16_t *b = &spr_clip[ci * 8];
		int ylo = fl & 0x40 ? Y + b[2] : Y - b[1], yhi = fl & 0x40 ? Y + b[3] : Y - b[0];
		int xlo = fl & 0x80 ? X - b[7] : X + b[4], xhi = fl & 0x80 ? X - b[6] : X + b[5];
		if (yhi < -16 || (top && ylo >= 0xe0) || xhi < -32 || xlo >= 0x100) return 0;
		if (ylo >= -16 && (!top || yhi < 0xe0) && xlo >= -32 && xhi < 0x100) return 1;
	}
	return snes_walk(k, top);
}
static int snes_walk(int k, int top)
{
	unsigned x = (uint16_t)draws[k].x, y = (uint16_t)draws[k].y, fl = draws[k].flip;
	uint32_t sf = draws[k].sf;                         /* (the set and frame back by one DIVU.W: quotient, remainder) */
	__asm__("divu.w %1,%0" : "+d"(sf) : "d"((uint16_t)SPR_FRAMES) : "cc");
	for (const uint8_t *p = snes_pieces(sf & 0xffff, sf >> 16); *p != 0xff; p += 6) {
		unsigned size = p[1] & 0x02 ? 0x20 : 0x10, dy = p16(p + 2), dx = p16(p + 4);
		unsigned sy = (fl & 0x40 ? y - size + dy : y - dy) & 0xFFFF;
		if (below(sy, 0xfff0)) continue;
		if (top && !below(sy, 0x00e0)) continue;
		unsigned sx = (fl & 0x80 ? x - dx - size : x + dx) & 0xFFFF;
		if (!below(sx, 0x0100) || below(sx, 0xffe0)) continue;
		return 1;
	}
	return 0;
}
#define BLINK_HID (*(volatile uint16_t *)0xFFF8D4)        /* (MAME Lua: the draws blinked out this frame) */
static __attribute__((noinline, cold)) void draw_blink(void)
{
	unsigned n = 0;
	unsigned hid = 0;
	int last = ndraws - 1;
	while (last >= 0 && !(draw_bl[last] & 1)) last--;  /* (the headers after the last blinking one don't matter) */
	for (int k = 0; k <= last; k++) {
		if (!snes_shows(k)) continue;
		if (draw_bl[k] & 1) {
			unsigned a = 0x0352 + 8 * n;                  /* (the SNES's 21 headers end at $03FF) */
			if (a < 0x0400) {
				w8(a, r8(a) + 1);
				if (!(r8(a) & 1)) { draws[k].sf = 0; hid++; }   /* (0: not drawn) */
			}
		}
		n++;
	}
	BLINK_HID = (uint16_t)hid;
}
/* An object's pieces at CPS x b + dx (b its point: the 3/2 stretch of its SNES screen x, + 64), the list's x 10 bits
 * (& $3FF): one far enough off the screen had pieces past 1023 (or under -576) wrap into the visible 64-447 (the
 * last area's end, the panel blown up: the heroes thrown off the left edge to x -399, b -534, their leading hands'
 * pieces from b - 179 = -713, at 311-447 on the right over the panel until the fade). The SNES shows no such
 * piece: its OAM builder ($C0:A019, as snes_walk) keeps a piece only at -32 <= x < $100, a piece being 32 px at most:
 * every piece that can show, none that can't. Here an object is dropped whole when every piece is off the screen
 * (one compare: its pieces' left and right edges from b, game_sprites.py's SPR_X_LO / SPR_X_HI over every frame,
 * upright or mirrored, -179 / +179); within that window no piece reaches past 1023 nor under -576 (the asserts), so
 * nothing wraps and nothing that shows is lost (pieces partly on the screen draw as before, cut at its edge). */
#define OBJ_X0 (64 - SPR_X_HI + 1)                      /* (the least b with a piece on the screen: its right edge > 64) */
#define OBJ_XN (448 - SPR_X_LO - OBJ_X0)                /* (b < 448 - SPR_X_LO: a left edge < 448) */
#define OBJ_OFF(b) ((uint16_t)((b) - OBJ_X0) >= (uint16_t)OBJ_XN)
_Static_assert(OBJ_X0 + OBJ_XN - 1 + SPR_X_HI <= 1024 + 64 && OBJ_X0 + SPR_X_LO > -1024 + 448 && OBJ_XN < 0x8000,
	"draw_objects: an object in the window could wrap a piece into the screen");
/* The shadows under the objects in the air ($C0:2D3C -> $2DBA, the SNES's main loop each frame, after the OAM
 * builder: OAM entries of their own from $02B0, so under every object): each of the slots $0500-$0A00 (P3's too) live,
 * in the air (+0A & $30), not below the ground (+39 bit 7 clear) and with +0F bit 0, gets shadow kind
 * $C0:2EB7[(+01 & $3F) - 1] (0: none) at its ground point (+34, +36 from the camera $0D84 / $0D86, 1/16 px), palette
 * 5; the shapes are the converted set SPR_SHADOW (game_sprites.py shadow_pixels), one block each, written first in the
 * sprite list (under every object). */
static volatile uint16_t *shadow_of(unsigned o, volatile uint16_t *out, int cam_odd)
{
	if (!(o8(o, 0x00) & 1) || !(o8(o, 0x0a) & 0x30) || (o8(o, 0x39) & 0x80) || !(o8(o, 0x0f) & 1)) return out;
	if (!(o8(o, 0x0e) & 2)) return out;                /* (its priority is the object's, $2E79: 0 or 1 under the BGs) */
	unsigned id = o8(o, 0x01) & 0x3f, kind = id ? cart8(0xc02eb7 + id - 1) : 0;
	if (!kind) return out;
	unsigned v = ((o16(o, 0x34) - r16(0x0d84)) & 0xFFFF) >> 4, y = ((o16(o, 0x36) - r16(0x0d86)) & 0xFFFF) >> 4;
	int16_t x = (int16_t)(v & 0x0800 ? v | 0xf000 : v), yy = (int16_t)(y & 0x0800 ? y | 0xf000 : y);
	const uint16_t *p = &spr_pieces[spr_first[SPR_SHADOW][kind - 1]];
	int16_t bx = (int16_t)(((3 * x + 1 + cam_odd) >> 1) + 64), by = (int16_t)(yy + 16);
	if (OBJ_OFF(bx)) return out;                       /* (as an object's: off the screen, nothing that wraps in) */
	for (unsigned n = *p++; n; n--, p += 4, out += 4) {   /* (one block a shape) */
		out[0] = (uint16_t)(((bx + (int16_t)p[0]) & 0x3ff) | 2 << 13);
		out[1] = (uint16_t)((by + (int16_t)p[1]) & 0x3ff);
		out[2] = p[2];
		out[3] = p[3] | 5;
	}
	return out;
}
/* the SNES's order as $C0:2FD3 makes it, on the draws' indices, reversed, those of priority 2 first when both are
 * in the frame (draw_objects: only for a frame its keys cannot order) */
/* (the speed pass 3) The swaps' result depends only on how the depths compare, place by place: a frame whose depths
 * stand in the same order as the last sorted frame's (each next one in its sorted order lower, or equal where it was
 * equal: then every pair compares as it did) has the same result, checked in one pass. The last sorted frame's
 * order (draw indices, the swaps' output before it is reversed) and its equal neighbours. */
static uint8_t ord_n, ord_ix[DRAW_MAX], ord_eq[DRAW_MAX];
static __attribute__((noinline)) void draw_order_snes(uint32_t *key, int n)
{
	uint8_t ix[DRAW_MAX], pri[DRAW_MAX];
	unsigned far = 0;
	for (int i = 0; i < n; i++) { far |= draws[i].depth; pri[i] = draws[i].flip & 1; }
	if (!(far & 0x8000)) {
		/* every depth under $8000 (the common case): m - cur cannot overflow, so the SNES's swap test (CMP's N clear
		 * and not equal) is m > cur, and the depths a total preorder */
		if (n == ord_n) {
			int k = 0;
			for (unsigned d = draws[ord_ix[0]].depth; k < n - 1; k++) {
				unsigned d1 = draws[ord_ix[k + 1]].depth;
				if (ord_eq[k] ? d1 != d : d1 >= d) break;
				d = d1;
			}
			if (k == n - 1) {
				for (int i = 0; i < n; i++) ix[i] = ord_ix[n - 1 - i];   /* (reversed) */
				goto parts;
			}
		}
		/* the swaps: the depths and the indices in two word arrays (the index 96 bytes after its depth): a compare
		 * that does not swap is CMP.W (An)+ / BLT / DBRA */
		struct { uint16_t d[DRAW_MAX], x[DRAW_MAX]; } e;
		_Static_assert(sizeof e.d == 96, "draw_order_snes: the index's offset");
		for (int i = 0; i < n; i++) { e.d[i] = draws[i].depth; e.x[i] = (uint16_t)i; }
		for (int i = 0; i < n - 1; i++) {
			unsigned cur = e.d[i], cx = e.x[i], cnt = (unsigned)(n - 2 - i);
			const uint16_t *q = &e.d[i + 1];
			__asm__ volatile(
				"1:	cmp.w (%[q])+,%[c]\n"
				"	blt.s 3f\n"
				"	dbra %[n],1b\n"
				"	bra.s 4f\n"
				"3:	move.w -2(%[q]),%%d1\n"           /* (the swap: the place's draw out to the later one's slot) */
				"	move.w %[c],-2(%[q])\n"
				"	move.w %%d1,%[c]\n"
				"	move.w 94(%[q]),%%d1\n"
				"	move.w %[cx],94(%[q])\n"
				"	move.w %%d1,%[cx]\n"
				"	dbra %[n],1b\n"
				"4:\n"
				: [q] "+a"(q), [c] "+d"(cur), [cx] "+d"(cx), [n] "+d"(cnt) : : "d1", "cc", "memory");
			e.d[i] = (uint16_t)cur; e.x[i] = (uint16_t)cx;
		}
		ord_n = (uint8_t)n;
		for (int i = 0; i < n; i++) {
			ord_ix[i] = (uint8_t)e.x[i];
			ord_eq[i] = i < n - 1 && e.d[i] == e.d[i + 1];
			ix[i] = (uint8_t)e.x[n - 1 - i];            /* (reversed) */
		}
		goto parts;
	}
	ord_n = 0;                                        /* (no order kept from a frame with a depth past $7FFF) */
	/* (a depth past $7FFF: each draw as index << 16 | depth: CMP.W on the low words is the SNES's CMP, its N and Z; a
	 * swap moves the long. The place's draw kept in a register through its scan) */
	uint32_t e[DRAW_MAX];
	for (int i = 0; i < n; i++) e[i] = (uint32_t)i << 16 | draws[i].depth;
	for (int i = 0; i < n - 1; i++) {
		uint32_t cur = e[i], *q = &e[i + 1];
		unsigned cnt = (unsigned)(n - 2 - i);
		__asm__ volatile(
			"1:	move.l (%[q])+,%%d1\n"
			"	cmp.w %[c],%%d1\n"
			"	beq.s 2f\n"
			"	bmi.s 2f\n"
			"	move.l %[c],-4(%[q])\n"
			"	move.l %%d1,%[c]\n"
			"2:	dbra %[n],1b\n"
			: [q] "+a"(q), [c] "+d"(cur), [n] "+d"(cnt) : : "d1", "cc", "memory");
		e[i] = cur;
	}
	for (int i = 0; i < n; i++) ix[i] = (uint8_t)(e[n - 1 - i] >> 16);   /* (reversed) */
parts:
	if ((draw_pri_seen & 3) == 3) {                   /* (those of 2 first, each part in its order: a stable split) */
		int k = 0;
		for (int i = 0; i < n; i++) if (!pri[ix[i]]) key[k++] = ix[i];
		for (int i = 0; i < n; i++) if (pri[ix[i]]) key[k++] = 1u << 24 | ix[i];
		return;
	}
	for (int i = 0; i < n; i++) key[i] = (uint32_t)pri[ix[i]] << 24 | ix[i];
}
#ifdef ORDER_TEST
/* a test build: draw_order_snes against the SNES's swaps in plain C ($C0:2FD3: CMP's N clear and not equal swaps),
 * on random lists (depths from a few values, so ties are many; some past $7FFF; both priorities), each then again
 * as it is (the kept order taken), with every depth moved up alike (taken too), and with two depths swapped (looked
 * at again); the checks at $FFF8F4, the misses at $FFF8F6 (the meter's np fields, as MATCH_TEST) */
static void order_check(int n, uint8_t seen)
{
	uint32_t key[DRAW_MAX];
	uint16_t d[DRAW_MAX]; uint8_t ix[DRAW_MAX], r[DRAW_MAX];
	for (int i = 0; i < n; i++) { d[i] = draws[i].depth; ix[i] = (uint8_t)i; }
	draw_pri_seen = seen;
	draw_order_snes(key, n);
	for (int i = 0; i < n - 1; i++)                    /* (the reference) */
		for (int j = i + 1; j < n; j++) {
			unsigned m = (d[j] - d[i]) & 0xffff;
			if (m && !(m & 0x8000)) { uint16_t a = d[i]; d[i] = d[j]; d[j] = a; uint8_t b = ix[i]; ix[i] = ix[j]; ix[j] = b; }
		}
	for (int i = 0; i < n; i++) r[i] = ix[n - 1 - i];
	int k = 0;
	if ((seen & 3) == 3) {
		for (int i = 0; i < n; i++) if (!(draws[r[i]].flip & 1)) ix[k++] = r[i];
		for (int i = 0; i < n; i++) if (draws[r[i]].flip & 1) ix[k++] = r[i];
	} else for (int i = 0; i < n; i++) ix[i] = r[i];
	for (int i = 0; i < n; i++)
		if (key[i] != ((uint32_t)(draws[ix[i]].flip & 1) << 24 | ix[i])) { (*(volatile uint16_t *)0xFFF8F6)++; break; }
	(*(volatile uint16_t *)0xFFF8F4)++;
}
static void order_test(void)
{
	uint32_t x = 2463534242u;
	for (unsigned t = 0; t < 1500; t++) {
		x ^= x << 13; x ^= x >> 17; x ^= x << 5;
		int n = 1 + (int)(x % DRAW_MAX);
		unsigned mode = x >> 8 & 3, top = 0;
		uint8_t seen = 0;
		for (int i = 0; i < n; i++) {
			x ^= x << 13; x ^= x >> 17; x ^= x << 5;
			unsigned v = mode == 0 ? (x & 7) << 4 : mode == 1 ? x & 0x7fff : mode == 2 ? 0x2000 + (x & 0x3f) : x & 0xffff;
			if ((x >> 20 & 15) == 0) v |= 0x8000;      /* (now and then one past $7FFF) */
			draws[i].depth = (uint16_t)v;
			draws[i].flip = (uint8_t)(x >> 24 & 1);
			seen |= (uint8_t)(1u << (x >> 24 & 1));
			if (v > top) top = v;
		}
		order_check(n, seen);
		order_check(n, seen);                          /* (the same list: the kept order) */
		if (top < 0x7f00) {
			for (int i = 0; i < n; i++) draws[i].depth = (uint16_t)(draws[i].depth + 0x55);   /* (the same order) */
			order_check(n, seen);
		}
		if (n > 1) {                                   /* (two depths swapped: an order changed, unless equal) */
			x ^= x << 13; x ^= x >> 17; x ^= x << 5;
			unsigned i = x % (unsigned)n, j = (x >> 16) % (unsigned)n;
			uint16_t a = draws[i].depth; draws[i].depth = draws[j].depth; draws[j].depth = a;
			order_check(n, seen);
		}
	}
	draw_pri_seen = 0;
}
#endif
static void draw_objects(void)
{
	if (draw_bl_any) { draw_blink(); draw_bl_any = 0; } else BLINK_HID = 0;
#ifdef SHOT
	static int shot_n;                                 /* held: the last frame's objects again */
	if (SHOT_CTL & 1) ndraws = shot_n; else shot_n = ndraws;
#endif
	/* The order: the SNES's (its depth list sorted before the OAM is built, $C0:2FD3: for each place in turn, each
	 * later draw nearer than the one there, CMP's N clear and not equal, swapped into it: the nearest first, the OAM's
	 * first entries in front; not stable), reversed for CPS-2 (the last entry on top: see bg3_sprites), then, with
	 * both priorities in the frame, those of 2 before those of 3, each in that order. With every depth under $8000
	 * (the CMP's test is then the plain one) and no two of one priority equal, that is depth ascending within each
	 * priority: sorted as keys priority << 24 | depth << 8 | index on the stack, a long moved a step (the speed pass
	 * 2: the SNES's swaps over ~25 draws of a 3P fight cost ~300 compares and the 10-byte draws moved); a frame with
	 * equal depths (two players at one spot, the lift's) or a depth past $7FFF takes the SNES's own (draw_order_snes) */
	uint32_t key[DRAW_MAX];
	int nd = ndraws;
	/* (the last frame took the SNES's swaps: this one does at once, both orders being the SNES's, ties holding for many
	 * frames, and looks again for a tie in its result; a byte of the cache page, $FFF7C0: the bss is full) */
#define DRAW_TIE (*(uint8_t *)0xFFF7C0)
	if (DRAW_TIE && nd > 1) {
		draw_order_snes(key, nd);
		unsigned t = 0;
		for (int k = 0; k < nd && !t; k++) {
			unsigned a = key[k] & 0xff;
			t = draws[a].depth & 0x8000;
			if (k) {
				unsigned b = key[k - 1] & 0xff;
				t |= (key[k] >> 24) == (key[k - 1] >> 24) && draws[a].depth == draws[b].depth;
			}
		}
		DRAW_TIE = t != 0;
	} else {
		unsigned far = 0;
		for (int i = 0; i < nd; i++) {
			far |= draws[i].depth;
			uint32_t t = (uint32_t)(draws[i].flip & 1) << 24 | (uint32_t)draws[i].depth << 8 | (unsigned)i;
			uint32_t *q = &key[i];
			if (i) {                                   /* (the shift in 68000: compare the long below, move it up) */
				unsigned cnt = (unsigned)i - 1;
				__asm__ volatile(
					"1:	cmp.l -4(%[q]),%[t]\n"
					"	bcc.s 2f\n"
					"	move.l -(%[q]),4(%[q])\n"
					"	dbra %[n],1b\n"
					"2:\n"
					: [q] "+a"(q), [n] "+d"(cnt) : [t] "d"(t) : "cc", "memory");
			}
			*q = t;
		}
		int tie = (far & 0x8000) != 0;
		for (int k = 1; k < nd && !tie; k++) tie = (key[k] >> 8) == (key[k - 1] >> 8);
		if (tie) draw_order_snes(key, nd);
		DRAW_TIE = (uint8_t)tie;
	}
	if (draw_pri_seen & 4)                        /* (priority 0 or 1: kept in the list for the blink's count, not drawn) */
		for (int i = 0; i < nd; i++) if (draws[i].flip & 2) draws[i].sf = 0;
	unsigned seen = draw_pri_seen;
	draw_pri_seen = 0;
	/* the SNES's priorities: a draw of priority 2 (or less) under the BGs' front pixels, one of 3 over them; the
	 * characters' are $041C's, but a scripted entrance (areas $29, $2A: the players behind the lift doors, +0E 2
	 * under $041C 3) or a small object can differ: those of 2 first (the sort above), then the front pixels
	 * (bg_front: with $041C under 3, or before a draw of 2), then those of 3 */
	int front_at = -1;
	if (r8(0x041c) < 3 || (seen & 1)) {
		if (!(seen & 2)) front_at = ndraws;              /* (all of priority 2, or none: after them all) */
		else if (!(seen & 1)) front_at = 0;
		else { front_at = 0; while (front_at < nd && !(key[front_at] >> 24 & 1)) front_at++; }
	}
	volatile uint16_t *o = cps2_obj, *end = cps2_obj_end;   /* (cps2_sprite's work, kept in registers) */
	/* the 3/2 stretch on the BG's own column grid (the ruling: 3/2, aligned; FF2AE's rule): an object at
	 * SNES screen x s with the BG1 camera at cam starts at ceil(1.5 (s + cam)) - floor(1.5 cam) =
	 * (3 s + 1 + (cam & 1)) >> 1 (arithmetic shift: right for negative s too) */
	int cam_odd = (int)(r16(0x1e24) / 16) & 1;
	int cam_k = 1 + cam_odd - 2 * (OBJ_X0 - 64);       /* (b - OBJ_X0 = (3 s + cam_k) >> 1) */
	/* (first: under all; the test's first two fields inline: most slots are not in the air) */
	for (unsigned s = 0x0500; s <= 0x0a00; s += 0x100) if ((o8(s, 0x00) & 1) && (o8(s, 0x0a) & 0x30)) o = shadow_of(s, o, cam_odd);
	if (p3_game() && (o8(P3, 0x00) & 1) && (o8(P3, 0x0a) & 0x30)) o = shadow_of(P3, o, cam_odd);
	for (int ii = 0; ii < nd; ii++) {
		if (ii == front_at) { cps2_obj = o; bg_front_layers(1, 0); o = cps2_obj; }
		int i = (int)(key[ii] & 0xff);
		uint32_t k = SPR_FIRST(draws[i].sf);
		if (k == 0xFFFFFFFF) continue;
		/* (a piece is a row's run of tiles, one CPS sprite w tiles wide: a mirrored object takes the list whose dx is
		 * the run's right edge, spr_pieces_m: tools/cps2/game_sprites.py) */
		const uint16_t *p = draws[i].flip & 0x80 ? &spr_pieces_m[k] : &spr_pieces[k];
		unsigned n = *p++;
		if (o + 4 * n > end) { draw_o = 0; draw_missed(5, draws[i].sf / SPR_FRAMES, draws[i].sf % SPR_FRAMES); break; }
		int16_t by = (int16_t)(draws[i].y + 16);
		uint16_t pal = draws[i].pal;
		if (!n) continue;
		/* (the object's point b less OBJ_X0, the window's offset in the rounding term (even: the same shift): an
		 * object wholly off the screen (OBJ_OFF) one compare, none of its pieces wrapping in) */
		int v = (3 * draws[i].x + cam_k) >> 1;
		if ((uint16_t)v >= (uint16_t)OBJ_XN) continue;
		if (draws[i].flip & 0x40) {
			/* upside down (FF3's y flip: +05 bit 6, +08 for a second sprite; a held player in a piledriver): the SNES
			 * draws a piece of size s at y - s + its offset (with y already moved up 128 px, $9E11), so a pixel at row
			 * r from the object's point shows at y - 2 - r against y + 1 + r upright; a piece of h tiles from row dy
			 * starts at by - 2 - dy - 16 h with its y flip turned (a block flips as a whole, as across) */
			int m = draws[i].flip & 0x80;
			int16_t bx = (int16_t)(v + OBJ_X0 - (m ? 16 : 0));
			uint16_t orm = pal ^ (m ? 0x60 : 0x40);
			for (; n; n--, p += 4, o += 4) {
				int16_t x = m ? bx - (int16_t)p[0] : bx + (int16_t)p[0];
				o[0] = (uint16_t)((x & 0x3ff) | 2 << 13);
				o[1] = (uint16_t)((by - 2 - (int16_t)p[1] - 16 * ((p[3] >> 12) + 1)) & 0x3ff);
				o[2] = p[2];
				o[3] = p[3] ^ orm;
			}
			continue;
		}
#ifdef PIECES_C
		/* (the C form, kept for comparison: each entry as two long writes) */
		typedef uint32_t __attribute__((may_alias)) u32a;
		volatile u32a *ol = (volatile u32a *)o;
		if (draws[i].flip & 0x80) {                   /* mirrored: the piece's left edge from the right */
			int16_t bx = (int16_t)(v + OBJ_X0 - 16);
			uint32_t orm = pal ^ 0x20;                 /* (the attribute's x flip turned, the palette in) */
			for (; n; n--, p += 4, ol += 2) {
				ol[0] = (uint32_t)(((bx - (int16_t)p[0]) & 0x3ff) | 2 << 13) << 16 | ((by + (int16_t)p[1]) & 0x3ff);
				ol[1] = *(const u32a *)&p[2] ^ orm;
			}
		} else {
			int16_t bx = (int16_t)(v + OBJ_X0);
			for (; n; n--, p += 4, ol += 2) {
				ol[0] = (uint32_t)(((bx + (int16_t)p[0]) & 0x3ff) | 2 << 13) << 16 | ((by + (int16_t)p[1]) & 0x3ff);
				ol[1] = *(const u32a *)&p[2] | pal;
			}
		}
		o = (volatile uint16_t *)ol;
#else
		/* the pieces in 68000 (FF2AE's lesson: its sprite emission in assembly): per piece x (bx +/- dx, 10 bits,
		 * priority 2 at bits 13-15), y (by + dy, 10 bits), code and attribute as one long (the palette in; the x
		 * flip turned for a mirrored object); the masks in registers (AND / OR from a register: 4 cycles, not 8) */
		unsigned cnt = n - 1;
		int16_t yy = by;
		if (draws[i].flip & 0x80) {
			int16_t bx = (int16_t)(v + OBJ_X0 - 16);
			uint32_t orm = pal ^ 0x20;
			__asm__ volatile(
				"1:	move.w %[bx],%%d0\n"
				"	sub.w (%[p])+,%%d0\n"
				"	and.w %[m],%%d0\n"
				"	or.w %[pr],%%d0\n"
				"	move.w %%d0,(%[o])+\n"
				"	move.w %[by],%%d0\n"
				"	add.w (%[p])+,%%d0\n"
				"	and.w %[m],%%d0\n"
				"	move.w %%d0,(%[o])+\n"
				"	move.l (%[p])+,%%d0\n"
				"	eor.l %[orm],%%d0\n"
				"	move.l %%d0,(%[o])+\n"
				"	dbra %[n],1b\n"
				: [o] "+a"(o), [p] "+a"(p), [n] "+d"(cnt)
				: [bx] "d"(bx), [by] "d"(yy), [orm] "d"(orm), [m] "d"(0x3ff), [pr] "d"(0x4000)
				: "d0", "cc", "memory");
		} else {
			int16_t bx = (int16_t)(v + OBJ_X0);
			uint32_t orm = pal;
			__asm__ volatile(
				"1:	move.w %[bx],%%d0\n"
				"	add.w (%[p])+,%%d0\n"
				"	and.w %[m],%%d0\n"
				"	or.w %[pr],%%d0\n"
				"	move.w %%d0,(%[o])+\n"
				"	move.w %[by],%%d0\n"
				"	add.w (%[p])+,%%d0\n"
				"	and.w %[m],%%d0\n"
				"	move.w %%d0,(%[o])+\n"
				"	move.l (%[p])+,%%d0\n"
				"	or.l %[orm],%%d0\n"
				"	move.l %%d0,(%[o])+\n"
				"	dbra %[n],1b\n"
				: [o] "+a"(o), [p] "+a"(p), [n] "+d"(cnt)
				: [bx] "d"(bx), [by] "d"(yy), [orm] "d"(orm), [m] "d"(0x3ff), [pr] "d"(0x4000)
				: "d0", "cc", "memory");
		}
#endif
	}
	cps2_obj = o;
	if (front_at == ndraws) bg_front_layers(1, 0);    /* (all of priority 2, or none) */
	METER.objects = (uint16_t)ndraws;
	ndraws = 0;
}

static unsigned spr_pal_reset;                         /* (a scene used sprite palettes 0-7) */
/* BGR555 -> the CPS-2 word (bright 15, 4 bits a channel: each channel's top four) by two 256-entry tables, the low
 * byte's (red, green's low two bits) and the high byte's (green's high two, blue): ORed, no shifts */
#define PAL_LO(l) ((((l) >> 1) & 15) << 8 | (((l) >> 6) & 3) << 4)
#define PAL_HI(h) (((h) & 3) << 6 | (((h) >> 3) & 15))
#define PAL_4(f, n) f(n), f((n) + 1), f((n) + 2), f((n) + 3)
#define PAL_16(f, n) PAL_4(f, n), PAL_4(f, (n) + 4), PAL_4(f, (n) + 8), PAL_4(f, (n) + 12)
#define PAL_64(f, n) PAL_16(f, n), PAL_16(f, (n) + 16), PAL_16(f, (n) + 32), PAL_16(f, (n) + 48)
#define PAL_256(f) PAL_64(f, 0), PAL_64(f, 64), PAL_64(f, 128), PAL_64(f, 192)
static const uint16_t pal_lo[256] = { PAL_256(PAL_LO) }, pal_hi[256] = { PAL_256(PAL_HI) };
static inline uint16_t pal_word(unsigned w) { return (uint16_t)(0xF000 | pal_lo[w & 0xff] | pal_hi[w >> 8 & 0xff]); }
static uint16_t pal_words[16];                         /* (one palette being built: shared by the three builders) */
/* The builders' palettes (the sprites', the BGs', BG3's) while the SNES's brightness is below full (screen_bright: an
 * area's fade): into the copy only (cps2_palette's at CPS2_PAL_BASE), screen_fx making them at that brightness. Put
 * straight into the palettes they showed at full brightness until screen_fx came round, at the vertical blanks
 * between on a frame that overran (the next area's opening band, 4 frames bright before its fade-in from black). */
static uint8_t pal_hold, pal_held;
static void pal_put(int page, int index, const uint16_t *words, int n)
{
	if (!pal_hold) { cps2_palette(page, index, words, n); return; }
	volatile uint16_t *p = (volatile uint16_t *)CPS2_PALETTE + 0x200 * page + index + CPS2_PAL_BASE;
	if (n > 0) {
		uint32_t m = cps2_pal_bits((unsigned)index >> 4, (unsigned)(index + n - 1) >> 4);
		cps2_pal_dirty[page] |= m;
		cps2_pal_stage[page] &= ~m;
	}
	while (n--) *p++ = *words++;
	pal_held = 1;
}
static uint16_t bg_src[256];                           /* $1800 as last converted: BG lines 0-7, then OBJ lines 0-7 */
/* Duplicates (docs/m4.md "Duplicates"): two or three players may be on one
 * character; the first copy shows the SNES's colours, each later one a set of its own (the clothing recoloured, the
 * hair and skin the SNES's: tools/cps2/player_pals.py, player_pal[character - 1][variant]). Only the CPS palette a
 * seat's character is drawn in changes (P1's and P2's lines +0D, 0 and 1; P3's palette 16): the engine and its
 * palette buffer are the SNES's (the harness unchanged). A seat's variant (FF2AE's select_variant: the lowest one no
 * other copy holds) is kept while it plays and across an area's start, so a copy never changes colour in play: a seat
 * coming in (a game's start, an area's, a join, a continue, a take-over, a COM's drop-in) keeps the one it had when
 * it was last in on that character if no copy in play holds it, else takes the lowest free; a game's start takes the
 * select's (as its cards showed: dup_seed). A line is shown in the seat's set only while it holds its character's
 * palette as the cart has it (another loaded there, a flash or an effect's: as loaded). */
static uint8_t dup_chr[3], dup_var[3], dup_live;      /* per seat: the character its variant is for, the variant; the
                                                       * seats in play at the last look */
void dup_seed(const uint8_t chr[3], const uint8_t var[3])   /* (arcade.c: a game's start, the select's picks) */
{
	for (unsigned k = 0; k < 3; k++) { dup_chr[k] = chr[k]; dup_var[k] = var[k] < 3 ? var[k] : 0; }
	dup_live = 0;
}
/* the seats' variants now; bit k: seat k's changed (its palette to be sent again) */
static unsigned dup_variants(void)
{
	static const uint16_t slot[3] = { 0x0500, 0x0600, P3 };
	unsigned now[3], live = 0, ch = 0, held[5] = { 0 };
	for (unsigned k = 0; k < 3; k++) {
		unsigned c = 0;
		if ((k < 2 || p3_game()) && (r8(slot[k]) & 1)) c = r8(slot[k] + 1) & 0x3f;
		now[k] = c >= 1 && c <= 4 ? c : 0;
		if (now[k]) live |= 1u << k;
	}
	for (unsigned k = 0; k < 3; k++)                  /* (the copies playing on keep theirs) */
		if ((live & dup_live) >> k & 1 && dup_chr[k] == now[k]) held[now[k]] |= 1u << dup_var[k];
	for (unsigned k = 0; k < 3; k++) {
		if (!(live >> k & 1) || ((dup_live >> k & 1) && dup_chr[k] == now[k])) continue;
		unsigned v = dup_chr[k] == now[k] ? dup_var[k] : 0;   /* (a seat coming in: its own again if free) */
		if (held[now[k]] >> v & 1) for (v = 0; v < 2 && (held[now[k]] >> v & 1); v++) ;
		held[now[k]] |= 1u << v;
		if (dup_chr[k] != now[k] || dup_var[k] != v) ch |= 1u << k;
		dup_chr[k] = (uint8_t)now[k]; dup_var[k] = (uint8_t)v;
	}
	dup_live = (uint8_t)live;
	return ch;
}
/* the variant seat k has as character chr, or would have coming in on it now (dup_variants' rule): the continue's
 * figure and PLAYER SELECT's face (scene.c, through arcade.c cont_variant) */
unsigned dup_show(unsigned k, unsigned chr)
{
	unsigned held = 0, v = dup_chr[k] == chr ? dup_var[k] : 0;
	for (unsigned j = 0; j < 3; j++) if (j != k && (dup_live >> j & 1) && dup_chr[j] == chr) held |= 1u << dup_var[j];
	if (held >> v & 1) for (v = 0; v < 2 && (held >> v & 1); v++) ;
	return v;
}
/* the 15 words (pens 1-15) to show for a palette from src: seat k's set when it is a later copy and src is its
 * character's palette as the cart has it, else src */
static const uint16_t *dup_words(unsigned k, const uint16_t *src)
{
	if (!(dup_live >> k & 1) || !dup_var[k]) return src;
	const uint16_t *base = &player_pal[dup_chr[k] - 1][0][1];
	for (unsigned i = 0; i < 15; i++) if (src[i] != base[i]) return src;
	return &player_pal[dup_chr[k] - 1][dup_var[k]][1];
}
/* the sprite palettes from the engine's palette buffer ($1800 + $100: the SNES's OBJ lines 0-7, BGR555): when the
 * character init counts a palette load ($049B), the lines whose words changed (bg_src's second half holds them as
 * last sent; a scene or a shell screen sets spr_pal_reset: all again); a seat's line again when its variant changed
 * (dup_variants) */
static void sprite_palettes(void)
{
	static unsigned seen = 0x100, seen3 = 0x100;
	unsigned dch = dup_variants();
	if (spr_pal_reset) { seen = seen3 = 0x100; spr_pal_reset = 0; }
	typedef uint16_t __attribute__((may_alias)) u16a;
	if (p3_game() && (r8(P3_PAL_N) != seen3 || (dch & 4))) {   /* P3's palette (its own buffer: p3.h) as palette 16 */
		seen3 = r8(P3_PAL_N);
		uint16_t w[15];
		for (unsigned k = 0; k < 15; k++) w[k] = (uint16_t)r16(P3_PAL + (k + 1) * 2);
		const uint16_t *s = dup_words(2, w);
		for (unsigned k = 0; k < 15; k++) pal_words[k] = pal_word(s[k]);
		pal_words[15] = 0;
		pal_put(0, 16 * 16, pal_words, 16);
	}
	if (r8(0x049b) == seen && !(dch & 3)) return;     /* the character init counts its palette loads in $049B */
	unsigned all = seen > 0xff;
	seen = r8(0x049b);
	unsigned seat_of_line[8] = { 3, 3, 3, 3, 3, 3, 3, 3 }, again = 0;   /* (P1's and P2's lines: +0D) */
	for (unsigned k = 0; k < 2; k++) {
		unsigned line = r8(0x0500 + 0x100 * k + 0x0d) & 7;
		if (dup_live >> k & 1) seat_of_line[line] = k;
		if (dch >> k & 1) again |= 1u << line;
	}
	const u16a *src = (const u16a *)&ram[0x1900];
	uint16_t *last = &bg_src[128];
	for (unsigned line = 0; line < 8; line++, src += 16, last += 16) {
		unsigned k = 1;
		if (!all && !(again >> line & 1)) while (k < 16 && src[k] == last[k]) k++;
		if (k == 16) continue;                         /* (this line as sent) */
		for (k = 0; k < 15; k++) last[k + 1] = src[k + 1];
		const uint16_t *s = seat_of_line[line] < 3 ? dup_words(seat_of_line[line], &last[1]) : &last[1];
		for (k = 0; k < 15; k++) pal_words[k] = pal_word(s[k]);
		pal_words[15] = 0;
		pal_put(0, line * 16, pal_words, 16);
	}
}

/* ---------------------------------------------------------------- the BGs */
/* The SNES's BG maps are four 32x32 slots (BG1: 0-1 on scroll2, BG2: 2-3 on scroll3); the world's screen j shows
 * its layer's slot j mod 2. game_assets.py renders each slot as it is in each state of the area (state 0 after the
 * load, then one state per copy of the sequence, a tree where the sequence branches) and the engine reports each finished copy (bg_copy_done,
 * game/engine/frame.c): the state steps and the columns in view are drawn again. The palettes are rebuilt from the
 * engine's BG palette buffer ($1800) through the area's recipes whenever $049A (the palette loads) changes. */
static const struct bg_area *bga = &bg_areas[0];
/* a layer's map layout: 0 the SNES's 64 x 32 (slots 0 / 1 side by side: the world's screen j shows slot j mod 2),
 * 1 32 x 64 (stacked: the map wraps at 512 px down and repeats every 256 px across). Areas 5 and $2A switch with
 * the sequence's op $0C, which queues $2107 / $2108 in $1E88 for the vertical blank ($C0:2762: then $1E88 = 0) */
static uint8_t bg_tall[2];
static unsigned bg_state, bg_pal_seen;
static int bg_lo[3], bg_hi[3];                       /* the world columns each layer's tilemap holds (2: scroll3's
                                                        * rows 32 on, the band below a raster split) */
#define BG_MISS (*(volatile uint16_t *)0xFFF818)     /* copies that were not the ones the area's table expects */
#define BG_STATE (*(volatile uint16_t *)0xFFF81A)    /* the BG state (the meter's: bg_copy_done keeps it) */
/* A layer's front pieces depend only on its scroll, the split, the map layout and the two slots' front images
 * (bg_fimg: the state's, or a patch's), and the camera stands still through most fights: the entries a layer made are
 * kept with those inputs, and copied again while they are the same (the speed pass 2: area 1's ~12 pieces cost ~55
 * per mille made, ~5 copied; area $29's ~80 at priority 3 ~150). Each layer's inputs in the work RAM's last page,
 * which nothing else uses ($FFF000-$FFF7BF: above the stack's top, under the meter at $FFF800), at $FFF000 + 20 l;
 * its entries in FRONT_BUF (below). A layer made after its inputs changed goes straight into the list (a scroll: no
 * copy); kept only when they hold for a second frame (ok 1); more than FRONT_CAP are made straight into the list
 * while the inputs hold (ok 2). A list cut short is never kept; bg_invalidate drops both (an area's start, a copy of
 * the sequence, a map layout change). A layer of many pieces: bg_front_layer, front_shift (the speed pass 4). */
struct front_key { uint32_t xy, s, img, lt; uint16_t n, ok; };   /* (x | y, sx | sy, img0 | img1, line | tall) */
#define FRONT_KEY ((struct front_key *)0xFFF000)
/* (the speed pass 4: the entries in the GFX RAM past the palettes' copy ($912000-$912FFF), two buffers a layer that
 * take turns (front_shift), 160 entries each, $914000-$9153FF; the key's ok: bits 0-7 as above, bit 8 the buffer
 * holding the entries now. Each part's slots' pieces and entries for front_shift at $FFF040 + 24 l (the page's
 * $FFF040-$FFF7BF held the entries before; $FFF070-$FFF7BF free) */
static volatile uint16_t *const front_buf[4] = { (volatile uint16_t *)0x914000, (volatile uint16_t *)0x914500,
	(volatile uint16_t *)0x914A00, (volatile uint16_t *)0x914F00 };
#define FRONT_BUF(l, b) (front_buf[(l) << 1 | (b)])   /* (no multiply: a layer's two, l << 1 | b) */
#define FRONT_CAP 160
#define FRONT_SHIFT_PIECES 24                         /* (front_shift: a layer whose two images hold this many) */
struct front_slots { uint16_t a[4], b[4], n[4]; };   /* (64 x 32: per part, its two slots' pieces [a, b) and entries) */
#define FRONT_SLOT ((struct front_slots *)0xFFF040)
static uint32_t fb_key[2] = { 0xffffffffu, 0xffffffffu };   /* (bg_front_layer: a layer of many pieces, by its images) */
static uint8_t fb_big[2];
/* A step of the BG state (bg_state_to) changes one slot's image (the copy of the sequence writes one slot of the map):
 * only that slot's columns in the window are drawn again, not both layers' (the speed pass 3: a step cost ~450-560 per
 * mille, both layers' ~40 columns with the patches' overlays). Per layer (scroll2, scroll3's own window) the slots to
 * draw again at its next bg_layer_band (bits 0-1), and per slot key (layer << 1 | slot) whether its columns are first
 * compared, the old image's against the new one's (no patch overlay on that slot before or after: a column is then
 * its image's alone, so an equal one is left), with the old image. In the free page ($FFF7C2-$FFF7C8: the bss is
 * full; crt0 clears it). */
#define BG_DIRTY ((uint8_t *)0xFFF7C2)
#define BG_DCMP (*(uint8_t *)0xFFF7C4)
#define BG_OLDIMG ((uint8_t *)0xFFF7C5)
static void bg_invalidate(void)
{
	for (int l = 0; l < 3; l++) { bg_lo[l] = 1; bg_hi[l] = 0; }
	FRONT_KEY[0].ok = FRONT_KEY[1].ok = 0;            /* (the front pieces made again) */
	fb_key[0] = fb_key[1] = 0xffffffffu;
	BG_DIRTY[0] = BG_DIRTY[1] = 0; BG_DCMP = 0;
}
/* The BG patches ($C0:BE9C: the main loop writes the patch a task leaves in $0FA7 (VRAM word) / $0FA9 (data) into the
 * BG's map, then clears $0FA7): the breakable scenery's broken graphics and the BG animation's frames
 * (game/engine/scenery.c). Each patch is converted as overlays of the cells it changes in every image its slot
 * shows (game_assets.py area_patches, bga->ptab / patch); a patch taken is kept (a bit by its number, per slot), an
 * animation's frame in place of its group's last; its overlay for the image a slot shows is drawn over that image's
 * columns until a copy of the sequence writes over its words (bga->wipe: the SNES's map then holds the copy's). A
 * patch that changes the image's front pixels (a shutter in front of the characters) has its own front pieces:
 * bg_front_pick, bg_fimg. */
static uint32_t bg_patch_on[2];                      /* per slot of a layer: the patches shown there */
static uint16_t bg_fimg[4];                          /* per slot (layer << 1 | slot) the image whose front pieces show */
/* per slot (layer << 1 | slot) the records on for the image the state shows there (each column drawn walks only
 * these: game_assets.py keeps them to BG_ACT_MAX) */
#define BG_ACT_MAX 8
static uint8_t bg_act[4][BG_ACT_MAX];                /* (record numbers: the work RAM is tight) */
static uint8_t bg_nact[4];
/* a patch taken: its group's records out of its slots' lists, its own for the images shown there in */
static void bg_patch_active_take(unsigned l, unsigned slots, uint32_t g, unsigned p)
{
	const uint8_t *st = &bga->state[bg_state * 4];
	for (unsigned k = 0; k < 2; k++) {
		if (!(slots >> k & 1)) continue;
		unsigned key = l << 1 | k, m = 0;
		for (unsigned n = 0; n < bg_nact[key]; n++) {
			unsigned r = bg_act[key][n];
			if (!(g >> (bga->patch[1 + 4 * r] >> 3) & 1)) bg_act[key][m++] = (uint8_t)r;
		}
		const uint16_t *q = bga->patch;
		for (unsigned n = 0, e = *q++; n < e; n++, q += 4)
			if ((q[0] & 3) == key && q[1] == st[key] && q[0] >> 3 == p) {
				if (m < BG_ACT_MAX) bg_act[key][m++] = (uint8_t)n;
				break;
			}
		bg_nact[key] = (uint8_t)m;
	}
}
static void bg_patch_active(void)
{
	const uint8_t *st = &bga->state[bg_state * 4];
	bg_nact[0] = bg_nact[1] = bg_nact[2] = bg_nact[3] = 0;
	const uint16_t *q = bga->patch;
	for (unsigned n = 0, e = *q++; n < e; n++, q += 4) {
		unsigned s = q[0] & 3;
		if (q[1] == st[s] && (bg_patch_on[s & 1] >> (q[0] >> 3) & 1) && bg_nact[s] < BG_ACT_MAX)
			bg_act[s][bg_nact[s]++] = (uint8_t)n;
	}
}
static void bg_front_pick(void)
{
	const uint8_t *st = &bga->state[bg_state * 4];
	for (unsigned s = 0; s < 4; s++) {                 /* (the records on for the images shown: bg_act) */
		bg_fimg[s] = st[s];
		for (unsigned n = 0; n < bg_nact[s]; n++) {
			const uint16_t *q = bga->patch + 1 + 4 * bg_act[s][n];
			if (q[3] != 0xffff) bg_fimg[s] = q[3];
		}
	}
}
static void bg_patch_cols(unsigned how, unsigned cols0, unsigned cols1, unsigned anim);
/* A patch taken shows as the SNES's does, the tiles and the front pieces together: the sprite list made in a frame
 * shows from the next vertical blank, so the front pieces are picked at the next frame's start (bg_patch_vblank) and
 * the columns redrawn at the start of the one after, in its vertical blank (redrawn when taken, during the picture,
 * the door's tiles moved a frame before its front pieces, torn across). Per stage: the ptab's rows / layer / slots
 * word | $80 (0: none), the slots' columns. */
static uint16_t bg_pend[2][4];                       /* (+3: an animation's patch number + 1, else 0) */
static uint8_t bg_pick_pend;
static void bg_patch_vblank(void)
{
	if (bg_pend[1][0]) bg_patch_cols(bg_pend[1][0], bg_pend[1][1], bg_pend[1][2], bg_pend[1][3]);
	bg_pend[1][0] = bg_pend[0][0]; bg_pend[1][1] = bg_pend[0][1]; bg_pend[1][2] = bg_pend[0][2];
	bg_pend[1][3] = bg_pend[0][3];
	bg_pend[0][0] = 0;
	if (bg_pick_pend) { bg_pick_pend = 0; bg_front_pick(); }
}
static void bg_patch_take(void)
{
	unsigned v = r16(0x0fa7);
	if (!v) return;
	w16(0x0fa7, 0);
	unsigned lo = r16(0x0fa9), bank = r8(0x0fab);
	const uint16_t *q = bga->ptab;
	for (unsigned p = 0; q[0]; p++, q += 6)
		if (q[0] == v && q[1] == lo && q[2] >> 8 == bank) {
			uint32_t g = ((1u << (q[2] >> 5 & 7)) - 1) << (q[2] & 31);   /* (its group: a frame replaces the last) */
			for (unsigned s = 0; s < 2; s++)
				if (q[3] >> s & 1) bg_patch_on[s] = (bg_patch_on[s] & ~g) | 1u << p;
			bg_patch_active_take(q[3] >> 2 & 1, q[3] & 3, g, p);
			bg_pend[0][0] = (uint16_t)(q[3] | 0x80);
			bg_pend[0][1] = q[4]; bg_pend[0][2] = q[5];
			bg_pend[0][3] = (uint16_t)(q[2] >> 5 & 7 ? p + 1 : 0);   /* (a group of frames) */
			bg_pick_pend = 1;
			break;
		}
	(*(volatile uint16_t *)0xFFF8D6)++;               /* (MAME Lua: the patches taken, draws.tsv) */
}
/* the overlays on image img's column col (in its slot: 0 / 1) of layer l, into the tilemap column m (rows dup on):
 * each record's cells by column (bg_cells: its column range, per column its first cell) */
static const uint16_t *bg_only;                      /* (bg_patch_cols: only this record, 0: none, for bg_only_key) */
static int bg_only_key = -1;
static void bg_patch_column(int l, unsigned slot, unsigned img, unsigned col, volatile uint32_t *m, unsigned dup, unsigned r0)
{
	unsigned key = (unsigned)(l << 1) | slot;
	int only = bg_only_key == (int)key;
	for (unsigned n = 0; n < (only ? 1u : bg_nact[key]); n++) {
		const uint16_t *q = only ? bg_only : bga->patch + 1 + 4 * bg_act[key][n];
		if (!q || q[1] != img) continue;
		const uint16_t *b = bg_cells + q[2];
		unsigned c0 = b[0] >> 8, c1 = b[0] & 0xff;
		if (col < c0 || col > c1) continue;
		const uint16_t *c = b + (c1 - c0 + 3) + 2 * b[1 + col - c0];
		for (unsigned k = b[2 + col - c0] - b[1 + col - c0]; k; k--, c += 2) {
			uint32_t w = (uint32_t)c[0] << 16 | (c[1] & 0x7f);
			unsigned r = r0 + (c[1] >> 7 & 15);
			m[r] = w;
			m[r + dup] = w;
		}
	}
}
/* The SNES's sprite DMA queue as the BG animation task sees it (game/engine/sys.h): an object's or small object's
 * frame change with chunks queues them ($0FC0), the main loop's next pass sends them and clears it, and the task
 * (after the objects' tasks in the pass) waits while it is busy: area $26's monitors, every 4 frames, wait 1-4 more
 * now and then, as on the SNES. Kept in a byte of the queue's own work RAM, which the CPS-2 build does not use;
 * cleared before each game_frame. */
#define SPRITE_QUEUE 0x0fc4
void sprite_queue_note(void) { w8(SPRITE_QUEUE, 1); }
int sprite_queue_busy(void) { return r8(SPRITE_QUEUE); }
/* a step of the state: the patches its copy writes over are gone from that slot */
static void bg_state_to(unsigned k)
{
	/* the slots as they are drawn now: each column of slot key is its image with the records bg_act[key] over it */
	uint8_t oimg[4], onact[4], oact[4][BG_ACT_MAX];
	const uint8_t *os = &bga->state[bg_state * 4];
	for (unsigned s = 0; s < 4; s++) {
		oimg[s] = os[s]; onact[s] = bg_nact[s];
		for (unsigned n = 0; n < bg_nact[s]; n++) oact[s][n] = bg_act[s][n];
	}
	bg_state = k;
	BG_STATE = (uint16_t)k;
	for (const uint16_t *w = bga->wipe; w[0] != 0xffff; w += 3)
		if (w[0] >> 1 == k) bg_patch_on[w[0] & 1] &= ~((uint32_t)w[2] << 16 | w[1]);
	bg_patch_active();
	/* only the slots whose image or records changed are drawn again (BG_DIRTY); all of it as before when a patch's
	 * columns are still to be drawn (bg_pend: they show at their own vertical blank, not with this step's) or a step
	 * is still to be drawn */
	const uint8_t *ns = &bga->state[k * 4];
	int all = bg_pend[0][0] || bg_pend[1][0] || BG_DIRTY[0] || BG_DIRTY[1];
	unsigned dirty[2] = { 0, 0 }, dcmp = 0;
	for (unsigned s = 0; s < 4 && !all; s++) {
		int same = ns[s] == oimg[s] && bg_nact[s] == onact[s];
		for (unsigned n = 0; same && n < onact[s]; n++) same = bg_act[s][n] == oact[s][n];
		if (same) continue;
		dirty[s >> 1] |= 1u << (s & 1);
		if (!onact[s] && !bg_nact[s]) { dcmp |= 1u << s; BG_OLDIMG[s] = oimg[s]; }
	}
	if (all) bg_invalidate();
	else {
		BG_DIRTY[0] = (uint8_t)dirty[0]; BG_DIRTY[1] = (uint8_t)dirty[1]; BG_DCMP = (uint8_t)dcmp;
		if (dirty[1]) { bg_lo[2] = 1; bg_hi[2] = 0; }   /* (scroll3's band below a raster split: all of it again) */
		/* (the front pieces: their keys hold the slots' front images, bg_front_pick's, so a layer whose images
		 * changed makes them again by itself) */
	}
	bg_front_pick();
}
/* the states are a tree (the sequence's branches): the copy moves to the child it is; one no child is: counted,
 * and the first child taken (a linear area keeps going) */
void bg_copy_done(unsigned kind, unsigned vram)
{
	unsigned first = 0;
	for (unsigned k = bg_state + 1; k < bga->nstates; k++) {
		if (bga->parent[k] != bg_state) continue;
		if (bga->copy_kind[k] == kind && bga->copy_end[k] == vram) { bg_state_to(k); return; }
		if (!first) first = k;
	}
	BG_MISS++;
	if (first) bg_state_to(first);
}
/* Only the palettes whose source rows in $1800 changed are rebuilt (the palette cycling bumps $049A nearly every
 * frame for a few colours; rebuilding them all cost ~60 per mille). bg_pal_seen = 0x100: everything again. The
 * recipes name BG lines 0-7 only (a tile's palette is 3 bits: entries below $80), so only those are compared (the OBJ
 * lines, which the character init loads, are sprite_palettes'); a recipe's lines as a mask by a table (pal_row). */
#define PAL_ROW(r) ((r) ? 1u << ((r) >> 4) : 0)              /* (entry 0: no pen) */
static const uint16_t pal_row[256] = { PAL_256(PAL_ROW) };
static inline unsigned pal_rows(const uint8_t *rc)
{
	return pal_row[rc[0]] | pal_row[rc[1]] | pal_row[rc[2]] | pal_row[rc[3]] | pal_row[rc[4]] | pal_row[rc[5]]
		| pal_row[rc[6]] | pal_row[rc[7]] | pal_row[rc[8]] | pal_row[rc[9]] | pal_row[rc[10]] | pal_row[rc[11]]
		| pal_row[rc[12]] | pal_row[rc[13]] | pal_row[rc[14]];
}
/* (the speed pass 3: a palette is made again only when an entry its recipe reads changed, game_assets.py's rmask;
 * one whose lines changed but not its entries was made the same as it is. The palette cycling in some areas moves a
 * few entries of a line that most recipes read: the lines' test made ~60 palettes again, ~500 per mille in one
 * frame. A frame in which a line test would have made one sets the palette's write flag as pal_put does, so
 * screen_fx sees the same frames) */
static inline int pal_hits(const uint32_t *m, const uint32_t *cm, unsigned all)
{
	return all ? (m[0] | m[1] | m[2] | m[3]) != 0 : ((m[0] & cm[0]) | (m[1] & cm[1]) | (m[2] & cm[2]) | (m[3] & cm[3])) != 0;
}
/* (the speed pass 6) BG lines 0-7's entries converted, kept as bg_src changes: bg_palettes converts each entry whose
 * word changed (all of them while BG_CVT_OK is 0: power-on), [0] 0xF000 (no pen: a recipe's 0). In the free page
 * ($FFF070-$FFF16F, the flag $FFF170: the bss is full; crt0 clears it) */
#define BG_CVT ((uint16_t *)0xFFF070)
#define BG_CVT_OK (*(uint8_t *)0xFFF170)
/* a palette from its recipe straight into the palette words, as pal_put puts pal_words: the copy and the palette RAM's
 * words (cps2_palette), or the copy alone while held (the pens through BG_CVT, pen 15 transparent 0). (The speed pass
 * 6: a pen a table look-up in 68000, ~56 cycles against the C's ~90 with its conversion on first use: a palette load
 * makes ~40 palettes, ~200 per mille) */
static inline __attribute__((always_inline)) void pal_build(int page, int index, const uint8_t *rc)
{
	volatile uint16_t *p = (volatile uint16_t *)CPS2_PALETTE + 0x200 * page + index;
	cps2_pal_dirty[page] |= 1u << ((unsigned)index >> 4);
	cps2_pal_stage[page] &= ~(1u << ((unsigned)index >> 4));
	unsigned n = 14, t;
	_Static_assert(CPS2_PAL_BASE == 0x1000, "pal_build: the copy 0x2000 bytes on");
	if (!pal_hold) {
		__asm__ volatile(
			"1:	moveq #0,%[t]\n"
			"	move.b (%[rc])+,%[t]\n"
			"	add.w %[t],%[t]\n"
			"	move.w 0(%[cv],%[t].w),%[t]\n"
			"	move.w %[t],0x2000(%[p])\n"
			"	move.w %[t],(%[p])+\n"
			"	dbra %[n],1b\n"
			"	clr.w 0x2000(%[p])\n"
			"	clr.w (%[p])\n"
			: [p] "+a"(p), [rc] "+a"(rc), [n] "+d"(n), [t] "=&d"(t) : [cv] "a"(BG_CVT) : "cc", "memory");
		cps2_pal_written = 1;
		return;
	}
	p += CPS2_PAL_BASE;
	__asm__ volatile(
		"1:	moveq #0,%[t]\n"
		"	move.b (%[rc])+,%[t]\n"
		"	add.w %[t],%[t]\n"
		"	move.w 0(%[cv],%[t].w),(%[p])+\n"
		"	dbra %[n],1b\n"
		"	clr.w (%[p])\n"
		: [p] "+a"(p), [rc] "+a"(rc), [n] "+d"(n), [t] "=&d"(t) : [cv] "a"(BG_CVT) : "cc", "memory");
	pal_held = 1;
}
static void bg_palettes(void)
{
	if (r8(0x049a) == bg_pal_seen) return;
	unsigned all = bg_pal_seen > 0xff, changed = 0, ok = BG_CVT_OK;
	uint32_t cm[4];                                      /* the entries that changed (bit e & 31 of word e >> 5) */
	bg_pal_seen = r8(0x049a);
	typedef uint32_t __attribute__((may_alias)) u32a;
	const u32a *src = (const u32a *)&ram[0x1800];
	u32a *last = (u32a *)bg_src;
	uint16_t *cv = BG_CVT;
	for (unsigned j = 0, i = 0; j < 4; j++) {            /* (two words at a time: the 128 entries of lines 0-7) */
		uint32_t c = 0, bit = 1;                         /* (entries 2i, 2i + 1: the long's high word, its low word) */
		for (unsigned e = i + 16; i < e; i++, bit <<= 2) {
			uint32_t w = src[i], x = w ^ last[i];
			if (x || all) {
				last[i] = w; changed |= 1u << (i >> 3);
				if (x >> 16 || all) c |= bit;
				if ((x & 0xffff) || all) c |= bit << 1;
				if (ok) { cv[2 * i] = pal_word(w >> 16); cv[2 * i + 1] = pal_word(w & 0xffff); }
			}
		}
		cm[j] = c;
	}
	cv[0] = 0xF000;
	if (!changed) return;
	if (!((bga->layer[0].rows | bga->layer[1].rows | bga->front_rows) & changed)) return;   /* (none would be made) */
	if (!ok) {
		for (unsigned e = 1; e < 128; e++) cv[e] = pal_word(bg_src[e]);
		BG_CVT_OK = 1;
	}
	unsigned made = 0;
	/* (the speed pass 6: a palette cycle changes the entries of one word of cm, mostly: only that word tested) */
	unsigned one = 4;
	if (!all) {
		unsigned nz = (cm[0] != 0) | (cm[1] != 0) << 1 | (cm[2] != 0) << 2 | (cm[3] != 0) << 3;
		one = nz == 1 ? 0 : nz == 2 ? 1 : nz == 4 ? 2 : nz == 8 ? 3 : 4;
	}
	uint32_t c1 = one < 4 ? cm[one] : 0;
#define PAL_HIT(m) (one < 4 ? ((m)[one] & c1) != 0 : pal_hits(m, cm, all))
	for (int l = 0; l < 2; l++) {
		const struct bg_layer *L = &bga->layer[l];
		const uint8_t *rc = L->recipe;
		const uint32_t *m = L->rmask;
		for (unsigned p = 0; p < L->npal; p++, rc += 15, m += 4) {
			if (!PAL_HIT(m)) continue;
			pal_build(2 + l, p * 16, rc);
			made = 1;
		}
	}
	const uint8_t *rc = bga->front_rec;                   /* the front pieces' palettes: sprite palettes 17-31 */
	const uint32_t *m = bga->front_mask;
	for (unsigned p = 0; p < bga->nfront; p++, rc += 15, m += 4) {
		if (!PAL_HIT(m)) continue;
		pal_build(0, (17 + p) * 16, rc);
		made = 1;
	}
#undef PAL_HIT
	if (!made) { if (!pal_hold) cps2_pal_written = 1; else pal_held = 1; }   /* (as pal_put: see above) */
}
/* The SNES draws a BG tile with the priority bit above priority-2 sprites (FF3's characters, +0E from $041C, in
 * most areas). CPS-2 sets a whole layer above or below the sprites, so those pixels are drawn again as sprites
 * after the objects in the list (over them): BG2's, then BG1's (over BG2's), each image's pieces (game_assets.py front_area) for the two
 * screens in view. With the characters at priority 3 (over every BG) the same, under them (bg_front_under). */
static void bg_front_layers(int top, int bottom);
/* before the objects (under them): with the characters at priority 3, BG2's front pixels, which the SNES still
 * draws over BG1 (area $12's bulldozer: a BG2 all of priority), then BG1's, which the SNES draws over BG2's (area
 * 5's end: the fence over the brick wall; area $29): when BG2's drew none, scroll2 shows BG1's already */
static void bg_front_under(void)
{
	if (r8(0x041c) < 3 || (draw_pri_seen & 1)) return;   /* (a draw of priority 2: draw_objects puts them after it) */
	volatile uint16_t *o = cps2_obj;
	bg_front_layers(1, 1);
	if (cps2_obj != o) bg_front_layers(0, 0);
}
/* (over the objects of priority 2, both layers': draw_objects, between those of 2 and those of 3) */
static inline int muls16(int a, int b)                 /* (MULS.W: a 16 x 16 signed product, no library call) */
{
	int32_t r = (int16_t)a;
	__asm__("muls.w %1,%0" : "+d"(r) : "d"((int16_t)b) : "cc");
	return r;
}
/* a / b rounded down, by the 68000's 32 / 16 divide (the library's 32-bit divide cost ~20 per mille a frame here);
 * b > 0, the quotient within 16 bits */
static inline int fdiv16(int a, int b)
{
	int32_t v = a;
	__asm__("divs.w %1,%0" : "+d"(v) : "d"((int16_t)b) : "cc");
	int q = (int16_t)v;
	return (int16_t)(v >> 16) < 0 ? q - 1 : q;
}
/* BG2's scroll below the raster split ($C0:30DE: the IRQ at line $0419 + 2, when that is 4 lines inside the picture's
 * ($0415 / $0416), runs routine $041A of $C0:318F): 1 BG1's x, 3 x and y 0 (area $28's floor), 4 BG1's x times 1.5
 * (area 6: $C0:3206), 6 BG1's x and y (area 9); 5 writes BG2's own x again (no change), no area has the others. x1 /
 * y1: BG1's scroll (CPS px), y2 BG2's y. Returns the line (0: no split). */
static unsigned split_scroll(int x1, int y1, int y2, int *sx, int *sy)
{
	unsigned line = r8(0x0419), k = r8(0x041a);
	if (!line || ((line - 4) & 0xff) <= r8(0x0415) || ((line + 4) & 0xff) >= r8(0x0416)) return 0;
	if (k == 1) { *sx = x1; *sy = y2; }
	else if (k == 3) { *sx = 0; *sy = 0; }
	else if (k == 4) { unsigned a = r16(0x1e24) >> 4; *sx = (int)(a + (a >> 1)) * 3 / 2; *sy = y2; }
	else if (k == 6) { *sx = x1; *sy = y1; }
	else return 0;
	return line;
}
/* a front piece (a block of h px) at screen y p, at o (the list's room already looked at); split: only its 16 px tile
 * rows whose middle is in screen lines [r0, r1) (a block cut there: its rows' codes are 16 apart). Returns the next
 * entry. (The speed pass 3: the list's place in a register through a layer's pieces, cps2_obj written once at the
 * end: cps2_sprite's entry, priority 2) */
static inline __attribute__((always_inline)) volatile uint16_t *bg_front_piece(volatile uint16_t *o, int x, int p, int h,
	unsigned code, unsigned attr, int split, int r0, int r1)
{
	if (split && !(p + 8 >= r0 && p + h - 8 < r1)) {
		int t0 = (r0 - p + 7) >> 4, t1 = (r1 - p - 9) >> 4, n = h >> 4;   /* (the rows kept, visually) */
		if (t0 < 0) t0 = 0;
		if (t1 > n - 1) t1 = n - 1;
		if (t0 > t1) return o;
		int src = attr & 0x40 ? n - 1 - t1 : t0;        /* (y flipped: the block's rows from its bottom) */
		p += 16 * t0;
		code += 16 * (unsigned)src;
		attr = (attr & 0x0fff) | (unsigned)(t1 - t0) << 12;
	}
	o[0] = (uint16_t)(((x + 64) & 0x3ff) | 2 << 13);
	o[1] = (uint16_t)(((p + 16) & 0x3ff) | (((uint16_t)(code >> 16) & 3) << 13));
	o[2] = (uint16_t)code;
	o[3] = (uint16_t)attr;
	return o + 4;
}
/* one layer's pieces at a scroll (x, y in CPS px; tall: the 32 x 64 map); split: only [r0, r1) (bg_front_piece).
 * Inlined at each call: the calls without a split keep none of its tests. 0: the list is full. */
static inline unsigned front_find(const uint16_t *f, unsigned a, unsigned b, int v)   /* the first piece at x >= v */
{
	while (a < b) { unsigned m = (a + b) >> 1; if ((int)f[m * 4] < v) a = m + 1; else b = m; }
	return a;
}
/* (front_shift's slots, kept as a layer is made whole: slot s of the part its pieces [a, b) and entries) */
static inline __attribute__((always_inline)) void front_rec_put(struct front_slots *rec, unsigned part, int s,
	const uint16_t *f, unsigned a, unsigned e, int hi, const volatile uint16_t *o0, const volatile uint16_t *o)
{
	if (!rec || s < 0) return;
	unsigned i = part * 2 + (unsigned)s;
	rec->a[i] = (uint16_t)a; rec->b[i] = (uint16_t)front_find(f, a, e, hi); rec->n[i] = (uint16_t)((o - o0) >> 2);
}
static inline __attribute__((always_inline)) int bg_front_part(int l, int x, int y, int tall, int split, int r0, int r1,
	int cull, struct front_slots *rec, unsigned part)   /* (cull: the speed pass 4's, the pieces wholly left of the
	                                                      * screen not made; never with a split. rec: the slots kept) */
{
	const struct bg_layer *L = &bga->layer[l];
	int wrap = tall ? 0x1ff : 0xff;
	int j = fdiv16(x, 384);
	volatile uint16_t *o = cps2_obj, *const end = cps2_obj_end;
	int r = 1;
	unsigned ra = 0, re = 0;                           /* (rec: this slot's first piece, its image's end, hi, o) */
	int rhi = 0, rs = -1;
	const volatile uint16_t *ro = o;
	for (int s = 0; s < (tall ? 4 : 2); front_rec_put(rec, part, rs, L->front, ra, re, rhi, ro, o), s++,
		j += tall ? (s & 1) ^ 1 : 1) {
		int v = tall ? s & 1 : 0;                      /* (tall: the top and bottom slots of two repeats) */
		unsigned img = bg_fimg[l * 2 + (tall ? v : (j & 1))];   /* (the state's image, or a patch's: bg_front_pick) */
		unsigned k = L->front_at[img], e = L->front_at[img + 1];
		ra = re = k; rhi = 0; ro = o; rs = s;
		if (k == e) continue;
		int ox = muls16(j, 384) - x;
		/* the pieces are by x: the first that can show (its left edge past -256 on screen), then until past
		 * the screen's right edge */
		int lo = -255 - ox, hi = 384 - ox, dy = v * 256 - y;
		unsigned a = k, b = e;
		while (a < b) { unsigned m = (a + b) >> 1; if ((int)L->front[m * 4] < lo) a = m + 1; else b = m; }
		ra = a; re = e; rhi = hi;
		if (cull && !split && hi >= 0 && hi <= 0x7fff) {
			/* (the speed pass 3: no split, the pieces in 68000, the loop below's: x and the line in 16 bits, their low
			 * 10 / 9 bits being all an entry keeps (hi is 0-767: q[0] < hi as words); the height from the attribute's
			 * high byte; code and attribute one long; y 0 (no block runs past the map's last row) a loop without that
			 * test. ~190-220 cycles a piece against the C's ~290: area $29's ~70-140 pieces a frame its camera moves.
			 * The speed pass 4: the pieces left of the screen's edge first, each one whose right edge (its x + its
			 * width, the attribute's bits 8-11) is not past it skipped: it shows nowhere (its tiles land in the 64 px
			 * the picture leaves out, the 10-bit x wrapped), and in area $29 a quarter of the pieces made were those.
			 * Until the first piece at x >= u (u = -15 - ox: from there any piece's 16 px reach the screen); its own
			 * copy of the body, so it goes on testing) */
			const uint16_t *q = &L->front[a * 4], *qe = &L->front[e * 4];
			int16_t ox64 = (int16_t)(ox + 64), yw16 = (int16_t)(wrap + 1 - 16), hw = (int16_t)hi, w16 = (int16_t)wrap;
			int16_t dyw = (int16_t)dy;
			int32_t u = (int16_t)(-15 - ox);
#define FRONT_BODY_Y(a3, a4)                                                                                          \
					"	move.w 2(%[q]),%%d1\n"         /* p = (q[1] + dy) & wrap */                           \
					"	add.w %[dy],%%d1\n"                                                                   \
					"	and.w %[wrap],%%d1\n"                                                                 \
					"	moveq #0,%%d2\n"               /* p + h > wrap + 1: p + (attr >> 8 & $F0) > wrap + 1 - 16 */ \
					"	move.b 6(%[q]),%%d2\n"                                                                \
					"	and.w #0xf0,%%d2\n"                                                                   \
					"	add.w %%d1,%%d2\n"                                                                    \
					"	cmp.w %[yw],%%d2\n"                                                                   \
					"	ble.s " a3 "f\n"                                                                      \
					"	cmp.l %[end],%[o]\n"                                                                  \
					"	jcc 8f\n"                                                                             \
					"	move.w %%d0,%%d2\n"            /* the entry at p - wrap - 1 */                        \
					"	add.w %[ox],%%d2\n"                                                                   \
					"	and.w #0x3ff,%%d2\n"                                                                  \
					"	or.w #0x4000,%%d2\n"                                                                  \
					"	move.w %%d2,(%[o])+\n"                                                                \
					"	move.w %%d1,%%d2\n"                                                                   \
					"	sub.w %[wrap],%%d2\n"                                                                 \
					"	add.w #15,%%d2\n"              /* (p - wrap - 1 + 16) */                              \
					"	and.w #0x3ff,%%d2\n"                                                                  \
					"	move.w %%d2,(%[o])+\n"                                                                \
					"	move.l 4(%[q]),(%[o])+\n"                                                             \
					a3 ":	cmp.w #224,%%d1\n"             /* p < 224 */                                  \
					"	bcc.s " a4 "f\n"                                                                      \
					"	cmp.l %[end],%[o]\n"                                                                  \
					"	jcc 8f\n"                                                                             \
					"	add.w %[ox],%%d0\n"                                                                   \
					"	and.w #0x3ff,%%d0\n"                                                                  \
					"	or.w #0x4000,%%d0\n"                                                                  \
					"	move.w %%d0,(%[o])+\n"                                                                \
					"	add.w #16,%%d1\n"                                                                     \
					"	and.w #0x3ff,%%d1\n"                                                                  \
					"	move.w %%d1,(%[o])+\n"                                                                \
					"	move.l 4(%[q]),(%[o])+\n"
#define FRONT_BODY_0(a4)                                                                                              \
					"	move.w 2(%[q]),%%d1\n"                                                                \
					"	add.w %[dy],%%d1\n"                                                                   \
					"	and.w %[wrap],%%d1\n"                                                                 \
					"	cmp.w #224,%%d1\n"                                                                    \
					"	bcc.s " a4 "f\n"                                                                      \
					"	cmp.l %[end],%[o]\n"                                                                  \
					"	jcc 8f\n"                                                                             \
					"	add.w %[ox],%%d0\n"                                                                   \
					"	and.w #0x3ff,%%d0\n"                                                                  \
					"	or.w #0x4000,%%d0\n"                                                                  \
					"	move.w %%d0,(%[o])+\n"                                                                \
					"	add.w #16,%%d1\n"                                                                     \
					"	and.w #0x3ff,%%d1\n"                                                                  \
					"	move.w %%d1,(%[o])+\n"                                                                \
					"	move.l 4(%[q]),(%[o])+\n"
/* (the left pieces: x below u, so below hi too; shown when x + (width - 16) >= u) */
#define FRONT_LEFT                                                                                                    \
					"0:	cmp.l %[qe],%[q]\n"                                                                   \
					"	jcc 9f\n"                                                                             \
					"	move.w (%[q]),%%d0\n"                                                                 \
					"	cmp.w %[u],%%d0\n"                                                                    \
					"	jge 1f\n"                      /* (from here every piece reaches the screen) */       \
					"	moveq #15,%%d2\n"                                                                     \
					"	and.b 6(%[q]),%%d2\n"                                                                 \
					"	lsl.w #4,%%d2\n"                                                                      \
					"	add.w %%d0,%%d2\n"                                                                    \
					"	cmp.w %[u],%%d2\n"                                                                    \
					"	jlt 5f\n"                      /* (wholly left of the screen: not made) */
			if (y) {
				__asm__ volatile(
					FRONT_LEFT
					FRONT_BODY_Y("3", "5")
					"5:	addq.l #8,%[q]\n"
					"	jra 0b\n"
					"1:	cmp.l %[qe],%[q]\n"
					"	bcc.s 9f\n"
					"	move.w (%[q]),%%d0\n"          /* (int)q[0] < hi */
					"	cmp.w %[hi],%%d0\n"
					"	bcc.s 9f\n"
					FRONT_BODY_Y("3", "4")
					"4:	addq.l #8,%[q]\n"
					"	bra.s 1b\n"
					"8:	sub.l %[qe],%[qe]\n"           /* (the list full: qe 0) */
					"9:\n"
					: [q] "+a"(q), [o] "+a"(o), [qe] "+a"(qe)
					: [end] "a"(end), [u] "a"(u), [hi] "d"(hw), [dy] "d"(dyw), [wrap] "d"(w16), [yw] "d"(yw16), [ox] "d"(ox64)
					: "d0", "d1", "d2", "cc", "memory");
			} else {
				__asm__ volatile(
					FRONT_LEFT
					FRONT_BODY_0("5")
					"5:	addq.l #8,%[q]\n"
					"	jra 0b\n"
					"1:	cmp.l %[qe],%[q]\n"
					"	bcc.s 9f\n"
					"	move.w (%[q]),%%d0\n"
					"	cmp.w %[hi],%%d0\n"
					"	bcc.s 9f\n"
					FRONT_BODY_0("4")
					"4:	addq.l #8,%[q]\n"
					"	bra.s 1b\n"
					"8:	sub.l %[qe],%[qe]\n"
					"9:\n"
					: [q] "+a"(q), [o] "+a"(o), [qe] "+a"(qe)
					: [end] "a"(end), [u] "a"(u), [hi] "d"(hw), [dy] "d"(dyw), [wrap] "d"(w16), [ox] "d"(ox64)
					: "d0", "d1", "d2", "cc", "memory");
			}
#undef FRONT_BODY_Y
#undef FRONT_BODY_0
#undef FRONT_LEFT
			if (!qe) { r = 0; goto full; }
			continue;
		}
		if (!split && hi >= 0 && hi <= 0xffff) {
			/* (the speed pass 3: no split, the pieces in 68000, the loop below's: x and the line in 16 bits, their low
			 * 10 / 9 bits being all an entry keeps (hi is 0-767: q[0] < hi as words); the height from the attribute's
			 * high byte; code and attribute one long; y 0 (no block runs past the map's last row) a loop without that
			 * test. ~190-220 cycles a piece against the C's ~290: area $29's ~70-140 pieces a frame its camera moves) */
			const uint16_t *q = &L->front[a * 4], *qe = &L->front[e * 4];
			int16_t ox64 = (int16_t)(ox + 64), yw16 = (int16_t)(wrap + 1 - 16), hw = (int16_t)hi, w16 = (int16_t)wrap;
			int16_t dyw = (int16_t)dy;
			if (y) {
				__asm__ volatile(
					"1:	cmp.l %[qe],%[q]\n"
					"	bcc.s 9f\n"
					"	move.w (%[q]),%%d0\n"          /* (int)q[0] < hi */
					"	cmp.w %[hi],%%d0\n"
					"	bcc.s 9f\n"
					"	move.w 2(%[q]),%%d1\n"         /* p = (q[1] + dy) & wrap */
					"	add.w %[dy],%%d1\n"
					"	and.w %[wrap],%%d1\n"
					"	moveq #0,%%d2\n"               /* p + h > wrap + 1: p + (attr >> 8 & $F0) > wrap + 1 - 16 */
					"	move.b 6(%[q]),%%d2\n"
					"	and.w #0xf0,%%d2\n"
					"	add.w %%d1,%%d2\n"
					"	cmp.w %[yw],%%d2\n"
					"	ble.s 3f\n"
					"	cmp.l %[end],%[o]\n"
					"	bcc.s 8f\n"
					"	move.w %%d0,%%d2\n"            /* the entry at p - wrap - 1 */
					"	add.w %[ox],%%d2\n"
					"	and.w #0x3ff,%%d2\n"
					"	or.w #0x4000,%%d2\n"
					"	move.w %%d2,(%[o])+\n"
					"	move.w %%d1,%%d2\n"
					"	sub.w %[wrap],%%d2\n"
					"	add.w #15,%%d2\n"              /* (p - wrap - 1 + 16) */
					"	and.w #0x3ff,%%d2\n"
					"	move.w %%d2,(%[o])+\n"
					"	move.l 4(%[q]),(%[o])+\n"
					"3:	cmp.w #224,%%d1\n"             /* p < 224 */
					"	bcc.s 4f\n"
					"	cmp.l %[end],%[o]\n"
					"	bcc.s 8f\n"
					"	add.w %[ox],%%d0\n"
					"	and.w #0x3ff,%%d0\n"
					"	or.w #0x4000,%%d0\n"
					"	move.w %%d0,(%[o])+\n"
					"	add.w #16,%%d1\n"
					"	and.w #0x3ff,%%d1\n"
					"	move.w %%d1,(%[o])+\n"
					"	move.l 4(%[q]),(%[o])+\n"
					"4:	addq.l #8,%[q]\n"
					"	bra.s 1b\n"
					"8:	sub.l %[qe],%[qe]\n"           /* (the list full: qe 0) */
					"9:\n"
					: [q] "+a"(q), [o] "+a"(o), [qe] "+a"(qe)
					: [end] "a"(end), [hi] "d"(hw), [dy] "d"(dyw), [wrap] "d"(w16), [yw] "d"(yw16), [ox] "d"(ox64)
					: "d0", "d1", "d2", "cc", "memory");
			} else {
				__asm__ volatile(
					"1:	cmp.l %[qe],%[q]\n"
					"	bcc.s 9f\n"
					"	move.w (%[q]),%%d0\n"
					"	cmp.w %[hi],%%d0\n"
					"	bcc.s 9f\n"
					"	move.w 2(%[q]),%%d1\n"
					"	add.w %[dy],%%d1\n"
					"	and.w %[wrap],%%d1\n"
					"	cmp.w #224,%%d1\n"
					"	bcc.s 4f\n"
					"	cmp.l %[end],%[o]\n"
					"	bcc.s 8f\n"
					"	add.w %[ox],%%d0\n"
					"	and.w #0x3ff,%%d0\n"
					"	or.w #0x4000,%%d0\n"
					"	move.w %%d0,(%[o])+\n"
					"	add.w #16,%%d1\n"
					"	and.w #0x3ff,%%d1\n"
					"	move.w %%d1,(%[o])+\n"
					"	move.l 4(%[q]),(%[o])+\n"
					"4:	addq.l #8,%[q]\n"
					"	bra.s 1b\n"
					"8:	sub.l %[qe],%[qe]\n"
					"9:\n"
					: [q] "+a"(q), [o] "+a"(o), [qe] "+a"(qe)
					: [end] "a"(end), [hi] "d"(hw), [dy] "d"(dyw), [wrap] "d"(w16), [ox] "d"(ox64)
					: "d0", "d1", "d2", "cc", "memory");
			}
			if (!qe) { r = 0; goto full; }
			continue;
		}
		const uint16_t *q = &L->front[a * 4], *qe = &L->front[e * 4];
#if defined(__mc68000__)
		if (split && hi >= 0 && hi <= 0x7fff && (r0 == -32768 || r1 == 32767)) {
			/* (the speed pass 4: a raster split's two parts in 68000 too, area 9: ~290 cycles a piece in C) The loop
			 * above's with each entry's place against the split first, by its top P and P + hh (hh = attr >> 8 & $F0,
			 * the block's height less 16), against b = r1 - 8 above the split (r0 -32768) and r0 - 8 below it (r1
			 * 32767), the wrap entry's P = p - W (W = wrap + 1: against b + W): whole above when P + hh < b, below when
			 * P >= b; none above when P >= b, below when P + hh < b; else (P < b <= P + hh) it is cut, and its piece
			 * leaves the loop for the C below (bg_front_piece's cut), then the loop goes on after it */
			int16_t ox64 = (int16_t)(ox + 64), hw = (int16_t)hi, w16 = (int16_t)wrap;
			int16_t yw16 = y ? (int16_t)(wrap + 1 - 16) : 32767, dyw = (int16_t)dy;   /* (y 0: no wrap entry) */
			int above = r0 == -32768;
			int32_t bm = above ? r1 - 8 : r0 - 8, bw = bm + wrap + 1;
			int16_t u16 = cull ? (int16_t)(-15 - ox) : (int16_t)-32768;
			for (;;) {
/* (the speed pass 6: with cull, as the layers without a split (FRONT_LEFT), the pieces left of u = -15 - ox first, one
 * wholly left of the screen not made: area 3's split (its BG2's two parts, ~60 per mille a frame its camera pans)
 * made ~2 / 5 of them; u -32768 without cull: none is) */
#define FRONT_SPLIT_CORE(NOW, NOM, BACK)                                                                              \
"	move.w 2(%[q]),%%d1\n"                                                \
					"	add.w %[dy],%%d1\n"                                                   \
					"	and.w %[wrap],%%d1\n"                 /* P */                         \
					"	moveq #0,%%d2\n"                                                      \
					"	move.b 6(%[q]),%%d2\n"                                                \
					"	and.w #0xf0,%%d2\n"                                                   \
					"	add.w %%d1,%%d2\n"                    /* P + hh */                    \
					"	cmp.w %[yw],%%d2\n"                   /* (a wrap entry: cut?) */      \
					"	ble.s 3f\n"                                                           \
					"	cmp.w %[bw],%%d2\n"                                                   \
					"	blt.s 3f\n"                                                           \
					"	cmp.w %[bw],%%d1\n"                                                   \
					"	jlt 9f\n"                                                             \
					"3:	cmp.w #224,%%d1\n"                    /* (the entry: cut?) */         \
					"	bcc.s 2f\n"                                                           \
					"	cmp.w %[bm],%%d2\n"                                                   \
					"	blt.s 2f\n"                                                           \
					"	cmp.w %[bm],%%d1\n"                                                   \
					"	jlt 9f\n"                                                             \
					"2:	cmp.w %[yw],%%d2\n"                                                   \
					"	ble.s 4f\n"                                                           \
					NOW                                           /* (none: on to 4) */           \
					"	cmp.l %[end],%[o]\n"                                                  \
					"	jcc 8f\n"                                                             \
					"	move.w %%d0,%%d2\n"                   /* the entry at p - wrap - 1 */ \
					"	add.w %[ox],%%d2\n"                                                   \
					"	and.w #0x3ff,%%d2\n"                                                  \
					"	or.w #0x4000,%%d2\n"                                                  \
					"	move.w %%d2,(%[o])+\n"                                                \
					"	move.w %%d1,%%d2\n"                                                   \
					"	sub.w %[wrap],%%d2\n"                                                 \
					"	add.w #15,%%d2\n"                                                     \
					"	and.w #0x3ff,%%d2\n"                                                  \
					"	move.w %%d2,(%[o])+\n"                                                \
					"	move.l 4(%[q]),(%[o])+\n"                                             \
					"	moveq #0,%%d2\n"                      /* (P + hh again) */            \
					"	move.b 6(%[q]),%%d2\n"                                                \
					"	and.w #0xf0,%%d2\n"                                                   \
					"	add.w %%d1,%%d2\n"                                                    \
					"4:	cmp.w #224,%%d1\n"                                                    \
					"	bcc.s 5f\n"                                                           \
					NOM                                           /* (none: on to 5) */           \
					"	cmp.l %[end],%[o]\n"                                                  \
					"	jcc 8f\n"                                                             \
					"	add.w %[ox],%%d0\n"                                                   \
					"	and.w #0x3ff,%%d0\n"                                                  \
					"	or.w #0x4000,%%d0\n"                                                  \
					"	move.w %%d0,(%[o])+\n"                                                \
					"	add.w #16,%%d1\n"                                                     \
					"	and.w #0x3ff,%%d1\n"                                                  \
					"	move.w %%d1,(%[o])+\n"                                                \
					"	move.l 4(%[q]),(%[o])+\n"                                             \
					"5:	addq.l #8,%[q]\n"                                                     \
					"	jra " BACK "\n"
#define FRONT_SPLIT_BODY(NOW, NOM)                                                                                    \
				__asm__ volatile(                                                                             \
					"0:	cmp.l %[qe],%[q]\n"                                                   \
					"	jcc 9f\n"                                                             \
					"	move.w (%[q]),%%d0\n"                                                 \
					"	cmp.w %[u],%%d0\n"                                                    \
					"	jge 1f\n"                            /* (from here every piece reaches the screen) */ \
					"	moveq #15,%%d2\n"                                                     \
					"	and.b 6(%[q]),%%d2\n"                                                 \
					"	lsl.w #4,%%d2\n"                                                      \
					"	add.w %%d0,%%d2\n"                                                    \
					"	cmp.w %[u],%%d2\n"                                                    \
					"	jlt 6f\n"                            /* (wholly left of the screen: not made) */ \
					FRONT_SPLIT_CORE(NOW, NOM, "0b")                                              \
					"6:	addq.l #8,%[q]\n"                                                     \
					"	jra 0b\n"                                                             \
					"1:	cmp.l %[qe],%[q]\n"                                                   \
					"	jcc 9f\n"                                                             \
					"	move.w (%[q]),%%d0\n"                                                 \
					"	cmp.w %[hi],%%d0\n"                                                   \
					"	jcc 9f\n"                                                             \
					FRONT_SPLIT_CORE(NOW, NOM, "1b")                                              \
                                                             \
					"8:	sub.l %[qe],%[qe]\n"                  /* (the list full: qe 0) */     \
					"9:\n"                                                                        \
					: [q] "+a"(q), [o] "+a"(o), [qe] "+a"(qe)                                     \
					: [end] "a"(end), [bm] "a"(bm), [bw] "a"(bw), [hi] "d"(hw), [dy] "d"(dyw),    \
					  [wrap] "d"(w16), [yw] "d"(yw16), [ox] "d"(ox64), [u] "g"(u16)              \
					: "d0", "d1", "d2", "cc", "memory")
				/* (9 with q at the piece to cut; the wrap entry looked at only when there is one, the other only
				 * above line 224) */
				if (above)
					FRONT_SPLIT_BODY("	cmp.w %[bw],%%d1\n	jge 4f\n", "	cmp.w %[bm],%%d1\n	jge 5f\n");
				else
					FRONT_SPLIT_BODY("	cmp.w %[bw],%%d2\n	jlt 4f\n", "	cmp.w %[bm],%%d2\n	jlt 5f\n");
#undef FRONT_SPLIT_BODY
#undef FRONT_SPLIT_CORE
				if (!qe) { r = 0; goto full; }
				if (!(q < qe && (int)q[0] < hi)) break;
				unsigned attr = q[3];                        /* (a piece to cut: as the C below) */
				int h = (int)(attr >> 8 & 0xf0) + 16;
				int p = ((int)q[1] + dy) & wrap;
				if (y && p + h > wrap + 1) {
					if (o >= end) { r = 0; goto full; }
					o = bg_front_piece(o, ox + (int)q[0], p - wrap - 1, h, q[2], attr, split, r0, r1);
				}
				if (p < 224) {
					if (o >= end) { r = 0; goto full; }
					o = bg_front_piece(o, ox + (int)q[0], p, h, q[2], attr, split, r0, r1);
				}
				q += 4;
			}
			continue;
		}
#endif
		for (; q < qe && (int)q[0] < hi; q += 4) {
			unsigned attr = q[3];
			if (cull && ox + (int)q[0] + (int)(attr >> 4 & 0xf0) + 16 <= 0) continue;   /* (wholly left) */
			int h = (int)(attr >> 8 & 0xf0) + 16;          /* the block's height (px) */
			int p = ((int)q[1] + dy) & wrap;
			/* (the map wraps at 256 px, tall: 512: a block that runs past the map's last row shows at the top too;
			 * at y 0 none does: the blocks lie inside their slot) */
			if (y && p + h > wrap + 1) {
				if (o >= end) { r = 0; goto full; }
				o = bg_front_piece(o, ox + (int)q[0], p - wrap - 1, h, q[2], attr, split, r0, r1);
			}
			if (p < 224) {
				if (o >= end) { r = 0; goto full; }
				o = bg_front_piece(o, ox + (int)q[0], p, h, q[2], attr, split, r0, r1);
			}
		}
	}
full:
	cps2_obj = o;
	return r;
}
#ifdef FRONT_TEST
/* (a test build: the C as it was, the reference) */
/* a front piece (a block of h px) at screen y p; split: only its 16 px tile rows whose middle is in screen lines
 * [r0, r1) (a block cut there: its rows' codes are 16 apart). 0: the list is full. */
static inline __attribute__((always_inline)) int bg_front_piece_ref(int x, int p, int h, unsigned code, unsigned attr,
	int split, int r0, int r1)
{
	if (cps2_obj >= cps2_obj_end) return 0;
	if (!split || (p + 8 >= r0 && p + h - 8 < r1)) { cps2_sprite(x, p, code, (uint16_t)attr, 2); return 1; }
	int t0 = (r0 - p + 7) >> 4, t1 = (r1 - p - 9) >> 4, n = h >> 4;   /* (the rows kept, visually) */
	if (t0 < 0) t0 = 0;
	if (t1 > n - 1) t1 = n - 1;
	if (t0 > t1) return 1;
	int src = attr & 0x40 ? n - 1 - t1 : t0;            /* (y flipped: the block's rows from its bottom) */
	cps2_sprite(x, p + 16 * t0, (uint16_t)(code + 16 * src), (uint16_t)((attr & 0x0fff) | (t1 - t0) << 12), 2);
	return 1;
}
/* one layer's pieces at a scroll (x, y in CPS px; tall: the 32 x 64 map); split: only [r0, r1) (bg_front_piece).
 * Inlined at each call: the calls without a split keep none of its tests. 0: the list is full. */
static inline __attribute__((always_inline)) int bg_front_part_ref(int l, int x, int y, int tall, int split, int r0, int r1,
	int cull)
{
	const struct bg_layer *L = &bga->layer[l];
	int wrap = tall ? 0x1ff : 0xff;
	int j = fdiv16(x, 384);
	for (int s = 0; s < (tall ? 4 : 2); s++, j += tall ? (s & 1) ^ 1 : 1) {
		int v = tall ? s & 1 : 0;                      /* (tall: the top and bottom slots of two repeats) */
		unsigned img = bg_fimg[l * 2 + (tall ? v : (j & 1))];   /* (the state's image, or a patch's: bg_front_pick) */
		unsigned k = L->front_at[img], e = L->front_at[img + 1];
		if (k == e) continue;
		int ox = j * 384 - x;
		/* the pieces are by x: the first that can show (its left edge past -256 on screen), then until past
		 * the screen's right edge */
		int lo = -255 - ox, hi = 384 - ox;
		unsigned a = k, b = e;
		while (a < b) { unsigned m = (a + b) >> 1; if ((int)L->front[m * 4] < lo) a = m + 1; else b = m; }
		for (const uint16_t *q = &L->front[a * 4], *qe = &L->front[e * 4]; q < qe && (int)q[0] < hi; q += 4) {
			unsigned attr = q[3];
			if (cull && ox + (int)q[0] + (int)(attr >> 4 & 0xf0) + 16 <= 0) continue;   /* (the speed passes 4, 6) */
			int h = (int)(attr >> 8 & 0xf0) + 16;          /* the block's height (px) */
			int p = ((int)q[1] + v * 256 - y) & wrap;
			/* (the map wraps at 256 px, tall: 512: a block that runs past the map's last row shows at the top too;
			 * at y 0 none does: the blocks lie inside their slot) */
			if (y && p + h > wrap + 1 && !bg_front_piece_ref(ox + (int)q[0], p - wrap - 1, h, q[2], attr, split, r0, r1))
				return 0;
			if (p < 224 && !bg_front_piece_ref(ox + (int)q[0], p, h, q[2], attr, split, r0, r1)) return 0;
		}
	}
	return 1;
}
#endif
/* one layer's pieces (BG2 below the raster split: those lines' at the band's scroll, its map as 64 x 32: the band's is) */
static inline __attribute__((always_inline)) int bg_front_gen2(int l, int x, int y, int tall, unsigned line, int sx,
	int sy, int cull, struct front_slots *rec)
{
	if (line) {
		if (!bg_front_part(1, x, y, tall, 1, -32768, (int)line, cull, rec, 0)) return 0;
		return bg_front_part(1, sx, sy & 0xff, 0, 1, (int)line, 32767, cull, rec, 1);
	}
	return bg_front_part(l, x, y, tall, 0, 0, 0, cull, rec, 0);
}
/* (made for the list: the pieces wholly left of the screen left out; _k: all of them, for a layer's entries that
 * front_shift moves, whose pieces [a, b) must all be there) */
static int bg_front_gen(int l, int x, int y, int tall, unsigned line, int sx, int sy)
{
#ifdef NO_CULL
	return bg_front_gen2(l, x, y, tall, line, sx, sy, 0, 0);
#else
	return bg_front_gen2(l, x, y, tall, line, sx, sy, 1, 0);
#endif
}
static int bg_front_gen_k(int l, int x, int y, int tall, unsigned line, int sx, int sy)
{
	return bg_front_gen2(l, x, y, tall, line, sx, sy, 0, 0);
}
/* (and the slots kept into rec as made: 64 x 32 only) */
static int bg_front_gen_kr(int l, int x, int y, unsigned line, int sx, int sy, struct front_slots *rec)
{
	return bg_front_gen2(l, x, y, 0, line, sx, sy, 0, rec);
}
#ifdef FRONT_TEST
static int bg_front_gen_ref(int l, int x, int y, int tall, unsigned line, int sx, int sy, int cull)
{
	if (line) {
		if (!bg_front_part_ref(1, x, y, tall, 1, -32768, (int)line, cull)) return 0;
		return bg_front_part_ref(1, sx, sy & 0xff, 0, 1, (int)line, 32767, cull);
	}
	return bg_front_part_ref(l, x, y, tall, 0, 0, 0, cull);
}
/* a test build: the pieces as made now (the 68000 loop, the C one for a split) against the C as it was, every area
 * and state, both layers and layouts, with and without a raster split, random scrolls and room (the list full early
 * too): the entries, their count and the result compared; the checks at $FFF8F4, the misses at $FFF8F6 (the meter's
 * np fields, as MATCH_TEST). The two lists in the front buffers (bg_invalidate drops them after) */
static void front_test(void)
{
	uint32_t x = 88172645u;
	volatile uint16_t *A = FRONT_BUF(0, 0), *B = FRONT_BUF(1, 0);
	for (unsigned a = 1; a <= BG_AREAS; a++) {
		bga = &bg_areas[a - 1];
		for (unsigned k = 0; k < bga->nstates; k++) {
			for (unsigned s = 0; s < 4; s++) bg_fimg[s] = bga->state[k * 4 + s];
			for (unsigned t = 0; t < 32; t++) {
				x ^= x << 13; x ^= x >> 17; x ^= x << 5;
				int l = x & 1, tall = x >> 1 & 1, sx = (int)(x >> 8 & 0x1fff) - 300;
				int sy = (int)(x >> 21 & 0x1ff) & (tall ? 0x1ff : 0xff);
				if (x >> 30 & 1) sy = 0;                   /* (y 0 often: its own loop) */
				unsigned cap = (x >> 4 & 3) ? FRONT_CAP : 1 + (x >> 24 & 63);
				x ^= x << 13; x ^= x >> 17; x ^= x << 5;
				unsigned line = (x & 3) == 0 ? 20 + (x >> 4 & 0x7f) : 0;   /* (a split now and then, layer 1) */
				int bx = (int)(x >> 12 & 0xfff), by = (int)(x >> 24 & 0xff);
				for (int cull = 0; cull < 2; cull++) {      /* (bg_front_gen_k, bg_front_gen) */
					int r[2]; unsigned n[2];
					for (unsigned c = 0; c < 2; c++) {
						cps2_obj = c ? B : A;
						cps2_obj_end = cps2_obj + 4 * cap;
						r[c] = c ? bg_front_gen_ref(line ? 1 : l, sx, sy, tall, line, bx, by, cull)
						         : cull ? bg_front_gen(line ? 1 : l, sx, sy, tall, line, bx, by)
						                : bg_front_gen_k(line ? 1 : l, sx, sy, tall, line, bx, by);
						n[c] = (unsigned)(cps2_obj - (c ? B : A)) >> 2;
					}
					unsigned bad = r[0] != r[1] || n[0] != n[1];
					for (unsigned i = 0; !bad && i < 4 * n[0]; i++) bad = A[i] != B[i];
					if (bad) (*(volatile uint16_t *)0xFFF8F6)++;
					(*(volatile uint16_t *)0xFFF8F4)++;
				}
			}
		}
	}
	bga = &bg_areas[0];
	for (unsigned s = 0; s < 4; s++) bg_fimg[s] = 0;
	bg_invalidate();
}
#endif
static inline void front_copy(volatile uint16_t *d, const volatile uint16_t *s, unsigned n)
{
	if (!n) return;
	unsigned c = n - 1;
	__asm__ volatile("1:	move.l (%0)+,(%1)+\n"
	                 "	move.l (%0)+,(%1)+\n"
	                 "	dbra %2,1b\n" : "+a"(s), "+a"(d), "+d"(c) : : "cc", "memory");
}
/* (the speed pass 4) A layer's pieces when only x moved (each part's: a raster split's two, at x / sx; the 64 x 32
 * layout, the same screen pair): each piece's entries depend on x only through their first word ((x + 64) & $3FF,
 * priority 2), a split's cut on the rows alone, so the kept entries of the last frame's are the new ones with that
 * word moved, and only the pieces that came into the screen's reach (or left it) at each slot's ends are looked at
 * (area $29: ~100-150 entries a frame its camera moves, each ~216 cycles made, ~110 moved; area 9's split ones ~290
 * made, in C). The entries kept per layer in two buffers that take turns (the GFX RAM past the palettes' copy: the
 * work RAM is full), with each part's slots' pieces [a, b) and entry counts (FRONT_SLOT); the key's ok bit 8 the
 * buffer holding the entries now. */
struct front_part { int x, y, split, r0, r1; };
static unsigned front_parts(int x, int y, unsigned line, int sx, int sy, struct front_part *pt)
{
	if (!line) { pt[0].x = x; pt[0].y = y; pt[0].split = 0; pt[0].r0 = pt[0].r1 = 0; return 1; }
	pt[0].x = x; pt[0].y = y; pt[0].split = 1; pt[0].r0 = -32768; pt[0].r1 = (int)line;
	pt[1].x = sx; pt[1].y = sy & 0xff; pt[1].split = 1; pt[1].r0 = (int)line; pt[1].r1 = 32767;
	return 2;
}
/* does a block of h px at screen y p give an entry (bg_front_piece: a split's cut can leave none) */
static inline unsigned front_shows(int p, int h, const struct front_part *pt)
{
	if (!pt->split || (p + 8 >= pt->r0 && p + h - 8 < pt->r1)) return 1;
	int t0 = (pt->r0 - p + 7) >> 4, t1 = (pt->r1 - p - 9) >> 4, n = h >> 4;
	if (t0 < 0) t0 = 0;
	if (t1 > n - 1) t1 = n - 1;
	return t0 <= t1;
}
static unsigned front_count(const uint16_t *f, unsigned a, unsigned b, const struct front_part *pt)
{
	unsigned c = 0;
	int y = pt->y;
	for (const uint16_t *q = &f[a * 4], *qe = &f[b * 4]; q < qe; q += 4) {
		int p = ((int)q[1] - y) & 0xff, h = (int)(q[3] >> 8 & 0xf0) + 16;
		if (y && p + h > 256) c += front_shows(p - 256, h, pt);
		if (p < 224) c += front_shows(p, h, pt);
	}
	return c;
}
#ifdef FRONT_TEST
/* (a test build) a part's slots' pieces and entries counted as bg_front_part makes them (64 x 32) */
static void front_slots_fill(int l, unsigned np, const struct front_part *pt)
{
	const struct bg_layer *L = &bga->layer[l];
	struct front_slots *fs = &FRONT_SLOT[l];
	for (unsigned k = 0; k < np; k++) {
		int x = pt[k].x, j = fdiv16(x, 384);
		for (int s = 0; s < 2; s++, j++) {
			unsigned img = bg_fimg[l * 2 + (j & 1)];
			unsigned i0 = L->front_at[img], e = L->front_at[img + 1];
			int ox = muls16(j, 384) - x;
			unsigned a = front_find(L->front, i0, e, -255 - ox), b = front_find(L->front, a, e, 384 - ox);
			fs->a[k * 2 + s] = (uint16_t)a; fs->b[k * 2 + s] = (uint16_t)b;
			fs->n[k * 2 + s] = (uint16_t)front_count(L->front, a, b, &pt[k]);
		}
	}
}
#endif
/* a piece's entry (as bg_front_piece) to the list and the buffer; 0: the buffer full */
static inline int front_put(volatile uint16_t **op, volatile uint16_t **dp, const volatile uint16_t *de, int x, int p,
	int h, unsigned code, unsigned attr, const struct front_part *pt)
{
	if (pt->split && !(p + 8 >= pt->r0 && p + h - 8 < pt->r1)) {
		int t0 = (pt->r0 - p + 7) >> 4, t1 = (pt->r1 - p - 9) >> 4, n = h >> 4;
		if (t0 < 0) t0 = 0;
		if (t1 > n - 1) t1 = n - 1;
		if (t0 > t1) return 1;
		int src = attr & 0x40 ? n - 1 - t1 : t0;
		p += 16 * t0;
		code += 16 * (unsigned)src;
		attr = (attr & 0x0fff) | (unsigned)(t1 - t0) << 12;
	}
	volatile uint16_t *o = *op, *d = *dp;
	if (d >= de) return 0;
	d[0] = o[0] = (uint16_t)(((x + 64) & 0x3ff) | 2 << 13);
	d[1] = o[1] = (uint16_t)(((p + 16) & 0x3ff) | (((uint16_t)(code >> 16) & 3) << 13));
	d[2] = o[2] = (uint16_t)code;
	d[3] = o[3] = (uint16_t)attr;
	*op = o + 4; *dp = d + 4;
	return 1;
}
static int front_emit(const uint16_t *f, unsigned a, unsigned b, int ox, const struct front_part *pt,
	volatile uint16_t **op, volatile uint16_t **dp, const volatile uint16_t *de)
{
	int y = pt->y;
	for (const uint16_t *q = &f[a * 4], *qe = &f[b * 4]; q < qe; q += 4) {
		unsigned attr = q[3];
		int p = ((int)q[1] - y) & 0xff, h = (int)(attr >> 8 & 0xf0) + 16;
		if (y && p + h > 256 && !front_put(op, dp, de, ox + (int)q[0], p - 256, h, q[2], attr, pt)) return 0;
		if (p < 224 && !front_put(op, dp, de, ox + (int)q[0], p, h, q[2], attr, pt)) return 0;
	}
	return 1;
}
/* n kept entries from s, their x moved by -dx, to the list and the buffer */
static inline void front_move(const volatile uint16_t *s, unsigned n, int dx, volatile uint16_t **op, volatile uint16_t **dp)
{
	if (!n) return;
	volatile uint16_t *o = *op, *d = *dp;
	unsigned c = n - 1;
	__asm__ volatile(
		"1:	move.w (%[s])+,%%d0\n"
		"	sub.w %[dx],%%d0\n"
		"	and.w %[m],%%d0\n"
		"	or.w %[pr],%%d0\n"
		"	move.w %%d0,(%[o])+\n"
		"	move.w %%d0,(%[d])+\n"
		"	move.w (%[s])+,%%d0\n"
		"	move.w %%d0,(%[o])+\n"
		"	move.w %%d0,(%[d])+\n"
		"	move.l (%[s])+,%%d0\n"
		"	move.l %%d0,(%[o])+\n"
		"	move.l %%d0,(%[d])+\n"
		"	dbra %[n],1b\n"
		: [s] "+a"(s), [o] "+a"(o), [d] "+a"(d), [n] "+d"(c)
		: [dx] "d"((int16_t)dx), [m] "d"(0x3ff), [pr] "d"(0x4000)
		: "d0", "cc", "memory");
	*op = o; *dp = d;
}
/* the layer's entries for the parts at pt from those kept for the parts' x at x0 (FRONT_SLOT, the buffer now): to the
 * list at *op and the other buffer, the slots made anew; 0 (nothing kept: the list's words past *op are written over
 * by the caller) when a part's two x are not in the same screen pair or the buffer would be full */
static int front_shift(int l, unsigned np, const struct front_part *pt, const int *x0, volatile uint16_t **op)
{
	const struct bg_layer *L = &bga->layer[l];
	const uint16_t *f = L->front;
	struct front_key *k = &FRONT_KEY[l];
	struct front_slots *fs = &FRONT_SLOT[l], nf;
	unsigned cur = k->ok >> 8 & 1;
	const volatile uint16_t *src = FRONT_BUF(l, cur);
	volatile uint16_t *d0 = FRONT_BUF(l, cur ^ 1), *d = d0, *const de = d0 + 4 * FRONT_CAP, *o = *op;
	for (unsigned pk = 0; pk < np; pk++) {
		int x1 = pt[pk].x, j = fdiv16(x1, 384), dx = x1 - x0[pk];
		if (j != fdiv16(x0[pk], 384) || dx > 255 || dx < -255) return 0;
		for (int s = 0; s < 2; s++, j++) {
			unsigned si = pk * 2 + (unsigned)s;
			unsigned img = bg_fimg[l * 2 + (j & 1)];
			unsigned e = L->front_at[img + 1], i0 = L->front_at[img];
			unsigned a = fs->a[si], b = fs->b[si], n = fs->n[si];
			int ox = muls16(j, 384) - x1, lo = -255 - ox, hi = 384 - ox;
			unsigned a1 = a, b1 = b;
			while (a1 < e && (int)f[a1 * 4] < lo) a1++;      /* (the slot's ends stepped: dx is a few px) */
			while (a1 > i0 && (int)f[a1 * 4 - 4] >= lo) a1--;
			if (b1 < a1) b1 = a1;
			while (b1 < e && (int)f[b1 * 4] < hi) b1++;
			while (b1 > a1 && (int)f[b1 * 4 - 4] >= hi) b1--;
			unsigned m0 = a1 > a ? a1 : a, m1 = b1 < b ? b1 : b;   /* the pieces kept: [m0, m1) */
			nf.a[si] = (uint16_t)a1; nf.b[si] = (uint16_t)b1;
			volatile uint16_t *s0 = d;
			if (m0 >= m1) {                                /* (none kept) */
				if (!front_emit(f, a1, b1, ox, &pt[pk], &o, &d, de)) return 0;
			} else {
				unsigned skip = m0 > a ? front_count(f, a, m0, &pt[pk]) : 0;
				unsigned tail = m1 < b ? front_count(f, m1, b, &pt[pk]) : 0;
				if (a1 < a && !front_emit(f, a1, a, ox, &pt[pk], &o, &d, de)) return 0;
				unsigned kept = n - skip - tail;
				if (d + 4 * kept > de) return 0;
				front_move(src + 4 * skip, kept, dx, &o, &d);
				if (b1 > b && !front_emit(f, b, b1, ox, &pt[pk], &o, &d, de)) return 0;
			}
			src += 4 * n;
			nf.n[si] = (uint16_t)((d - s0) >> 2);
		}
	}
	*fs = nf;
	k->ok = (uint16_t)((cur ^ 1) << 8 | 0x200 | 1);
	k->n = (uint16_t)((d - d0) >> 2);
	*op = o;
	return 1;
}
/* (bg_front_layer's own: out of line, so a layer whose entries are copied saves no more registers than before) */
static __attribute__((noinline)) int front_moved(int l, int x, int y, unsigned line, int sx, int sy, volatile uint16_t **op)
{
	const struct front_key *k = &FRONT_KEY[l];
	struct front_part pt[2];
	int x0[2] = { (int16_t)(k->xy >> 16), (int16_t)(k->s >> 16) };
	unsigned np = front_parts(x, y, line, sx, sy, pt);
	return front_shift(l, np, pt, x0, op);
}
static __attribute__((noinline, unused)) int bg_front_layer_k(int l)
{
	int tall = bg_tall[l];
	int x = (int)r16(l ? 0x1e28 : 0x1e24) / 16 * 3 / 2, y = (int)r16(l ? 0x1e2a : 0x1e26) / 16 & (tall ? 0x1ff : 0xff);
	int sx = 0, sy = 0;
	unsigned line = l && !r8(0x0463) ? split_scroll((int)r16(0x1e24) / 16 * 3 / 2,
		(int)r16(0x1e26) / 16 & (bg_tall[0] ? 0x1ff : 0xff), y, &sx, &sy) : 0;
	if (!line) sx = sy = 0;
	unsigned img0 = bg_fimg[l * 2], img1 = bg_fimg[l * 2 + 1];   /* (the state's images, or a patch's: bg_front_pick) */
	struct front_key *k = &FRONT_KEY[l];
	volatile uint16_t *o = cps2_obj, *end = cps2_obj_end;
	unsigned room = (unsigned)(end - o) >> 2;
	uint32_t kxy = (uint32_t)(uint16_t)x << 16 | (uint16_t)y, ks = (uint32_t)(uint16_t)sx << 16 | (uint16_t)sy,
		ki = (uint32_t)img0 << 16 | img1, kl = (uint32_t)line << 16 | (unsigned)tall;
	unsigned ok = k->ok & 0xff;
	/* (the speed pass 4) A layer of many pieces (64 x 32, no split: two images of 24 or more, area $29: 12-59 an image) is made whole and
	 * kept at once, and moved when only its x moved (front_shift); the others are made without the pieces wholly left
	 * of the screen (a quarter of them) and kept from their second frame, as before: moving a few costs more than
	 * making them (areas 1-3; area 9's split) */
	if (ok == 1 && k->xy == kxy && k->s == ks && k->img == ki && k->lt == kl) {   /* the same inputs: the same entries */
		volatile uint16_t *buf = FRONT_BUF(l, k->ok >> 8 & 1);
		unsigned n = k->n;
		int r = 1;
		if (n > room) { n = room; r = 0; }             /* (as the making would stop: the list full) */
		front_copy(o, buf, n);
		cps2_obj = o + 4 * n;
		return r;
	}
#ifdef NO_FSHIFT
	const unsigned mv = 0;
#else
	const uint16_t *fa = bga->layer[l].front_at;
	unsigned mv = !tall && !line && fa[img0 + 1] - fa[img0] + fa[img1 + 1] - fa[img1] >= FRONT_SHIFT_PIECES;
#endif
	if (k->xy != kxy || k->s != ks || k->img != ki || k->lt != kl) {
		if (mv && ok == 1 && (k->ok & 0x200) && (uint16_t)k->xy == (uint16_t)y && k->s == ks && k->img == ki
			&& k->lt == kl && room >= FRONT_CAP && front_moved(l, x, y, line, sx, sy, &o)) {
			k->xy = kxy;
			cps2_obj = o;
			return 1;
		}
		k->xy = kxy; k->s = ks; k->img = ki; k->lt = kl;
		k->ok &= 0x100;
		if (mv && ok != 2 && room >= FRONT_CAP) goto fill;   /* (not when they were too many to keep) */
		return mv ? bg_front_gen_k(l, x, y, tall, line, sx, sy) : bg_front_gen(l, x, y, tall, line, sx, sy);
	}
	if (ok == 2)                                       /* (too many to keep: made, until they change) */
		return mv ? bg_front_gen_k(l, x, y, tall, line, sx, sy) : bg_front_gen(l, x, y, tall, line, sx, sy);
	volatile uint16_t *buf;
fill:
	buf = FRONT_BUF(l, k->ok >> 8 & 1);
	unsigned cap = room < FRONT_CAP ? room : FRONT_CAP;
	cps2_obj = buf;
	cps2_obj_end = cps2_obj + 4 * cap;
	int r = mv ? bg_front_gen_kr(l, x, y, line, sx, sy, &FRONT_SLOT[l]) : bg_front_gen(l, x, y, tall, line, sx, sy);
	unsigned n = (unsigned)(cps2_obj - buf) >> 2;
	cps2_obj_end = end;
	if (!r && cap < room) {                            /* (more than the room kept: made straight into the list, and
		                                                * so while these inputs hold) */
		k->ok = 2;
		cps2_obj = o;
		return mv ? bg_front_gen_k(l, x, y, tall, line, sx, sy) : bg_front_gen(l, x, y, tall, line, sx, sy);
	}
	front_copy(o, buf, n);
	cps2_obj = o + 4 * n;
	k->n = (uint16_t)n;
	k->ok = (uint16_t)((k->ok & 0x100) | (mv ? 0x200u : 0) | (unsigned)r);   /* (bit 9: made whole, for front_shift;
	                                                     * its slots kept as made, bg_front_gen_kr) */
	return r;
}
/* (the speed pass 4) A layer whose two images hold FRONT_SHIFT_PIECES or more: bg_front_layer_k (front_shift); the
 * others as before, with the pieces wholly left of the screen left out (bg_front_gen). The test kept per layer by
 * its images (fb_key; bg_invalidate drops it: an area's start) */
static int bg_front_layer(int l)
{
	int tall = bg_tall[l];
#ifndef NO_FSHIFT
	{
		uint32_t key = (uint32_t)bg_fimg[l * 2] << 16 | bg_fimg[l * 2 + 1];
		if (key != fb_key[l]) {
			const uint16_t *fa = bga->layer[l].front_at;
			unsigned i0 = bg_fimg[l * 2], i1 = bg_fimg[l * 2 + 1];
			fb_key[l] = key;
			fb_big[l] = fa[i0 + 1] - fa[i0] + fa[i1 + 1] - fa[i1] >= FRONT_SHIFT_PIECES;
		}
		if (fb_big[l] && !tall) return bg_front_layer_k(l);
	}
#endif
	int x = (int)r16(l ? 0x1e28 : 0x1e24) / 16 * 3 / 2, y = (int)r16(l ? 0x1e2a : 0x1e26) / 16 & (tall ? 0x1ff : 0xff);
	int sx = 0, sy = 0;
	unsigned line = l && !r8(0x0463) ? split_scroll((int)r16(0x1e24) / 16 * 3 / 2,
		(int)r16(0x1e26) / 16 & (bg_tall[0] ? 0x1ff : 0xff), y, &sx, &sy) : 0;
	if (!line) sx = sy = 0;
	unsigned img0 = bg_fimg[l * 2], img1 = bg_fimg[l * 2 + 1];   /* (the state's images, or a patch's: bg_front_pick) */
	struct front_key *k = &FRONT_KEY[l];
	volatile uint16_t *o = cps2_obj, *end = cps2_obj_end;
	unsigned room = (unsigned)(end - o) >> 2;
	volatile uint16_t *buf = FRONT_BUF(l, 0);
	uint32_t kxy = (uint32_t)(uint16_t)x << 16 | (uint16_t)y, ks = (uint32_t)(uint16_t)sx << 16 | (uint16_t)sy,
		ki = (uint32_t)img0 << 16 | img1, kl = (uint32_t)line << 16 | (unsigned)tall;
	if (k->xy != kxy || k->s != ks || k->img != ki || k->lt != kl) {
		k->xy = kxy; k->s = ks; k->img = ki; k->lt = kl;
		k->ok = 0;
		return bg_front_gen(l, x, y, tall, line, sx, sy);
	}
	if (k->ok == 2) return bg_front_gen(l, x, y, tall, line, sx, sy);   /* (too many to keep: made, until they change) */
	if (k->ok) {                                       /* the same inputs: the same entries */
		unsigned n = k->n;
		int r = 1;
		if (n > room) { n = room; r = 0; }             /* (as the making would stop: the list full) */
		front_copy(o, buf, n);
		cps2_obj = o + 4 * n;
		return r;
	}
	unsigned cap = room < FRONT_CAP ? room : FRONT_CAP;
	cps2_obj = buf;
	cps2_obj_end = cps2_obj + 4 * cap;
	int r = bg_front_gen(l, x, y, tall, line, sx, sy);
	unsigned n = (unsigned)(cps2_obj - buf) >> 2;
	cps2_obj_end = end;
	if (!r && cap < room) {                            /* (more than the room kept: made straight into the list, and
		                                                * so while these inputs hold) */
		k->ok = 2;
		cps2_obj = o;
		return bg_front_gen(l, x, y, tall, line, sx, sy);
	}
	front_copy(o, buf, n);
	cps2_obj = o + 4 * n;
	k->n = (uint16_t)n;
	k->ok = (uint16_t)r;                              /* (buffer 0: bit 8 clear) */
	return r;
}
#ifdef FRONT_TEST
/* (a test build) front_shift against the making: every area and state, both layers (64 x 32; layer 1 with a raster
 * split now and then, its two parts moved apart), random x, y and moves (a few px, now and then across a screen
 * pair: then it declines), three moves in a row (the buffers taking turns): the list's entries and count, the
 * buffer's and the slots against bg_front_gen and front_slots_fill at the new x; the checks and misses with
 * front_test's */
static void front_shift_test(void)
{
	uint32_t x = 2463534242u;
	volatile uint16_t *A = (volatile uint16_t *)0x915400, *B = (volatile uint16_t *)0x915900;
	for (unsigned a = 1; a <= BG_AREAS; a++) {
		bga = &bg_areas[a - 1];
		for (unsigned st = 0; st < bga->nstates; st++) {
			for (unsigned s = 0; s < 4; s++) bg_fimg[s] = bga->state[st * 4 + s];
			for (unsigned t = 0; t < 16; t++) {
				x ^= x << 13; x ^= x >> 17; x ^= x << 5;
				int l = x & 1, y = (x >> 30 & 1) ? 0 : (int)(x >> 21 & 0xff);
				int xs[2] = { (int)(x >> 8 & 0x1fff) % 6000, 0 };
				unsigned line = 0;
				int sy = 0;
				if (l && (x >> 3 & 3) == 0) {              /* (a split: its band's scroll) */
					x ^= x << 13; x ^= x >> 17; x ^= x << 5;
					line = 20 + (x & 0x7f); xs[1] = (int)(x >> 8 & 0x1fff) % 6000; sy = (int)(x >> 24 & 0xff);
				}
				struct front_key *k = &FRONT_KEY[l];
				struct front_part pt[2];
				k->ok = 0;
				volatile uint16_t *buf = FRONT_BUF(l, 0);
				cps2_obj = buf; cps2_obj_end = buf + 4 * FRONT_CAP;
				struct front_slots made;
				if (!bg_front_gen_kr(l, xs[0], y, line, xs[1], sy, &made)) continue;   /* (more than a buffer: never kept) */
				k->n = (uint16_t)((cps2_obj - buf) >> 2); k->ok = 1;
				unsigned np = front_parts(xs[0], y, line, xs[1], sy, pt);
				front_slots_fill(l, np, pt);
				{   /* (the slots kept as made: bg_front_layer_k's) */
					unsigned bad = 0;
					for (unsigned i = 0; i < 2 * np; i++)
						bad |= made.a[i] != FRONT_SLOT[l].a[i] || made.b[i] != FRONT_SLOT[l].b[i] || made.n[i] != FRONT_SLOT[l].n[i];
					if (bad) (*(volatile uint16_t *)0xFFF8F6)++;
					(*(volatile uint16_t *)0xFFF8F4)++;
				}
				for (unsigned step = 0; step < 3; step++) {
					int x1[2];
					for (unsigned c = 0; c < 2; c++) {
						x ^= x << 13; x ^= x >> 17; x ^= x << 5;
						int dx = (int)(x & 31) - 16;
						if ((x >> 5 & 15) == 0) dx *= 9;           /* (now and then a long move) */
						x1[c] = xs[c] + dx;
					}
					if (!line) x1[1] = 0;
					if (x1[0] < 0 || x1[1] < 0) break;
					np = front_parts(x1[0], y, line, x1[1], sy, pt);
					volatile uint16_t *o = A;
					int done = front_shift(l, np, pt, xs, &o);
					cps2_obj = B; cps2_obj_end = B + 4 * FRONT_CAP;
					int r = bg_front_gen_k(l, x1[0], y, 0, line, x1[1], sy);
					unsigned nb = (unsigned)(cps2_obj - B) >> 2;
					if (!done) {
						/* (declined: across a screen pair, a long move, or more than a buffer) */
						unsigned fine = r;
						for (unsigned c = 0; c < np; c++)
							fine &= fdiv16(x1[c], 384) == fdiv16(xs[c], 384) && x1[c] - xs[c] <= 255 && xs[c] - x1[c] <= 255;
						if (fine) (*(volatile uint16_t *)0xFFF8F6)++;
						(*(volatile uint16_t *)0xFFF8F4)++;
						break;
					}
					unsigned na = (unsigned)(o - A) >> 2, bad = !r || na != nb || k->n != nb || (k->ok & 0xff) != 1;
					const volatile uint16_t *nbuf = FRONT_BUF(l, k->ok >> 8 & 1);
					for (unsigned i = 0; !bad && i < 4 * nb; i++) bad = A[i] != B[i] || nbuf[i] != B[i];
					struct front_slots got = FRONT_SLOT[l];
					front_slots_fill(l, np, pt);
					for (unsigned s = 0; s < 2 * np; s++)
						bad |= got.a[s] != FRONT_SLOT[l].a[s] || got.b[s] != FRONT_SLOT[l].b[s] || got.n[s] != FRONT_SLOT[l].n[s];
					if (bad) (*(volatile uint16_t *)0xFFF8F6)++;
					(*(volatile uint16_t *)0xFFF8F4)++;
					xs[0] = x1[0]; xs[1] = x1[1];
				}
			}
		}
	}
	bga = &bg_areas[0];
	for (unsigned s = 0; s < 4; s++) bg_fimg[s] = 0;
	bg_invalidate();
}
#endif
static void bg_front_layers(int top, int bottom)
{
	for (int l = top; l >= bottom; l--)                /* BG2's first: BG1's go over them (later in the list) */
		if (!bg_front_layer(l)) return;
}
/* The SNES shows the play's picture on lines $0415 + 1 to $0416 - 1 only (its IRQ $C0:30DE: forced blank outside;
 * 19-208 once open, from the middle at an area's start: $C0:30A2, curtain_step). Black sprites there (the scenes'
 * bar rows, SC_ROWS: 16 x 16 solid in pen 0), the list's last entries: over the BGs, the objects, the
 * front pieces and the HUD's sprites; scroll1 (the 1:1 texts, the 3-player HUD, the LOAD line) stays over them.
 * Palette 8 (the HUD's first, bg3_palettes): pen 0 black, as its pens 4-14. */
#define BANDS_MAX 56                                  /* (play_bands: 14 x 2 x 2, always) */
/* The bands' black on scroll1 where it can be: rows 0-1 and 26-27 while a band covers the whole row (the solid tile
 * after the shell's font, scroll1 palette 30 pen 0), sprites for the rest. Scroll1 is over every sprite and isn't in
 * the list: no line with more sprites than jtcps2's line has time for (the bands came last in the list: a band cut
 * short where feet and front pieces reach into it) and no swap's mix touches it, and those lines draw no band
 * sprites. Rows 2-25 hold the texts and the 3P HUD, row 26 the LOAD line in a test build: not those. */
#define S1_BAR_PAL 30
static uint8_t glyph_of[128];                         /* (font_init's, below) */
static uint8_t s1_bars;                               /* the rows made black (bit k: S1_BAR_ROWS[k]); text_clear: none */
static const uint8_t s1_bar_rows[4] = { 0, 1, 26, 27 };
/* returns the rows wanted black (the bands' sprites leave those out). A row no longer wanted stays black 3 more play
 * frames: its lines' sprites come with the next list, shown a frame or two after scroll1's write (the swap, a held
 * one); cleared at once, those lines showed neither for that time (the bottom band from line 210 at an area's
 * start: row 26's 6 lines). Black over a picture's first 2 lines for 3 frames instead. */
static uint8_t s1_left[4];
static uint8_t bands_grew;                            /* (play_bands to tail_end: hold this list's swap) */
static uint32_t bands_key[2][2];                      /* per bank: where its bands stand and their heights (0: none) */
static unsigned s1_bars_put(int top, int bottom)
{
	unsigned want = 0, drop = 0;
	for (unsigned k = 0; k < 4; k++) {
		int r = s1_bar_rows[k];
#if LOAD_METER
		if (r == 26) continue;
#endif
		if (r * 8 + 8 <= top || (r * 8 >= bottom && r * 8 + 8 <= 224)) { want |= 1u << k; s1_left[k] = 3; }
		else if (s1_bars >> k & 1 && !(s1_left[k] && --s1_left[k])) drop |= 1u << k;
	}
	unsigned add = want & ~s1_bars;
	if (add) {
		static const uint16_t black = 0xF000;
		cps2_palette(1, S1_BAR_PAL * 16, &black, 1);
	}
	for (unsigned k = 0; k < 4; k++) {
		if (!((add | drop) >> k & 1)) continue;
		uint16_t code = add >> k & 1 ? (uint16_t)(S1_SFONT + 256) : (uint16_t)(S1_BASE + glyph_of[' ']);
		uint16_t attr = add >> k & 1 ? S1_BAR_PAL : 0;
		for (int col = 0; col < 48; col++) cps2_tile(CPS2_SCROLL1, cps2_s1_off(col, s1_bar_rows[k]), code, attr);
	}
	s1_bars = (uint8_t)((s1_bars | add) & ~drop);
	return want;
}
static void play_bands(void)
{
	int top = r8(0x0415) + 1, bottom = r8(0x0416);
	if (top < 0) top = 0;
	if (bottom > 224) bottom = 224;
	unsigned want = s1_bars_put(top, bottom);
	/* a band taller than the last list's: its new lines' pieces would be lost in a mix with that list (each piece
	 * from the old list or the new): the swap held (tail_end) */
	static int last_top, last_bottom = 224;
	if (top > last_top || bottom < last_bottom) bands_grew = 1;
	last_top = top; last_bottom = bottom;
	/* the sprites only for the bands' lines scroll1 doesn't cover, in fixed places: per 16 lines of the screen (j),
	 * the top band's part there then the bottom band's, each a left and a right block of the solid rows' tiles
	 * (SC_ROWS: k rows solid from the top), out of sight (y 512) when none. A swap's mix (cps2_sprites_end) then
	 * takes each piece from the old list or the new, both of the same 16 lines: a band's edge a frame late at
	 * worst, none of it lost (the pieces packed one after another moved when a band's height changed: a mix lost
	 * one); and the tail as long every frame (no swap held for a curtain) */
	/* (the speed: this bank's bands as it has them, at the same place with the same heights: left, ~5,000 cycles a
	 * frame made) */
	unsigned bk = (unsigned)cps2_sprites_bank() & 1;
	uint32_t key0 = (uint32_t)(uintptr_t)cps2_obj, key1 = (uint32_t)top << 16 | (uint32_t)bottom << 4 | want;
	if (bands_key[bk][0] == key0 && bands_key[bk][1] == key1) { cps2_obj += 4 * BANDS_MAX; return; }
	bands_key[bk][0] = key0; bands_key[bk][1] = key1;
	uint32_t cov = 0;                                  /* (bit r: scroll1's row r black) */
	for (unsigned k = 0; k < 4; k++) if (want >> k & 1) cov |= 1u << s1_bar_rows[k];
	volatile uint32_t *o = (volatile uint32_t *)cps2_obj;
	for (int j = 0; j < 14; j++) {
		int y0 = 16 * j, y1 = y0 + 16;
		for (int part = 0; part < 2; part++) {
			int a = part ? (bottom > y0 ? bottom : y0) : y0, e = part ? y1 : (top < y1 ? top : y1);
			while (a < e && (cov >> (a >> 3) & 1)) a++;
			while (e > a && (cov >> ((e - 1) >> 3) & 1)) e--;
			if (a < e) {
				uint32_t cd = (uint32_t)SC_ROWS + 16 * (unsigned)(e - a - 1);
				uint32_t xy = (uint32_t)(64 | 2 << 13) << 16 | (uint32_t)((a + 16) & 0x3ff) | (cd >> 16 & 3) << 13;
				uint32_t code = cd << 16;
				o[0] = xy; o[1] = code | (8 | 15 << 8);
				o[2] = xy + (256u << 16); o[3] = code | (8 | 7 << 8);
			} else { o[0] = 0x200; o[1] = 0; o[2] = 0x200; o[3] = 0; }
			o += 4;
		}
	}
	cps2_obj = (volatile uint16_t *)o;
}
static const uint8_t bg_cols[2] = { 24, 12 }, bg_rows[2] = { 16, 8 };
static const uint16_t bg_isize[2] = { 24 * 16 * 2, 12 * 8 * 2 };   /* (an image's words: no multiply when l varies) */
/* a 16 x 16 product by MULU.W (GCC called the library's 32-bit multiply here once bg_column was inlined into the
 * patches' redraw) */
static inline uint32_t mulu16(unsigned a, unsigned b)
{
#if defined(__m68k__)
	uint32_t r = (uint16_t)a;
	__asm__("mulu.w %1,%0" : "+d"(r) : "d"((uint16_t)b) : "cc");
	return r;
#else
	return (uint32_t)(uint16_t)a * (uint16_t)b;
#endif
}
/* world column c of layer l (screen j, its column local) into the tilemap; band 1: scroll3's rows 32 on */
static inline __attribute__((always_inline)) void bg_column(int l, int c, int j, unsigned local, int band, unsigned r0,
	unsigned r1, unsigned tslots)   /* (rows r0-r1 only; tall: only the slots in tslots) */
{
	const struct bg_layer *L = &bga->layer[l];
	unsigned nr = bg_rows[l];
	unsigned size = bg_isize[l];
	typedef uint32_t __attribute__((may_alias)) u32a;
	/* (16-bit products: MULU, not the library's 32-bit multiply) */
	unsigned img = bga->state[bg_state * 4 + l * 2 + (j & 1)];
	const u32a *e = (const u32a *)(L->img + mulu16(img, size) + mulu16(local, nr * 2));
	/* rows within one screen: the tilemap's (code, attr) pairs for a column are contiguous */
	volatile u32a *m = (volatile u32a *)(l ? CPS2_SCROLL3 + (unsigned)((c & 63) << 3) * 4
		: CPS2_SCROLL2 + (unsigned)((c & 63) << 4) * 4) + (band ? 0x800 : 0);   /* (rows 32-39) */
	/* twice: the SNES map wraps at 256 px; the CPS tilemap's next rows are a block further on (MAME
	 * tilemap_scan: scroll2 + (row & $30) << 6, scroll3 + (row & $38) << 6) */
	unsigned dup = l ? 0x200 : 0x400;
	unsigned on = bg_patch_on[0] | bg_patch_on[1];
	if (bg_tall[l] && !band) {                         /* (tall: the top slot, the bottom slot, then both again) */
		const u32a *e1 = (const u32a *)(L->img + mulu16(bga->state[bg_state * 4 + l * 2 + 1], size)
			+ mulu16(local, nr * 2));
		e = (const u32a *)(L->img + mulu16(bga->state[bg_state * 4 + l * 2], size) + mulu16(local, nr * 2));
		if (tslots & 1)
			for (unsigned r = r0; r <= r1; r++) m[r] = m[r + 2 * dup] = e[r];
		if (tslots & 2)
			for (unsigned r = r0; r <= r1; r++) m[r + dup] = m[r + 3 * dup] = e1[r];
		if (on) {
			if (tslots & 1) bg_patch_column(l, 0, bga->state[bg_state * 4 + l * 2], local, (volatile uint32_t *)m, 2 * dup, 0);
			if (tslots & 2)
				bg_patch_column(l, 1, bga->state[bg_state * 4 + l * 2 + 1], local, (volatile uint32_t *)m, 2 * dup, dup);
		}
	} else {
		if (r0 == 0 && r1 == nr - 1) {
			/* (the speed pass 4: a whole column by MOVEM, 8 cells a load and two stores: an area's first frame fills
			 * the window's ~27 + 15 columns, ~180 per mille cell by cell) */
			const u32a *s = e;
			volatile u32a *w = m;
			if (!l)
				__asm__ volatile(
					"	movem.l (%[s])+,%%d0-%%d7\n"
					"	movem.l %%d0-%%d7,(%[w])\n"
					"	movem.l %%d0-%%d7,4096(%[w])\n"
					"	movem.l (%[s])+,%%d0-%%d7\n"
					"	movem.l %%d0-%%d7,32(%[w])\n"
					"	movem.l %%d0-%%d7,4128(%[w])\n"
					: [s] "+a"(s) : [w] "a"(w) : "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "memory");
			else
				__asm__ volatile(
					"	movem.l (%[s])+,%%d0-%%d7\n"
					"	movem.l %%d0-%%d7,(%[w])\n"
					"	movem.l %%d0-%%d7,2048(%[w])\n"
					: [s] "+a"(s) : [w] "a"(w) : "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "memory");
		} else
			for (unsigned r = r0; r <= r1; r++) m[r] = m[r + dup] = e[r];
		if (on) bg_patch_column(l, j & 1, img, local, (volatile uint32_t *)m, dup, 0);   /* (the band's too: area $2A's
		                                                                        * exhaust on the runway below the split) */
	}
}
/* a step of the state (bg_state_to): the window's columns of the slots it changed drawn again (those of the window
 * [first, last] the tilemap holds already; the others are drawn as they come in), a slot without patches either side
 * only where its old image's column differs from the new one's */
static __attribute__((noinline)) void bg_redraw_dirty(int l, int first, int last)
{
	unsigned d = BG_DIRTY[l], cmp = BG_DCMP >> (2 * l) & 3, nc = bg_cols[l], nr = bg_rows[l], size = bg_isize[l];
	BG_DIRTY[l] = 0;
	const struct bg_layer *L = &bga->layer[l];
	if (bg_lo[l] > first) first = bg_lo[l];
	if (bg_hi[l] < last) last = bg_hi[l];
	if (first > last) return;
	int j = fdiv16(first, (int)nc);
	unsigned local = (unsigned)(first - muls16(j, (int)nc));
	for (int c = first; c <= last; c++) {
		unsigned ts = bg_tall[l] ? d : d & (1u << (j & 1));   /* (tall: both slots in every column) */
		for (unsigned s = 0; s < 2; s++) {
			if (!(ts >> s & 1) || !(cmp >> s & 1)) continue;
			typedef uint32_t __attribute__((may_alias)) u32a;
			const u32a *a = (const u32a *)(L->img + mulu16(BG_OLDIMG[l * 2 + s], size) + mulu16(local, nr * 2));
			const u32a *b = (const u32a *)(L->img + mulu16(bga->state[bg_state * 4 + l * 2 + s], size) + mulu16(local, nr * 2));
			unsigned r = 0;
			while (r < nr && a[r] == b[r]) r++;
			if (r == nr) ts &= ~(1u << s);              /* (the same column: left as it is) */
		}
		if (ts) bg_column(l, c, j, local, 0, 0, nr - 1, ts);
		if (++local == nc) { local = 0; j++; }
	}
}
static __attribute__((noinline)) void bg_layer_fill(int l, int first, int last, int band);
static inline __attribute__((always_inline)) void bg_layer_band(int l, int x, int band)
{   /* x: the layer's scroll in CPS px; band 1: scroll3's rows 32 on (the window's test inline, the columns a call) */
	static const uint8_t unit[2] = { 16, 32 };
	int w = l + band;                                  /* (the window kept: 0 scroll2, 1 scroll3, 2 its band) */
	int first = fdiv16(x, unit[l]) - 1;
	int last = first + (l ? 14 : 26);
	if (!band && BG_DIRTY[l]) bg_redraw_dirty(l, first, last);   /* (a step of the state: its slot's columns again) */
	if (first >= bg_lo[w] && last <= bg_hi[w]) return;
	bg_layer_fill(l, first, last, band);
}
static void bg_layer_fill(int l, int first, int last, int band)
{
	int w = l + band;
	unsigned nc = bg_cols[l];
	/* the screen j and the column in it for c = first, then stepped (no division per column) */
	int j = fdiv16(first, (int)nc);
	unsigned local = (unsigned)(first - muls16(j, (int)nc));
	for (int c = first; c <= last; c++) {
		if (!(c >= bg_lo[w] && c <= bg_hi[w])) bg_column(l, c, j, local, band, 0, bg_rows[l] - 1, 3);
		if (++local == nc) { local = 0; j++; }
	}
	bg_lo[w] = first;
	bg_hi[w] = last;
}
/* a patch taken: only the columns of layer l its group covers (in each slot of slots: first << 8 | last), where the
 * tilemap holds them (a full redraw a frame cost too much with a frame every 3 frames) */
static void bg_patch_cols(unsigned how, unsigned cols0, unsigned cols1, unsigned anim)
{
	int l = how >> 2 & 1;
	unsigned slots = how & 3, r0 = how >> 8 & 15, r1 = how >> 12;   /* (only the group's rows) */
	int nc = bg_cols[l];
	for (int band = 0; band <= l; band++) {            /* (scroll3: its band below a raster split too) */
		int first = bg_lo[l + band], last = bg_hi[l + band];
		if (first > last) continue;                    /* (all drawn again anyway) */
		int tall = bg_tall[l] && !band;
		for (int j = fdiv16(first, nc), j1 = fdiv16(last, nc); j <= j1; j++) {   /* (the screens in the window) */
			unsigned s = tall ? slots : 1u << (j & 1) & slots;
			for (unsigned k = 0; k < 2; k++) {
				if (!(s >> k & 1)) continue;
				/* an animation's frame (its cells hold the group's footprint, the scenery's under it too: no other
				 * record has cells there): the base's rows and that record alone, not every record on */
				if (anim) {                               /* (tall: the other slot's records as ever) */
					unsigned key = (unsigned)(l << 1) | k, img = bga->state[bg_state * 4 + key];
					const uint16_t *q = bga->patch;
					bg_only = 0;
					for (unsigned n = *q++; n; n--, q += 4)
						if ((q[0] & 3) == key && q[1] == img && q[0] >> 3 == anim - 1) { bg_only = q; break; }
					bg_only_key = (int)key;
				}
				unsigned cc = k ? cols1 : cols0;
				int jc = (int16_t)j * (int16_t)nc;      /* (MULS.W, not the library's 32-bit multiply) */
				for (int c = jc + (int)(cc >> 8), ce = jc + (int)(cc & 0xff); c <= ce; c++)
					if (c >= first && c <= last) bg_column(l, c, j, (unsigned)(c - jc), band, r0, r1, 1u << k);
				bg_only_key = -1;
			}
		}
	}
}
static void bg_layer(int l, int x) { bg_layer_band(l, x, 0); }
static void bg_draw(void)
{
	bg_palettes();
	/* A map size switched (area 5's climb, area $2A): the layers laid out again a frame later, once the scroll made
	 * with the new size is latched. Laid out at once, the cells (written as the picture is drawn) showed a frame
	 * under the old scroll (the scroll registers are latched at the vertical blank): area 5's climb, one frame of the
	 * map's other half (the stairs). The old cells under the new scroll show the same picture: the wide map's rows
	 * are held twice (y and y + 256), and the switch comes where both sizes show the same rows. */
	static uint8_t relayout;
	if (relayout) { relayout = 0; bg_invalidate(); }
	/* (y: the SNES's 32-row map wraps at 256 px; the CPS tilemap holds the rows twice) */
	if (r8(0x1e88)) {                                    /* ($C0:2762: the queued PPU writes; BG1SC / BG2SC sizes) */
		for (unsigned i = 0; i < 8 && r8(0x1e88 + i); i += 2) {
			unsigned reg = r8(0x1e88 + i), t = (r8(0x1e89 + i) & 3) == 2;
			if ((reg == 7 || reg == 8) && bg_tall[reg - 7] != t) { bg_tall[reg - 7] = (uint8_t)t; relayout = 1; }
		}
		w8(0x1e88, 0);
	}
	int x = (int)r16(0x1e24) / 16 * 3 / 2, y = (int)r16(0x1e26) / 16 & (bg_tall[0] ? 0x1ff : 0xff);
	bg_layer(0, x);
	cps2_scroll(2, x, y);
	int x3 = (int)r16(0x1e28) / 16 * 3 / 2, y3 = (int)r16(0x1e2a) / 16 & (bg_tall[1] ? 0x1ff : 0xff);
	unsigned sw = strip_cur ^ 1;                         /* the strip effect ($0463, area $0A): BG2's x a line */
	struct strip *st = &strip[sw];
	st->n = 0;
	if (r8(0x0463)) {
		/* the buffer $2266 filled this frame: $0464 + $0465 lines (at least 1 each); below them the SNES's HDMA
		 * reads the zeros of the load's clear (BG2 at x 0, under the deck: those lines keep the last x here) */
		unsigned buf = r8(0x0467) ? 0x1600 : 0x1400;
		unsigned ne = (r8(0x0464) ? r8(0x0464) : 1) + (r8(0x0465) ? r8(0x0465) : 1);
		if (ne > 224) ne = 224;
		unsigned raw = r16e(buf);
		x3 = (int)raw * 3 / 2;
		int at = -1;
		uint16_t *w = st->w;
		/* (the strip's first $0464 lines all hold the first line's x (stage.c hdma_strip fills them so): the
		 * changes are looked for from there; the words compared as they are, since x * 3 / 2 is one to one) */
		const uint16_t *src = (const uint16_t *)&ram[buf];
		unsigned n0 = r8(0x0464) > 1 ? r8(0x0464) : 1;
		for (unsigned n = n0; n < ne && st->n < STRIP_MAX; n++) {
			if (src[n] == raw) continue;
			raw = src[n];
			int v = (int)raw * 3 / 2;
			int line = (int)n - 1;                         /* (the interrupt at line n - 1: drawn from n) */
			if (at < 0) st->first = line;
			else w[-1] = cps2_raster_chain(line, line - at);
			*w++ = (uint16_t)(v - 64);
			*w++ = cps2_raster_chain(-1, 0);
			st->n++;
			at = line;
		}
	}
	strip_next = (uint8_t)sw;
	bg_layer(1, x3);                                     /* (the window holds the wave: 4 px at most) */
	cps2_scroll(3, x3, y3);
	/* the raster split (split_scroll): scroll3's band of rows 32 on holds the columns there, so the two parts never
	 * share tilemap columns */
	int sx, sy;
	unsigned line = split_scroll(x, y, y3, &sx, &sy);
	if (line) {
		bg_layer_band(1, sx, 1);
		split_x_next = (uint16_t)(sx - 64);
		split_y_next = (uint16_t)((sy & 0xff) + 1024 - 16);   /* (the band: 32 rows of 32 px further down) */
		split_line_next = (int)line;
	} else split_line_next = -1;
	if (st->n) split_line_next = -1;                      /* (no area has both) */
}
/* an area's start (the boot, and after each area change once game_stage_start has run again): its tables by $1F03 */
static void bg3_tiles_reset(void);
void bg_area_start(void)
{
	bg3_tiles_reset();
	unsigned a = r8(0x1f03);
	bga = &bg_areas[a >= 1 && a <= BG_AREAS ? a - 1 : 0];
	bg_state = 0;
	BG_STATE = 0;
	bg_tall[0] = bg_tall[1] = 0;
	bg_pal_seen = 0x100;
	bg_patch_on[0] = bg_patch_on[1] = 0;
	bg_pend[0][0] = bg_pend[1][0] = 0;
	bg_pick_pend = 0;
	bg_patch_active();
	bg_invalidate();
	bg_front_pick();
}

/* ---------------------------------------------------------------- the HUD (scroll1) */
static uint8_t glyph_of[128];
static void font_init(void)
{
	static const uint16_t pal[16] = { 0xFFFF };          /* scroll1 palette 0: pen 0 the glyphs (white) */
	cps2_palette(1, 0, pal, 16);
	for (int g = 0; font_chars[g]; g++) glyph_of[(unsigned char)font_chars[g] & 127] = (uint8_t)g;
}
static void text(int col, int row, const char *s)
{
	for (; *s; s++, col++)
		cps2_tile(CPS2_SCROLL1, cps2_s1_off(col, row), (uint16_t)(S1_BASE + glyph_of[(unsigned char)*s & 127]), 0);
}
static void hex_digits(int col, int row, unsigned v, int digits)   /* BCD or hex: a nibble a digit */
{
	char b[9] __attribute__((aligned(2)));
	b[digits] = 0;
	for (int i = digits - 1; i >= 0; i--, v >>= 4) { unsigned d = v & 15; b[i] = d < 10 ? '0' + d : 'A' + d - 10; }
	text(col, row, b);
}
static void dec3(int col, int row, unsigned v)
{
	char b[4] __attribute__((aligned(2))) = { '0', '0', '0', 0 };
	while (v >= 100) { v -= 100; b[0]++; }
	while (v >= 10) { v -= 10; b[1]++; }
	b[2] += v;
	text(col, row, b);
}
static uint16_t hud_last[16];
static int hud_changed(int k, unsigned v) { if (hud_last[k] == v) return 0; hud_last[k] = (uint16_t)v; return 1; }
static __attribute__((unused)) void hud(void)   /* the old text HUD (PROF_BENCH builds) */
{
	for (unsigned k = 0; k < 2; k++) {
		unsigned p = 0x0500 + k * 0x100, row = 2 + k, c = 8 * k;
		if (k && !(r8(p) & 1)) continue;
		if (hud_changed(c + 0, r16(p + 0x1a) ^ (r16(p + 0x18) << 1))) {
			text(2, row, k ? "2P" : "1P");
			hex_digits(5, row, r16(p + 0x1a), 4); hex_digits(9, row, r16(p + 0x18), 4);
		}
		if (hud_changed(c + 1, r16(p + 0x58))) { text(15, row, "HP"); dec3(18, row, r16(p + 0x58)); }
		if (hud_changed(c + 2, r8(p + 0x15))) { text(22, row, "x"); hex_digits(23, row, r8(p + 0x15), 1); }
		if (hud_changed(c + 3, r16(p + 0x16))) { text(26, row, "SP"); dec3(29, row, r16(p + 0x16)); }
	}
	if (hud_changed(15, r8(0x0405))) { text(33, 2, "TIME"); dec3(38, 2, r8(0x0405)); }
}

/* ---------------------------------------------------------------- inputs (SNES pad bits into $1E5A-$1E61) */
/* the input registers (active low), read in one place: a -DBOT build plays from game/cps2/bot.c */
#ifdef BOT
#include "bot.h"
unsigned bot_in1(void) __attribute__((weak));        /* P3 (when bot.c has it) */
static inline unsigned in0_read(void) { return bot_in0(); }
static inline unsigned in1_read(void) { return bot_in1 ? bot_in1() : 0xffff; }
static inline unsigned in2_read(void) { return bot_in2(); }
#else
static inline unsigned in0_read(void) { return CPS2_IN0; }
static inline unsigned in1_read(void) { return CPS2_IN1; }   /* P3 bits 0-7 (P4 8-15) */
static inline unsigned in2_read(void) { return CPS2_IN2; }
#endif
unsigned in_word(int k) { return k == 0 ? in0_read() : k == 1 ? in1_read() : in2_read(); }   /* (arcade.c) */
static uint16_t pad_bits(unsigned in)                    /* CPS-2 active-low byte: R L D U B1 B2 B3 */
{
	unsigned v = ~in & 0xff;
	uint16_t p = 0;
	if (v & 0x01) p |= 0x0100;
	if (v & 0x02) p |= 0x0200;
	if (v & 0x04) p |= 0x0400;
	if (v & 0x08) p |= 0x0800;
	if (v & 0x10) p |= 0x4000;                           /* button 1: attack (Y) */
	if (v & 0x20) p |= 0x8000;                           /* button 2: jump (B) */
	if (v & 0x40) p |= 0x0080;                           /* button 3: special (A) */
	return p;
}


#ifdef PROF_BENCH
/* the cost of each piece: calls in 10 frames from the stage-start state (results at $FFF820: pairs what, calls) */
static volatile unsigned prof_i;
static void prof_task(void) { extern void prof_slice(unsigned); prof_slice(prof_i); }
static uint32_t calls10(void (*fn)(void))
{
	uint32_t start = vbl, n = 0;
	while (vbl == start) ;
	start = vbl;
	while (vbl - start < 10) { fn(); n++; }
	return n;
}
static void p_pal(void) { sprite_palettes(); }
static void p_bg(void) { bg_invalidate(); bg_draw(); }
static void p_hud(void) { for (int k = 0; k < 16; k++) hud_last[k] = 0xffff; hud(); }
static void p_frame(void) { cps2_sprites_begin(); game_frame(0, 0, 0); draw_objects(); cps2_sprites_end(); }
static unsigned prof_o;
static void q_step(void) { obj_step(prof_o); }
static void q_probe(void) { obj_probe(prof_o); }
static void q_bounds(void) { obj_bounds(prof_o); }
static void q_move(void) { w16(0x0010, 0x10); w16(0x0012, 0x08); obj_move_check(prof_o); }
static void q_edge(void) { obj_edge(prof_o); }
static void q_height(void) { obj_height(prof_o); }
static void q_apply(void) { obj_apply_move(prof_o); }
static void q_ground(void) { obj_ground(prof_o); }
static void q_screen(void) { obj_screen_pos(prof_o); }
static void q_map(void) { w16(0x0002, o16(prof_o, 0x34)); w16(0x0004, o16(prof_o, 0x36)); map_at(); }
static void q_body(void) { body_in_way(prof_o); }
static void q_sprite(void) { cps2_sprites_begin(); obj_sprite(prof_o); cps2_sprites_end(); }
static void q_draw(void) { cps2_sprites_begin(); draw_objects(); cps2_sprites_end(); }
static void prof(int warm)
{
	volatile uint32_t *R = (volatile uint32_t *)0xFFF820;
	unsigned k = 0;
	__asm__ volatile("move.w #0x2000, %sr");
	for (int f = 0; f < warm; f++) { uint32_t s = vbl; while (vbl == s) ; cps2_sprites_begin(); game_frame(0, 0, 0); draw_objects(); cps2_sprites_end(); }
	R[k++] = 0xF0; R[k++] = calls10(p_frame);
	R[k++] = 0xF1; R[k++] = calls10(p_pal);
	R[k++] = 0xF2; R[k++] = calls10(p_bg);
	R[k++] = 0xF3; R[k++] = calls10(p_hud);
	for (unsigned i = 0; i < 36; i++) {
		unsigned b = 0x22 + i * 6;
		uint32_t pc = r16(b) | (uint32_t)r8(b + 2) << 16;
		if (!task_of(pc)) continue;
		prof_i = i;
		R[k++] = pc; R[k++] = calls10(prof_task);
	}
	/* the object step's pieces on the first live enemy */
	prof_o = 0;
	for (unsigned b = 0x0700; b <= 0x0a00; b += 0x100) if (r8(b) & 1) { prof_o = b; break; }
	if (prof_o) {
		static void (*const q[])(void) = { q_step, q_probe, q_bounds, q_move, q_edge, q_height, q_apply, q_ground,
			q_screen, q_map, q_body, q_sprite, q_draw };
		for (unsigned i = 0; i < sizeof q / sizeof q[0]; i++) { R[k++] = 0xE0 + i; R[k++] = calls10(q[i]); }
	}
	R[k++] = 0xFFFFFFFF;
	for (;;) watchdog();
}
#endif

/* ---------------------------------------------------------------- FF3's BG3 (the HUD and the texts), widened 3/2
 * The SNES's code writes its BG3 map ($5C00, 32 x 32) through the queues its main loop sends in vblank ($C0:E648
 * $1E4A: width, height, VRAM address, then the tile words; $C0:E720 $1E53: the same without words, zeros; $C0:E6AE
 * $1E50: + a base word, then bytes added to it; a 0 word ends each; one row is 32 words). Here a copy of the map
 * takes them (the queues cleared as the main loop clears them) and is drawn each frame at the SNES's scale on the
 * playfield's 3/2 grid (the ruling for the 2P HUD): column c at x = 12 c, each cell a sprite of the tile
 * widened at build time (game_assets.py, SP_BG3; an 8 px grid can't hold 12 px tiles). Palettes 0-7 from the
 * palette buffer $1800 (the CGRAM copy) as sprite palettes 8-15. The texts (ROUND n, ROUND CLEAR, PRESS START,
 * CONTINUE? n, GAME OVER, the select in the HUD, the bonus stages' tallies) are not widened (the rulings "1:1
 * for all four", "All 1:1"): drawn 1:1 on scroll1 (S1_BG3) where the widened text was centred (bg3_layout_check). */
static uint16_t bg3[1024];                            /* the map shown (2P: BG3's own; 3P: composed, below) */
static uint32_t bg3_rows[32];                         /* bit 31 - c: cell (row, c) has pixels */
#define BG3_SHOWN (28 * 32)                           /* the rows on screen (28-31 never are) */
static uint32_t bg3_ent[BG3_SHOWN][2];                /* each cell's sprite entry, made when the cell changes */
#define BG3_HID 0x200u                                /* (an entry's first long out of sight: x 0, y 512) */
/* The HUD block sits after the objects, at the same place in both object RAM banks (bg3_sprites: tail_at). It is
 * laid out again when a cell gets pixels for the first time since the last layout (bg3_layout; a cell turning blank
 * keeps its place, out of sight); otherwise only the cells changed since that bank last got them are written, in
 * place (a cell's place in the block: bg3_slot). A screen (frame_wait) overwrites both banks: laid out again. */
static unsigned bg3_layout = 1, bg3_bank_layout[2], bg3_bank_len[2];
static uint16_t bg3_slot[BG3_SHOWN];
static uint16_t bg3_dirty[2][64];
static unsigned bg3_ndirty[2];                        /* > 64: lay the bank out again */
/* A scene list's letters copied over BG3's tiles (vram_copy, below): every list copies into tiles $C0-$DF (VRAM
 * $5600-$56FF); each of those tiles keeps the copy it last got (bg3_chrs index + 1, 0: the HUD set's) and its place
 * in it, as VRAM does (a copy over part of an older one leaves the rest of the older one: the bonus stages' tallies
 * mix up to four). Codes: the copy's sprite block (its mirrored block after it) and scroll1 block. */
#define BG3_SC0 0xc0
#define BG3_SCN 32
static uint8_t bg3_sc[BG3_SCN][2];
static void bg3_tiles_reset(void) { for (unsigned k = 0; k < BG3_SCN; k++) bg3_sc[k][0] = 0; }
/* (a tile t of $C0-$DF holds a scene list's copy when bg3_sc[t - $C0][0], its bg3_chrs index + 1, is set: bg3_cell and
 * bg3_s1 look there for those tiles alone) */
/* (the speed pass 7: the entry's first long (x, y) from a table by the cell, its bit by a table, the attribute by the
 * word's top six bits, the scene-tile look only for tiles $C0-$DF: ~920 -> ~300 cycles a cell, the 2P HUD's ~40
 * cells in a frame of hits) */
#define BG3_E0(a) ((uint32_t)((((a) & 31) * 12 + 64) | 7 << 13) << 16 | (((a) >> 5) * 8 + 16))
#define BG3_BIT(n) (0x80000000u >> (n))
#define SP_ATTR(k) (uint16_t)((8 + ((k) & 7)) | ((k) & 0x20 ? 0x40 : 0))
static const uint32_t bg3_e0[BG3_SHOWN] = { PAL_64(BG3_E0, 0), PAL_64(BG3_E0, 64), PAL_64(BG3_E0, 128),
	PAL_64(BG3_E0, 192), PAL_64(BG3_E0, 256), PAL_64(BG3_E0, 320), PAL_64(BG3_E0, 384), PAL_64(BG3_E0, 448),
	PAL_64(BG3_E0, 512), PAL_64(BG3_E0, 576), PAL_64(BG3_E0, 640), PAL_64(BG3_E0, 704), PAL_64(BG3_E0, 768),
	PAL_64(BG3_E0, 832) };
static const uint32_t bg3_bit[32] = { PAL_16(BG3_BIT, 0), PAL_16(BG3_BIT, 16) };
static const uint16_t bg3_sp_attr[64] = { PAL_64(SP_ATTR, 0) };
static void bg3_cell(unsigned a)
{
	if (a >= BG3_SHOWN) return;
	unsigned w = bg3[a], t = w & 0x3ff, r = a >> 5, j = t - BG3_SC0, sc = j < BG3_SCN ? bg3_sc[j][0] : 0;
	uint32_t bit = bg3_bit[a & 31];
	if (t >= 384 || (!sc && (bg3_blank[t >> 3] >> (t & 7) & 1))) {
		/* (a cell turning blank keeps its place in the block, out of sight: the block's length and places stay, as
		 * the swap needs (bg3_sprites); a portrait's blink turns cells blank and back every few frames) */
		if (!(bg3_rows[r] & bit) || bg3_ent[a][0] == BG3_HID) return;
		bg3_ent[a][0] = BG3_HID; bg3_ent[a][1] = 0;
		goto dirty;
	}
	bg3_ent[a][0] = bg3_e0[a] - (w & 0x8000 ? 8 : 0);  /* (y flip: the 8 rows sit at the tile's top) */
	unsigned code;
	if (sc) { const struct bg3_chr *e = &bg3_chrs[sc - 1]; code = e->sp + bg3_sc[j][1] + (w & 0x4000 ? e->n : 0); }
	else code = SP_BG3 + t + (w & 0x4000 ? 384 : 0);
	bg3_ent[a][1] = (uint32_t)code << 16 | bg3_sp_attr[w >> 10 & 63];
	if (!(bg3_rows[r] & bit)) { bg3_rows[r] |= bit; bg3_layout++; return; }
dirty:
	for (unsigned k = 0; k < 2; k++) {
		if (bg3_ndirty[k] < 64) bg3_dirty[k][bg3_ndirty[k]] = (uint16_t)a;
		bg3_ndirty[k]++;
	}
}
/* The maps the game writes: BG3's ($5C00: cells 0-1023) and P3's (arcade: its HUD base lies $400 words past BG3's,
 * cells 1024-2047), and where each source cell shows (bg3_to: 0xFFFF nowhere). Two players: BG3's map as it is.
 * Three (the user's choice: "three blocks, compact 3/2"): each player's block cut down to 10 cells at columns 0 / 11
 * / 22 (name, the score's last 6 digits, portrait, health and enemy bars 8 of 9 cells, lives, the enemy's name's last
 * 8 of 11, the super meter; the enemy's portrait dropped), the clock at the top (rows 1-2), the rest of BG3 (ROUND n,
 * ROUND CLEAR, GO) as it is (ROUND n and ROUND CLEAR 1:1: bg3_layout_check). An absent player's block shows its
 * text instead: CONTINUE? n in one row, the select's name, portrait, PLAYER / SELECT and count, else PRESS / START in
 * two (the SNES's is 11 cells, a block 10). */
#define BG3_NONE 0xffff
static uint16_t bg3_st[2][2048];                  /* (one array: bg3_put_row reads a cell's bg3_to 4,096 bytes past
                                                     * its bg3_src) */
#define bg3_src bg3_st[0]
#define bg3_to bg3_st[1]
static unsigned bg3_mode_key = 0xffff;
/* (the speed pass 3: a scroll1 cell's place and a text cell's index by tables of the cell's low 12 bits, which are all
 * cps2_s1_off and bg3_late_index look at: the 3P HUD writes ~100 cells in a frame of hits) */
#define T_256(f, n) PAL_64(f, n), PAL_64(f, (n) + 64), PAL_64(f, (n) + 128), PAL_64(f, (n) + 192)
#define T_1024(f, n) T_256(f, n), T_256(f, (n) + 256), T_256(f, (n) + 512), T_256(f, (n) + 768)
#define T_4096(f) T_1024(f, 0), T_1024(f, 1024), T_1024(f, 2048), T_1024(f, 3072)
#define S1_ADDR(n) (uint16_t)(4 * ((((n) >> 6) & 0x1f) + (((n) & 0x3f) << 5) + ((((n) >> 6) & 0x20) << 6)))
#define S1_ATTR(k) (uint16_t)((8 + ((k) & 7)) | ((k) & 0x10 ? 0x20 : 0) | ((k) & 0x20 ? 0x40 : 0))
/* (s1: a cell's scroll1 offset in bytes, cps2_s1_off's, two words a cell; attr: a cell's attribute word by its BG3
 * word's top six bits, the speed pass 7; the attributes just before the offsets: one base for both) */
static const struct { uint16_t attr[64], s1[4096]; } bg3_s1tab = { { PAL_64(S1_ATTR, 0) }, { T_4096(S1_ADDR) } };
#define s1_addr bg3_s1tab.s1
#define bg3_s1_attr bg3_s1tab.attr
/* a 3-player HUD cell: scroll1 at CPS pixels (cell = row * 64 + column, 48 columns on screen) */
/* (the speed pass 7: the attribute by a table of the word's top six bits, the code's scene-tile look only for tiles
 * $C0-$DF, the cell's two words as one long: ~430 -> ~200 cycles a cell, ~100 cells in a frame of hits) */
static inline __attribute__((always_inline)) void bg3_s1_put(unsigned cell, unsigned w)
{
	typedef uint32_t __attribute__((may_alias)) u32a;
	uint16_t t = (uint16_t)(w & 0x3ff), j, code;
	if (t >= 384) t = 0;
	j = (uint16_t)(t - BG3_SC0);
	code = (uint16_t)(j < BG3_SCN && bg3_sc[j][0] ? bg3_chrs[bg3_sc[j][0] - 1].s1 + bg3_sc[j][1] : S1_BG3 + t);
	*(volatile u32a *)(CPS2_SCROLL1 + s1_addr[cell & 0xfff]) = (uint32_t)code << 16 | bg3_s1_attr[(uint16_t)w >> 10];
}
static void bg3_s1(unsigned cell, unsigned w) { bg3_s1_put(cell, w); }
#define BG3_S1 0x8000                                  /* a destination on scroll1 (the 3P HUD) */
#define BG3_S1T 0x4000                                 /* + a 1:1 text's cell: written a frame late (below) */
/* A scroll1 write shows in the next frame, a sprite list (the widened HUD) one frame after: the 1:1 texts' writes are
 * kept until the next frame's bg3_sprites, so a box turning from the HUD to its text (or back) changes in one frame
 * (MAME: one frame of both without this). The 3P HUD (all on scroll1) is written at once, as before. */
/* The texts' 114 cells (the two boxes: scroll1 rows 3-5, columns 5-17 and 30-42; ROUND n / CLEAR: rows 12-13 columns
 * 15-32): a mask of those waiting; each one's word is found when it is written (bg3_late_word: the source cell mapped
 * there, else blank). RAM is short: no queue, no copy of the words. */
#define BG3_LATE 114
#define BG3_LATE_NONE 0xff
static uint32_t bg3_late_due[4];
static uint8_t bg3_late_any;                           /* (0: none of bg3_late_due's bits set; 1: some may be) */
static unsigned bg3_box_s1(unsigned j) { return (12u * (j ? 18 : 1) + 38) / 8; }   /* slot j's text, column 1 */
/* the cell's place in the mask, BG3_LATE_NONE: not a text's (rows 3-5 columns 5-17 and 30-42, rows 12-13 columns
 * 15-32; a cell past 4095 is on no such row) */
#define LATE_R(n) ((n) >> 6)
#define LATE_C(n) ((n) & 63)
#define LATE_IX(n) (uint8_t)(LATE_R(n) >= 3 && LATE_R(n) <= 5 ? \
	(LATE_C(n) >= 5 && LATE_C(n) <= 17 ? (LATE_R(n) - 3) * 13 + LATE_C(n) - 5 : \
	 LATE_C(n) >= 30 && LATE_C(n) <= 42 ? 39 + (LATE_R(n) - 3) * 13 + LATE_C(n) - 30 : BG3_LATE_NONE) : \
	(LATE_R(n) == 12 || LATE_R(n) == 13) && LATE_C(n) >= 15 && LATE_C(n) <= 32 ? 78 + (LATE_R(n) - 12) * 18 + LATE_C(n) - 15 : \
	BG3_LATE_NONE)
static const uint8_t bg3_late_tab[4096] = { T_4096(LATE_IX) };
static inline unsigned bg3_late_index(unsigned cell) { return cell < 4096 ? bg3_late_tab[cell] : BG3_LATE_NONE; }
static void bg3_s1_late(unsigned cell)
{
	unsigned i = bg3_late_index(cell);
	bg3_late_due[i >> 5] |= 1u << (i & 31);
	bg3_late_any = 1;
}
static void bg3_show(unsigned d, unsigned w)
{
	if (d & BG3_S1T) { bg3_s1_late(d & 0x3fff); return; }
	if (d & BG3_S1) {                                  /* (the 3P HUD, the scene lists: a late write there dropped) */
		if (bg3_late_any) {                            /* (none waiting: nothing to drop) */
			unsigned i = bg3_late_index(d & 0x7fff);
			if (i != BG3_LATE_NONE) bg3_late_due[i >> 5] &= ~(1u << (i & 31));
		}
		bg3_s1(d & 0x7fff, w);
		return;
	}
	if (bg3[d] != w) { bg3[d] = (uint16_t)w; bg3_cell(d); }
}
static void bg3_put(unsigned a, unsigned w)
{
	a &= 0x7ff;
	if (bg3_src[a] == w) return;
	bg3_src[a] = (uint16_t)w;
	if (bg3_to[a] != BG3_NONE) bg3_show(bg3_to[a], w);
}
static void bg3_map(unsigned s, unsigned d)            /* source cell s shows at d */
{
	bg3_to[s] = (uint16_t)d;
	bg3_show(d, bg3_src[s]);
}
/* The texts 1:1 (the rulings: ROUND n, ROUND CLEAR, PRESS START, CONTINUE? n, then "All 1:1": GAME OVER, the
 * character select and the bonus stages' tallies too; the 2P HUD stays widened, the 3P HUD as it is).
 * The boxes (join.c, the table $C0:6E96): PRESS START, CONTINUE? n and GAME OVER on the block's second row (columns
 * 1-11, the countdown's digit the last); the select: the name (row 0, columns 0-3), the portrait (rows 1-2, columns
 * 0-1), PLAYER / SELECT (rows 1-2, columns 4-9) and its count (row 1, column 11). A block's rows 0-2 (13 cells) go
 * 1:1 while its player is not playing and the box is cleared (the portrait's cell, row 1 column 0, blank: the HUD
 * stays widened until box_clear reaches it), or in the select (+92 = 2: its own portrait there) once 1:1 before it
 * (PRESS START or CONTINUE?: a drop-in from the continue screen over an uncleared HUD stays widened). Its 13 cells
 * 1:1 centred on the widened block (12 cb + 78 for block column cb), snapped to the 8 px grid: scroll1 columns 5-17
 * (slot 0) / 30-42 (slot 1). ROUND n and ROUND n CLEAR (rows 12-13, columns 11-20 / 7-24: both centred on x 192)
 * while the title is up or the clear runs ($0424): column c at scroll1 column c + 8 (SNES x + 64), exact. The scene
 * lists' texts (areas $12 / $23: BONUS STAGE, ..., the tallies' numbers and PTS.; rows 10-16) the same way, the whole
 * tally kept together, while a list runs ($0448) and after it while those rows hold anything (its last numbers);
 * written at once (no late write: those rows are blank when a list starts and ends). The GO arrow stays widened. */
static int bg3_title_on;                               /* round_title: ROUND n is up */
static uint8_t bg3_txt_was, bg3_scene;                 /* the boxes 1:1 at the last look; the scene lists' rows 1:1 */
static void bg3_text_clear(void)                       /* the scroll1 cells the texts may hold (blank unless mapped) */
{
	bg3_late_due[0] = bg3_late_due[1] = bg3_late_due[2] = 0xffffffffu;
	bg3_late_due[3] = (1u << (BG3_LATE - 96)) - 1;
	bg3_late_any = 1;
}
/* a player's whole block as the 2P HUD has it (13 cells, rows 3-6, its super meter on row 25) shown in 2P slot j;
 * txt: its rows 0-2 1:1 */
static const uint8_t bg3_base_col[3] = { 1, 18, 1 };   /* each block's first column (P3: in its own map) */
static unsigned bg3_box_src(unsigned k, unsigned c) { return (k == 2 ? 1024 : 0) + 4 * 32 + bg3_base_col[k] + c; }
static unsigned bg3_box_dest(unsigned j, unsigned r, unsigned c, unsigned txt)   /* block row r column c in slot j */
{
	return txt && r < 3 ? BG3_S1 | BG3_S1T | ((3 + r) * 64 + bg3_box_s1(j) - 1 + c) : (3 + r) * 32 + bg3_base_col[j] + c;
}
static unsigned bg3_mid_dest(unsigned a, unsigned big, unsigned scene)   /* rows 10-16 */
{
	unsigned r = a >> 5, c = a & 31, cell = r * 64 + c + 8;
	if (scene) return BG3_S1 | cell;
	return big && (r == 12 || r == 13) && c >= 7 && c <= 24 ? BG3_S1 | BG3_S1T | cell : a;
}
/* a late cell's word: the source shown there (a box's: any player's block in that slot; ROUND n's: its own), else 0.
 * (the speed pass 7: the cell and its sources by tables of the late index: a box's cell i (column c = i % 39 % 13 of
 * row 3 + i % 39 / 13) its three blocks' cells, ROUND n's one; an area's start flushes all 114) */
#define LATE_CELL(i) (uint16_t)((i) >= 78 ? ((i) - 78 < 18 ? 12 * 64 + 15 + (i) - 78 : 13 * 64 - 3 + (i) - 78) \
	: (3 + (i) % 39 / 13) * 64 + ((i) >= 39 ? 30 : 5) + (i) % 39 % 13)
#define LATE_SB(i) ((3 + (i) % 39 / 13) * 32 + (i) % 39 % 13)
#define LATE_S0(i) (uint16_t)((i) >= 78 ? (LATE_CELL(i) >> 6) * 32 + (LATE_CELL(i) & 63) - 8 : LATE_SB(i) + 1)
#define LATE_S1(i) (uint16_t)((i) >= 78 ? BG3_NONE : LATE_SB(i) + 18)
#define LATE_S2(i) (uint16_t)((i) >= 78 ? BG3_NONE : 1024 + LATE_SB(i) + 1)
static const uint16_t bg3_late_cells[128] = { PAL_64(LATE_CELL, 0), PAL_64(LATE_CELL, 64) };
static const uint16_t bg3_late_src[3][128] = { { PAL_64(LATE_S0, 0), PAL_64(LATE_S0, 64) },
	{ PAL_64(LATE_S1, 0), PAL_64(LATE_S1, 64) }, { PAL_64(LATE_S2, 0), PAL_64(LATE_S2, 64) } };
static unsigned bg3_late_word(unsigned i, unsigned cell)
{
	uint16_t d = (uint16_t)(BG3_S1 | BG3_S1T | cell), s;
	if (bg3_to[s = bg3_late_src[0][i]] == d) return bg3_src[s];
	if ((s = bg3_late_src[1][i]) == BG3_NONE) return 0;
	if (bg3_to[s] == d) return bg3_src[s];
	s = bg3_late_src[2][i];
	return bg3_to[s] == d ? bg3_src[s] : 0;
}
static void bg3_s1_flush(void)
{
	if (!bg3_late_any) return;                         /* (none set: every mask 0) */
	for (unsigned k = 0; k < 4; k++) {                /* (no __builtin_ctz: libgcc's is 68020 code) */
		uint32_t m = bg3_late_due[k];
		bg3_late_due[k] = 0;
		for (unsigned i = k * 32; m; m >>= 1, i++) {
			if (!(m & 0xff)) { m >>= 7; i += 7; continue; }   /* (8 clear at once: 7 + the step) */
			if (m & 1) { unsigned cell = bg3_late_cells[i]; bg3_s1(cell, bg3_late_word(i, cell)); }
		}
	}
	bg3_late_any = 0;
}
static void bg3_remap(unsigned s, unsigned d)          /* source cell s moves to d (its old place blanked) */
{
	unsigned o = bg3_to[s];
	if (o == d) return;
	if (o != BG3_NONE) bg3_show(o, 0);
	bg3_map(s, d);
}
static void bg3_block2(unsigned k, unsigned j, unsigned txt)
{
	unsigned sb = (k == 2 ? 1024 : 0) + 3 * 32 + bg3_base_col[k];
	for (unsigned r = 0; r < 4; r++)
		for (unsigned c = 0; c < 13; c++) bg3_map(sb + r * 32 + c, bg3_box_dest(j, r, c, txt));
	for (unsigned c = 2; c < 7; c++) bg3_map(sb + 22 * 32 + c, 3 * 32 + bg3_base_col[j] + 22 * 32 + c);
}
/* The layout (FF2AE's rule, shell.c shell_hud_layout): the 3-player HUD only when all three players are in (playing,
 * the continue's count, the select); else the 2P HUD, its two places taken by the players in, in order, then by the
 * idle ones' PRESS START. A 2-player cabinet: always the 2P HUD as BG3 has it. The 3-player HUD is FF2AE's (its
 * engine/hud.h "three-player layout": one row of three panels and the clock at CPS pixels, 48 columns, panels at
 * columns 1 / 20 / 34, the clock at 15) in FF3's own tiles: each panel a player's whole 13-cell block (its texts
 * too: PRESS START, CONTINUE, the select fit), and FF3's power bar (the super meter) on row 25 under it. */
static const uint8_t hud3_panel_col[3] = { 1, 20, 34 };
/* (to3: the 3-player HUD next, whose panels and clock bg3_layout_check writes there at once: those cells left to it,
 * the speed pass 4: ~170 of the 240 cells written twice) */
static void bg3_s1_clear(unsigned to3)
{
	for (unsigned r = 3; r <= 6; r++)
		for (unsigned c = 0; c < 48; c++) {
			if (to3 && ((c >= 1 && c <= 13) || (c >= 20 && c <= 32) || (c >= 34 && c <= 46) ||
				((r == 4 || r == 5) && c >= 15 && c <= 18))) continue;   /* (hud3_panel_col's, the clock's) */
			bg3_s1(r * 64 + c, 0);
		}
	for (unsigned c = 0; c < 48; c++) {
		if (to3 && ((c >= 3 && c <= 7) || (c >= 22 && c <= 26) || (c >= 36 && c <= 40))) continue;   /* (power bars) */
		bg3_s1(25 * 64 + c, 0);
	}
}
static int bg3_scene_rows(void)                        /* the scene lists' rows hold anything */
{
	for (unsigned a = 10 * 32; a < 17 * 32; a++) if (bg3_src[a] & 0x3ff) return 1;
	return 0;
}
/* The CPU mark (the ruling of 2026-12-24: "CPU" in a CPU partner's HUD box, so players see which seat a
 * credit can take over): in place of its lives ("x5", block row 3 columns 0-1: a COM continues by itself, its lives
 * mean little) and the enemy name's first cell (column 2: the names are right-aligned in 11 cells and the longest,
 * SANDWICHES, has 10 letters, so that cell is always blank), in palette 1 (the SNES's yellow of a COM's name, hud.c
 * name()). Both HUDs: the three source cells unmapped (bg3_to: the engine's writes to them go nowhere, the 68000 row
 * path included) and the letters shown at their places; mapped back when the mark goes. Shown while the seat is its
 * COM's (CPU_SEATS, not CPU_HUMAN) and no take-over is under way (CPU_TAKE: gone at a human's paid Start, back with
 * the COM after a select broken off); kept over the frames a COM is out of its slot (its drop-in continue). The demo
 * has no COM seats (arcade_players).
 * The COM's drop-in continue (the same ruling): while a COM's slot is out (its last life lost, back through the
 * engine's join: arcade.c drop_frame) its whole block (rows 3-6, the super meter's cells) is held as it was last shown:
 * its source cells unmapped, so nothing the join may draw meanwhile (its CONTINUE? count's first steps, PRESS START,
 * a box cleared through an event) shows, and the block counts as in for the layout, never 1:1; mapped again where
 * the layout has it once the COM is back (a block 1:1 at the time, a take-over's select broken off, is not held). */
static uint8_t bg3_marked, bg3_held;                   /* bit k: block k's mark cells unmapped (bg3_mark_d: where);
                                                         * block k held */
static uint16_t bg3_mark_d[3][3];
static unsigned bg3_cpu_seats(void)                    /* the blocks of the seats their COMs play (no take-over) */
{
#if ARCADE_3P
	unsigned seats = r8(CPU_SEATS);
	return seats ? seats & ~(r8(CPU_HUMAN) | r8(CPU_TAKE)) & (p3_game() ? 6u : 2u) : 0;
#else
	return 0;
#endif
}
static unsigned bg3_cpu_out(unsigned com)              /* those whose COM is out of its slot (its drop-in under way) */
{
	unsigned out = 0;
	if ((com & 2) && !(r8(0x0600) & 1)) out |= 2;
	if ((com & 4) && !(r8(P3) & 1)) out |= 4;
	return out;
}
static void bg3_block3(unsigned k)                    /* a player's whole block in its 3-player panel */
{
	unsigned sb = (k == 2 ? 1024 : 0) + bg3_base_col[k], dc = hud3_panel_col[k];
	for (unsigned r = 3; r <= 6; r++)
		for (unsigned c = 0; c < 13; c++) bg3_map(sb + r * 32 + c, BG3_S1 | (r * 64 + dc + c));
	for (unsigned c = 2; c < 7; c++) bg3_map(sb + 25 * 32 + c, BG3_S1 | (25 * 64 + dc + c));   /* power bar */
}
static void bg3_cpu_mark(unsigned want, unsigned held)
{
	/* the held blocks: unmapped as they go out (bg3_layout_maps never made them 1:1), mapped again as they come back
	 * (where the layout has them: bg3_mode_key's 3P or its 2P places) */
	if (held != bg3_held) {
		for (unsigned k = 1; k < 3; k++) {
			unsigned bit = 1u << k, sb = (k == 2 ? 1024 : 0) + 3 * 32 + bg3_base_col[k];
			if (!((held ^ bg3_held) & bit)) continue;
			if (held & bit) {
				for (unsigned r = 0; r < 4; r++) for (unsigned c = 0; c < 13; c++) bg3_to[sb + r * 32 + c] = BG3_NONE;
				for (unsigned c = 2; c < 7; c++) bg3_to[sb + 22 * 32 + c] = BG3_NONE;
				continue;
			}
			unsigned key = bg3_mode_key & 0xfff, p = key >> (2 * k) & 3;
			if (key == 0x100) bg3_block3(k);
			else if (p != 3) bg3_block2(k, p, 0);
			bg3_marked &= (uint8_t)~bit;               /* (its mark cells mapped again: the mark again below) */
		}
		bg3_held = (uint8_t)held;
	}
	if (want == bg3_marked) return;
	static const uint16_t cpu[3] = { 0x2400 | 'C', 0x2400 | 'P', 0x2400 | 'U' };
	for (unsigned k = 1; k < 3; k++) {
		unsigned bit = 1u << k;
		if (!((want ^ bg3_marked) & bit) || (held & bit)) continue;   /* (a held block: as it was) */
		for (unsigned c = 0; c < 3; c++) {
			unsigned s = (k == 2 ? 1024 : 0) + 6 * 32 + bg3_base_col[k] + c;   /* (block row 3, column c) */
			if (want & bit) {
				unsigned d = bg3_to[s];
				bg3_mark_d[k][c] = (uint16_t)d;
				if (d == BG3_NONE) continue;           /* (the block not shown) */
				bg3_to[s] = BG3_NONE;
				bg3_show(d, cpu[c]);
			} else if (bg3_mark_d[k][c] != BG3_NONE) bg3_map(s, bg3_mark_d[k][c]);
		}
	}
	bg3_marked = (uint8_t)want;
}
static void bg3_layout_maps(unsigned held);
static void bg3_layout_check(void)
{
	unsigned want = bg3_cpu_seats(), held = 0;
	if (want | bg3_held) held = bg3_cpu_out(want) & (bg3_held | ~(unsigned)bg3_txt_was);   /* (a block 1:1: not held) */
	bg3_layout_maps(held);
	if (want | bg3_marked | bg3_held) bg3_cpu_mark(want, held);
}
static void bg3_layout_maps(unsigned held)
{
	static const uint16_t slot[3] = { 0x0500, 0x0600, P3 };
	unsigned np = p3_game() ? 3 : 2, in = held;          /* (a held block: in, as its COM is) */
	for (unsigned k = 0; k < np; k++) {
		unsigned m = r8(slot[k] + 0x92) & 0x0f;
		if ((r8(slot[k]) & 1) || m == 1 || m == 2 || m == 3) in |= 1u << k;   /* playing, count, select */
	}
	unsigned three = np == 3 && in == 7;
	int8_t pos[3] __attribute__((aligned(2))) = { -1, -1, -1 };                     /* 2P: each player's place */
	if (!three) {
		unsigned n = 0;
		for (unsigned k = 0; k < np; k++) if (in >> k & 1) pos[k] = (int8_t)n++;
		for (unsigned k = 0; k < np && n < 2; k++) if (pos[k] < 0) pos[k] = (int8_t)n++;
	}
	unsigned txt = 0, big = bg3_title_on || r8(0x0424);  /* the texts 1:1 (above): each box, ROUND n / CLEAR */
	if (!three)
		for (unsigned k = 0; k < np; k++)
			if (!(held >> k & 1) && !(r8(slot[k]) & 1) && (!(bg3_src[bg3_box_src(k, 0)] & 0x3ff)
				|| ((r8(slot[k] + 0x92) & 0x0f) == 2 && (bg3_txt_was >> k & 1))))
				txt |= 1u << k;
	bg3_txt_was = (uint8_t)txt;
	unsigned scene_was = bg3_scene, scene = r8(0x0448) || (scene_was && bg3_scene_rows());
	bg3_scene = (uint8_t)scene;
	unsigned key = three ? 0x100
		: 0x200 | (unsigned)(pos[0] & 3) | (unsigned)(pos[1] & 3) << 2 | (unsigned)(pos[2] & 3) << 4 | np << 6;
	unsigned tk = scene << 4 | big << 3 | txt;        /* (kept in bits 12-16 of bg3_mode_key) */
	if ((bg3_mode_key & 0xfff) == key) {              /* the same layout: only the texts that changed move */
		unsigned ch = (bg3_mode_key >> 12 ^ tk) & 31;
		if (!ch) return;
		bg3_mode_key = key | tk << 12;
		if (ch & 0x10)
			for (unsigned a = 10 * 32; a < 17 * 32; a++) bg3_remap(a, bg3_mid_dest(a, big, scene));
		else if (ch & 8)
			for (unsigned r = 12; r <= 13; r++)
				for (unsigned c = 7; c <= 24; c++) bg3_remap(r * 32 + c, bg3_mid_dest(r * 32 + c, big, scene));
		for (unsigned k = 0; k < np; k++)
			if ((ch >> k & 1) && pos[k] >= 0)
				for (unsigned r = 0; r < 3; r++)
					for (unsigned c = 0; c < 13; c++)
						bg3_remap(bg3_box_src(k, c) + r * 32 - 32, bg3_box_dest((unsigned)pos[k], r, c, txt >> k & 1));
		return;
	}
	if ((bg3_mode_key & 0xfff) == 0x100 || key == 0x100) bg3_s1_clear(key == 0x100);
	if (scene_was && !scene)                          /* (the scene lists' rows left on scroll1) */
		for (unsigned r = 10; r <= 16; r++) for (unsigned c = 8; c < 40; c++) bg3_s1(r * 64 + c, 0);
	bg3_text_clear();
	bg3_mode_key = key | tk << 12;
	bg3_marked = bg3_held = 0;                        /* (every map made again below: the CPU mark and a held block
	                                                     * after them, bg3_cpu_mark) */
	{   /* (the speed pass 4: by longs, and a cell already 0 not looked at: bg3_show(d, 0) leaves it) */
		typedef uint32_t __attribute__((may_alias)) u32a;
		u32a *t = (u32a *)bg3_to;
		for (unsigned a = 0; a < 1024; a++) t[a] = (uint32_t)BG3_NONE << 16 | BG3_NONE;
		const u32a *w = (const u32a *)bg3;
		for (unsigned d = 0; d < 1024; d += 2, w++)
			if (*w) { if (bg3[d]) bg3_show(d, 0); if (bg3[d + 1]) bg3_show(d + 1, 0); }
	}
	for (unsigned a = 0; a < 1024; a++) {               /* the rest of BG3 (ROUND n, CLEAR, GO) widened, but */
		unsigned r = a >> 5;
		if ((r >= 3 && r <= 6) || r == 25) continue;
		bg3_map(a, r >= 10 && r <= 16 ? bg3_mid_dest(a, big, scene) : a);   /* 1:1 */
	}
	if (three) {
		for (unsigned r = 4; r <= 5; r++)                /* the clock at column 15 */
			for (unsigned c = 0; c < 4; c++) bg3_map(r * 32 + 14 + c, BG3_S1 | (r * 64 + 15 + c));
		for (unsigned k = 0; k < 3; k++) bg3_block3(k);
	} else {
		for (unsigned r = 4; r <= 5; r++)                /* the clock where BG3 has it */
			for (unsigned c = 14; c <= 17; c++) bg3_map(r * 32 + c, r * 32 + c);
		for (unsigned k = 0; k < np; k++) if (pos[k] >= 0) bg3_block2(k, (unsigned)pos[k], txt >> k & 1);
	}
}
static void bg3_redraw(void)                          /* (after a screen cleared scroll1: laid out again; the texts'
                                                     * late writes with it) */
{
	bg3_mode_key = 0xffff;
	bg3_late_due[0] = bg3_late_due[1] = bg3_late_due[2] = bg3_late_due[3] = 0;
	bg3_late_any = 0;
}
/* The scene lists' VRAM writes ($C0:D49D, game/engine/event.c; areas $12 and $23): BG3's letters (tiles from
 * $5000, a copy from the area's work RAM: game_assets.py converted each, bg3_chrs) and BG3's map ($5C00) */
void vram_put(unsigned vaddr, unsigned v)
{
	if (!bg3_scene && r8(0x0448)) bg3_layout_check();  /* (a list's first text already 1:1: not a frame widened) */
	if (vaddr >= 0x5c00 && vaddr < 0x6000) bg3_put(vaddr - 0x5c00, v);
}
void vram_copy(unsigned long src, unsigned vaddr, unsigned bytes)
{
	if (vaddr < 0x5000 || vaddr >= 0x5c00) return;
	for (unsigned k = 0; k < BG3_CHRS; k++) {
		const struct bg3_chr *e = &bg3_chrs[k];
		if (e->area != r8(0x1f03) || e->bank != (src >> 16 & 0xff) || e->src != (src & 0xffff)) continue;
		unsigned t0 = (vaddr - 0x5000) >> 3, n = bytes >> 4;
		if (n > e->n) n = e->n;
		for (unsigned i = 0; i < n; i++) {             /* each tile now this copy's (outside $C0-$DF: none is) */
			unsigned j = t0 + i - BG3_SC0;
			if (j < BG3_SCN) { bg3_sc[j][0] = (uint8_t)(k + 1); bg3_sc[j][1] = (uint8_t)i; }
		}
		for (unsigned a = 0; a < 28 * 32; a++) {          /* the cells showing them, again */
			unsigned t = bg3[a] & 0x3ff;
			if (t >= t0 && t < t0 + n) bg3_cell(a);
		}
		bg3_redraw();
		return;
	}
}
/* last in the list: CPS-2 draws its list from the last entry to the first and a pixel drawn stays (MAME cps2.cpp
 * cps2_render_sprites, drawgfx prio_transpen: the mask's implicit bit 31), so the last entry is on top.
 * The list's tail (this block, then the black bands) stands at the same entry (tail_at) in both banks: jtcps2 copies
 * the shown bank from line 64 to 200 and a swap in those lines gives it the old list up to some entry and the new
 * list after it (game/hw/cps2_video.c cps2_sprites_end). With both tails at one place, as long, laid out alike, any
 * such mix holds a whole tail; a tail further on than the last is whole too (the old list's own tail comes before
 * the cut, or the new one's after it). A tail earlier, longer or laid out anew can't be mixed: that list's swap
 * waits for the vertical blank (tail_hold). The entries between the objects and the tail are put out of sight
 * (y 512: a block of 16 tiles at most ends above 768, never on screen); the tail moves on when the objects reach
 * it (16 entries further: a few more pieces next frame don't move it) and back when more than 64 stand unused.
 * The incremental path (only the changed cells) holds while this bank's block is at tail_at with this layout. */
static uintptr_t bg3_bank_start[2];
static unsigned tail_at, tail_len, tail_layout;       /* the entry the tail starts at; the last list's tail */
static uint32_t tail_seq;                             /* cps2_sprites_ends after the last play list */
static uint16_t pad_lo[2], pad_hi[2];                 /* per bank: its entries [lo, hi) out of sight (bg3_sprites) */
static uint8_t tail_hold;
#define TAIL_HOLDS (*(volatile uint16_t *)0xFFF7CA)    /* (the lists whose swap waited for the blank: the free page,
                                                        * $FFF7CA; MAME's Lua and the tests read it) */
static volatile uint32_t *tail_p;
static void bg3_sprites(void)
{
	bg3_s1_flush();                                     /* (the 1:1 texts' writes from the last frame) */
#ifdef SHOT
	if (SHOT_CTL & 2) { bg3_bank_layout[0] = bg3_bank_layout[1] = 0; tail_layout = 0; tail_p = (volatile uint32_t *)cps2_obj; return; }
#endif
	typedef uint32_t __attribute__((may_alias)) u32a;
	if (cps2_sprites_ends != tail_seq) {                /* (another list since the last play list (a screen, a
		                                                 * scene): both banks laid out again, no tail to mix with) */
		tail_layout = 0;
		bg3_bank_layout[0] = bg3_bank_layout[1] = 0;
		pad_hi[0] = pad_hi[1] = 0;                       /* (no entries known out of sight) */
		bands_key[0][0] = bands_key[1][0] = 0;          /* (nor bands) */
	}
	unsigned bk = (unsigned)cps2_sprites_bank() & 1;
	volatile u32a *base = (volatile u32a *)0x708000;
	volatile u32a *o0 = (volatile u32a *)cps2_obj, *o = o0, *end = (volatile u32a *)cps2_obj_end;
	unsigned n = (unsigned)(o0 - base) >> 1, room = (unsigned)(end - base) >> 1;
	if (n > tail_at) tail_at = n + 16 <= room ? n + 16 : n;   /* (further on: any mix holds a tail) */
	else if (tail_at - n > 64) { tail_at = n + 16; tail_hold = 1; }   /* (back: the swap in the blank) */
	if (tail_at > room) tail_at = room;
	volatile u32a *b = base + 2 * tail_at;
	{   /* the entries before the tail out of sight (the attribute too: a stale end marker, $FF00, would end the list
		 * before the block); those this bank already has out of sight (its last list's, [pad_lo, pad_hi)) are left
		 * (the speed: ~30 cycles an entry, up to 80 a frame) */
		volatile u32a *lo = base + 2 * pad_lo[bk], *hi = base + 2 * pad_hi[bk];
		if (hi > b) hi = b;
		if (lo < o0) lo = o0;
		if (lo >= hi) lo = hi = b;
		for (; o < lo; o += 2) { o[0] = BG3_HID; o[1] = 0; }
		for (o = hi; o < b; o += 2) { o[0] = BG3_HID; o[1] = 0; }
		o = b;
		pad_lo[bk] = (uint16_t)n; pad_hi[bk] = (uint16_t)tail_at;
	}
	tail_p = (volatile uint32_t *)b;
	if (bg3_layout != tail_layout) tail_hold = 1;       /* (laid out anew: its places aren't the last list's) */
	if (bg3_bank_layout[bk] == bg3_layout && bg3_ndirty[bk] <= 64 && bg3_bank_start[bk] == (uintptr_t)b) {
		for (unsigned i = 0; i < bg3_ndirty[bk]; i++) {    /* only the cells changed since this bank's last */
			unsigned a = bg3_dirty[bk][i];
			volatile u32a *q = b + 2 * bg3_slot[a];
			q[0] = bg3_ent[a][0];
			q[1] = bg3_ent[a][1];
		}
		bg3_ndirty[bk] = 0;
		cps2_obj = (volatile uint16_t *)(b + 2 * bg3_bank_len[bk]);
		return;
	}
	/* laid out: in a list held anyway (a new layout), the cells gone blank are dropped */
	unsigned drop = bg3_layout != tail_layout, k = 0;
	for (unsigned r = 0; r < 28; r++) {
		uint32_t m = bg3_rows[r];
		const uint32_t *e = bg3_ent[r * 32];
		for (unsigned a = r * 32; m; m <<= 1, e += 2, a++) {
			if (!(m >> 24)) { m <<= 7; e += 14; a += 7; continue; }   /* (8 blank columns at once: 7 + the step) */
			if ((int32_t)m >= 0) continue;             /* bit 31: this column */
			if (drop && e[0] == BG3_HID) { bg3_rows[r] &= ~bg3_bit[a & 31]; continue; }
			if (o >= end) goto full;
			o[0] = e[0];
			o[1] = e[1];
			o += 2;
			bg3_slot[a] = (uint16_t)k++;
		}
	}
full:
	cps2_obj = (volatile uint16_t *)o;
	bg3_bank_len[bk] = k;
	bg3_bank_start[bk] = (uintptr_t)b;
	bg3_bank_layout[bk] = bg3_layout;
	bg3_ndirty[bk] = 0;
}
/* after the bands, before the swap: a tail not as long as the last list's can't be mixed with it either */
static void tail_end(void)
{
	unsigned len = (unsigned)((volatile uint32_t *)cps2_obj - tail_p);
	if (len != tail_len || bands_grew) tail_hold = 1;
	bands_grew = 0;
	tail_len = len;
	tail_layout = bg3_layout;
	if (tail_hold) { cps2_sprites_hold = 1; tail_hold = 0; TAIL_HOLDS++; }
	tail_seq = cps2_sprites_ends + 1;                   /* (this list's end, next) */
}
/* a row of the queue's words (native, at an even address) put at v on: bg3_put's, in a call of its own (the speed pass
 * 7: inlined in play, its loop's pointers were made again each word, ~115 cycles a word unchanged) */
static __attribute__((noinline)) void bg3_put_row(unsigned v, const uint16_t *s, unsigned n)
{
	v &= 0x7ff;
	if (v + n > 2048) {                               /* (past the maps' end: wrapped, as bg3_put) */
		for (; n; n--, v++) bg3_put(v, *s++);
		return;
	}
	uint16_t *src = bg3_src + v;
#if defined(__mc68000__) && !defined(BG3_C)
	/* (the speed pass 7) In 68000: the words compared by a DBNE loop (~26 cycles a word the same); a changed one stored,
	 * and when its place is a 3P HUD cell (BG3_S1 without BG3_S1T) with no late text waiting and its tile no scene
	 * copy's, its scroll1 cell written here (bg3_s1_put's: ~250 cycles against ~400); a 2P HUD cell (no BG3_S1) whose
	 * word changed with a tile under 384, no scene copy's and not blank, bg3_cell's entry, row bit and dirty marks here
	 * (~950 cycles in C with bg3_show's call); any other changed word to bg3_show or bg3_cell in C, then on */
	_Static_assert(sizeof bg3_st[0] == 4096 && S1_BG3 < 0x8000 && SP_BG3 + 768 < 0x10000 && BG3_SHOWN * 8 < 0x8000,
		"bg3_put_row");
	unsigned cnt = n;
	while (cnt) {
		unsigned w, d, x;
		__asm__ volatile(
			"	subq.w #1,%[n]\n"
			"1:	move.w (%[s])+,%[w]\n"
			"	cmp.w (%[p])+,%[w]\n"
			"	dbne %[n],1b\n"
			"	jeq 8f\n"                          /* (the counter out, the last word the same) */
			"	move.w %[w],-2(%[p])\n"               /* (bg3_src) */
			"	move.w 4094(%[p]),%[d]\n"             /* (bg3_to) */
			"	cmp.w #-1,%[d]\n"
			"	jeq 7f\n"
			"	tst.w %[d]\n"
			"	jpl 20f\n"                            /* (a 2P HUD cell) */
			"	move.w %[d],%%d1\n"
			"	and.w #0xc000,%%d1\n"
			"	cmp.w #0x8000,%%d1\n"
			"	jne 9f\n"                           /* (a 1:1 text's cell) */
			"	tst.b %[late]\n"
			"	jne 9f\n"
			"	move.w %[w],%%d1\n"                   /* the tile (384 on: 0) */
			"	and.w #0x3ff,%%d1\n"
			"	cmp.w #384,%%d1\n"
			"	jcs 2f\n"
			"	moveq #0,%%d1\n"
			"2:	move.w %%d1,%%d2\n"
			"	sub.w #0xc0,%%d2\n"
			"	cmp.w #32,%%d2\n"
			"	jcc 3f\n"
			"	add.w %%d2,%%d2\n"                    /* (tiles $C0-$DF: a scene copy's, bg3_sc[j][0] set: in C) */
			"	lea %c[sc],%%a0\n"
			"	tst.b (%%a0,%%d2.w)\n"
			"	jne 9f\n"
			"3:	add.w %[s1bg3],%%d1\n"                /* (code << 16 | attribute) */
			"	swap %%d1\n"
			"	move.w %[w],%%d2\n"
			"	rol.w #6,%%d2\n"
			"	and.w #63,%%d2\n"
			"	add.w %%d2,%%d2\n"
			"	move.w -128(%[tab],%%d2.w),%%d1\n"
			"	and.w #0xfff,%[d]\n"                  /* the cell's scroll1 offset (under $4000) */
			"	add.w %[d],%[d]\n"
			"	move.w (%[tab],%[d].w),%[d]\n"
			"	move.l %%d1,(%[scr],%[d].w)\n"
			"7:	dbra %[n],1b\n"
			"8:	moveq #0,%[x]\n"
			"	jra 10f\n"
			/* a 2P HUD cell: bg3_show's test and store, then bg3_cell */
			"20:	move.w %[d],%%d1\n"
			"	add.w %%d1,%%d1\n"
			"	lea %c[map],%%a0\n"
			"	cmp.w (%%a0,%%d1.w),%[w]\n"
			"	jeq 7b\n"                             /* (bg3[d] already w) */
			"	move.w %[w],(%%a0,%%d1.w)\n"
			"	cmp.w %[shown],%[d]\n"
			"	jcc 7b\n"                             /* (a row never shown) */
			"	move.w %[w],%%d1\n"                   /* t */
			"	and.w #0x3ff,%%d1\n"
			"	cmp.w #384,%%d1\n"
			"	jcc 11f\n"
			"	move.w %%d1,%%d2\n"
			"	sub.w #0xc0,%%d2\n"
			"	cmp.w #32,%%d2\n"
			"	jcc 26f\n"
			"	add.w %%d2,%%d2\n"                    /* (tiles $C0-$DF: a scene copy's, bg3_sc[j][0] set: bg3_cell) */
			"	lea %c[sc],%%a0\n"
			"	tst.b (%%a0,%%d2.w)\n"
			"	jne 11f\n"
			"26:	move.w %%d1,%%d2\n"
			"	lsr.w #3,%%d2\n"
			"	lea %c[blank],%%a0\n"
			"	btst %%d1,(%%a0,%%d2.w)\n"
			"	jne 11f\n"                            /* (a blank tile: bg3_cell) */
			"	move.w %[d],%%d2\n"                   /* the entry: x, y (flip: 8 up) */
			"	add.w %%d2,%%d2\n"
			"	add.w %%d2,%%d2\n"
			"	lea %c[e0],%%a0\n"
			"	move.l (%%a0,%%d2.w),%%d3\n"
			"	tst.w %[w]\n"
			"	jpl 21f\n"
			"	subq.l #8,%%d3\n"
			"21:	add.w %%d2,%%d2\n"
			"	lea %c[ent],%%a0\n"
			"	move.l %%d3,(%%a0,%%d2.w)\n"
			"	add.w %[spbg3],%%d1\n"                /* the code (mirrored: + 384), the attribute */
			"	btst #14,%[w]\n"
			"	jeq 22f\n"
			"	add.w #384,%%d1\n"
			"22:	swap %%d1\n"
			"	move.w %[w],%%d3\n"
			"	rol.w #6,%%d3\n"
			"	and.w #63,%%d3\n"
			"	add.w %%d3,%%d3\n"
			"	lea %c[spa],%%a1\n"
			"	move.w (%%a1,%%d3.w),%%d1\n"
			"	move.l %%d1,4(%%a0,%%d2.w)\n"
			"	move.w %[d],%%d1\n"                   /* the row's bit */
			"	and.w #31,%%d1\n"
			"	add.w %%d1,%%d1\n"
			"	add.w %%d1,%%d1\n"
			"	lea %c[bit],%%a0\n"
			"	move.l (%%a0,%%d1.w),%%d1\n"
			"	move.w %[d],%%d2\n"
			"	lsr.w #3,%%d2\n"
			"	and.w #0xfc,%%d2\n"
			"	lea %c[rows],%%a0\n"
			"	move.l (%%a0,%%d2.w),%%d3\n"
			"	and.l %%d1,%%d3\n"
			"	jne 23f\n"
			"	or.l %%d1,(%%a0,%%d2.w)\n"            /* (a cell turning shown: laid out again) */
			"	addq.l #1,%c[lay]\n"
			"	jra 7b\n"
			"23:	lea %c[nd],%%a0\n"                    /* (else marked dirty in both banks) */
			"	lea %c[dirty],%%a1\n"
			"	move.l (%%a0),%%d1\n"
			"	moveq #64,%%d2\n"
			"	cmp.l %%d2,%%d1\n"
			"	jcc 24f\n"
			"	add.w %%d1,%%d1\n"
			"	move.w %[d],(%%a1,%%d1.w)\n"
			"24:	addq.l #1,(%%a0)+\n"
			"	move.l (%%a0),%%d1\n"
			"	cmp.l %%d2,%%d1\n"
			"	jcc 25f\n"
			"	add.w %%d1,%%d1\n"
			"	lea 128(%%a1),%%a1\n"
			"	move.w %[d],(%%a1,%%d1.w)\n"
			"25:	addq.l #1,(%%a0)\n"
			"	jra 7b\n"
			"11:	moveq #2,%[x]\n"                      /* (bg3[d] stored: bg3_cell in C) */
			"	jra 10f\n"
			"9:	moveq #1,%[x]\n"
			"10:\n"
			: [s] "+a"(s), [p] "+a"(src), [n] "+d"(cnt), [w] "=&d"(w), [d] "=&d"(d), [x] "=&d"(x)
			: [tab] "a"(bg3_s1tab.s1), [scr] "a"(CPS2_SCROLL1), [late] "m"(bg3_late_any), [sc] "i"(bg3_sc),
			  [s1bg3] "i"(S1_BG3), [map] "i"(bg3), [shown] "i"(BG3_SHOWN), [blank] "i"(bg3_blank), [e0] "i"(bg3_e0),
			  [ent] "i"(bg3_ent), [spbg3] "i"(SP_BG3), [spa] "i"(bg3_sp_attr), [bit] "i"(bg3_bit), [rows] "i"(bg3_rows),
			  [lay] "i"(&bg3_layout), [nd] "i"(bg3_ndirty), [dirty] "i"(bg3_dirty)
			: "d1", "d2", "d3", "a0", "a1", "cc", "memory");
		if (!x) return;
		if (x == 1) bg3_show(d & 0xffff, w & 0xffff);   /* (the word stored; cnt: the words after it) */
		else bg3_cell(d & 0xffff);                 /* (bg3_src and bg3 stored) */
		cnt &= 0xffff;
	}
#else
	const uint16_t *to = bg3_to + v;
	for (; n; n--, src++, to++) {
		uint16_t w = *s++, d;
		if (*src == w) continue;
		*src = w;
		d = *to;
		if (d == BG3_NONE) continue;
		bg3_show(d, w);
	}
#endif
}
/* (inlined at each call: kind a constant; the cells' words read natively when they lie at an even address, as the
 * queue's records do: the speed pass 2) */
static inline __attribute__((always_inline)) void bg3_queue(unsigned q, int kind)   /* kind 0 words, 1 zeros, 2 bytes + base */
{
	unsigned x = r16(q);
	if (!x) return;
	for (unsigned n = 0; n < 64; n++) {                  /* (a bound: the queue lives in $1300-$13FF) */
		unsigned wd = r16(x);
		if (!wd) break;
		unsigned h = r16(x + 2), v = r16(x + 4) - 0x5c00, base = kind == 2 ? r16(x + 6) : 0;
		x += kind == 2 ? 8 : 6;
		for (unsigned row = 0; row < h; row++, v += 32) {
			if (kind == 0 && !(x & 1)) {
				bg3_put_row(v, (const uint16_t *)&ram[x], wd);
				x += 2 * wd;
				continue;
			}
			for (unsigned c = 0; c < wd; c++) {
				unsigned w = 0;
				if (kind == 0) { w = r16(x); x += 2; }
				else if (kind == 2) { w = (r8(x) + base) & 0xFFFF; x += 1; }
				bg3_put(v + c, w);
			}
		}
	}
	w16(q, 0);
}
static uint16_t bg3_pal_seen[32];
static unsigned bg3_pal_load = 0x100;                 /* $049A when last looked at (0x100: look) */
static void bg3_palettes(void)
{
	if (r8(0x049a) == bg3_pal_load) return;
	bg3_pal_load = r8(0x049a);
	for (unsigned p = 0; p < 8; p++) {
		int changed = 0;
		for (unsigned k = 0; k < 4; k++) {
			unsigned c = r16(0x1800 + (p * 4 + k) * 2);
			if (c != bg3_pal_seen[p * 4 + k]) { bg3_pal_seen[p * 4 + k] = (uint16_t)c; changed = 1; }
		}
		if (!changed) continue;
		for (unsigned k = 0; k < 16; k++)               /* (pens 1-3; pen 15 transparent) */
			pal_words[k] = k && k < 4 ? pal_word(bg3_pal_seen[p * 4 + k]) : 0xF000;
		pal_put(0, (8 + p) * 16, pal_words, 16);        /* the sprites (the widened HUD) */
		pal_put(1, (8 + p) * 16, pal_words, 16);        /* scroll1 (the 3-player HUD) */
	}
}

/* The SNES's brightness (INIDISP from $1E21's top four bits: the areas' fades) and the supers' screen flash (the
 * colour math $C0:2818 writes: CGADSUB $43 the fixed colour added to BG1 / BG2 and halved, $83 subtracted; COLDATA's
 * intensity on all three channels), applied over the palettes as made (cps2_palette's copy) in one pass whenever
 * either changes or a palette is written while one is on: each CPS channel (4 bits; the SNES's 5 as c << 1 | c >> 3)
 * through a table, the flash on BG1 / BG2 (scroll2, scroll3, the front pieces' sprite palettes 17-31), the brightness
 * on all: c x b / 15. */
static uint8_t fx_bright = 15, fx_mode, fx_level, fx_changed;
void screen_bright(unsigned level)
{
	if ((level >> 4) == fx_bright) return;
	fx_bright = (uint8_t)(level >> 4);
	fx_changed = 1;
	pal_hold = fx_bright != 15;
}
void screen_math(unsigned cgadsub, unsigned coldata)
{
	unsigned m = cgadsub == 0x100 ? fx_mode : cgadsub, l = coldata & 31;
	if (!(coldata & 0xe0)) return;                   /* (no channel chosen: the fixed colour as it was) */
	if (!m) l = 0;
	if (m == fx_mode && l == fx_level) return;
	fx_mode = (uint8_t)m; fx_level = (uint8_t)l;
	fx_changed = 1;
}
/* (v * bright + 7) / 15 for v, bright 0-15, by v << 4 | bright (the speed pass 2: the division was libgcc's 32-bit
 * one, 16 calls a table, ~40 per mille a frame through area $2A's end flash) */
#define FX_SCALE(n) (uint8_t)(((((n) >> 4) * ((n) & 15)) + 7) / 15)
static const uint8_t fx_scale[256] = { PAL_256(FX_SCALE) };
/* a channel's table (c: 4 bits; the flash's on BG1 / BG2 when flash), then the word's two bytes' (hi: the
 * brightness nibble kept, red; lo: green, blue) */
static void fx_channel(uint8_t *t, int flash)
{
	for (unsigned c = 0; c < 16; c++) {
		unsigned v = c << 1 | c >> 3;                  /* (5 bits) */
		if (flash && fx_mode == 0x43) v = (v + fx_level) >> 1;
		else if (flash && fx_mode == 0x83) v = v > fx_level ? v - fx_level : 0;
		v >>= 1;
		t[c] = fx_scale[v << 4 | fx_bright];
	}
}
/* (row a, column b: hi the word (a << 4 | t[b]) << 8, lo the byte t[a] << 4 | t[b]; built by longs, a row's t[b]
 * ready as eight longs of hi word pairs and four longs of lo bytes, ORed with the row's nibble: the speed pass 2,
 * ~1,300 instructions a table pair byte by byte, each frame of area $2A's end flash; hi and lo word aligned. The speed
 * pass 4: in 68000, ~9,700 cycles in C (a fade's every frame, ~50 per mille): hi's rows by MOVEM, each the row before
 * with $1000 added to each word (its top nibble: no carry), lo's rows the four longs ORed with t[a] << 4 in each
 * byte (fx_rep)) */
#define FX_REP(n) ((uint32_t)((n) << 4) * 0x01010101u)
static const uint32_t fx_rep[16] = { FX_REP(0), FX_REP(1), FX_REP(2), FX_REP(3), FX_REP(4), FX_REP(5), FX_REP(6),
	FX_REP(7), FX_REP(8), FX_REP(9), FX_REP(10), FX_REP(11), FX_REP(12), FX_REP(13), FX_REP(14), FX_REP(15) };
static __attribute__((noinline)) void fx_tables(const uint8_t *t, uint16_t *hi, uint8_t *lo)
{
	uint32_t v[13];                                    /* (hi's row 0, lo's row 0 without t[a], fx_rep) */
	for (unsigned k = 0; k < 8; k++) v[k] = (uint32_t)t[2 * k] << 24 | (uint32_t)t[2 * k + 1] << 8;
	for (unsigned k = 0; k < 4; k++)
		v[8 + k] = (uint32_t)t[4 * k] << 24 | (uint32_t)t[4 * k + 1] << 16 | (uint32_t)t[4 * k + 2] << 8 | t[4 * k + 3];
	v[12] = (uint32_t)(uintptr_t)fx_rep;
	uint16_t *x = hi + 256;
	__asm__ volatile(
		"	movem.l (%[v]),%%d0-%%d7\n"
		"1:	movem.l %%d0-%%d7,(%[h])\n"
		"	lea 32(%[h]),%[h]\n"
		"	add.l %[inc],%%d0\n"
		"	add.l %[inc],%%d1\n"
		"	add.l %[inc],%%d2\n"
		"	add.l %[inc],%%d3\n"
		"	add.l %[inc],%%d4\n"
		"	add.l %[inc],%%d5\n"
		"	add.l %[inc],%%d6\n"
		"	add.l %[inc],%%d7\n"
		"	cmp.l %[x],%[h]\n"
		"	bne.s 1b\n"
		"	movem.l 32(%[v]),%%d0-%%d3\n"
		"	move.l 48(%[v]),%[x]\n"
		"	moveq #15,%%d6\n"
		"2:	moveq #0,%%d4\n"
		"	move.b (%[t])+,%%d4\n"
		"	add.w %%d4,%%d4\n"
		"	add.w %%d4,%%d4\n"
		"	move.l 0(%[x],%%d4.w),%%d4\n"
		"	move.l %%d0,%%d5\n"
		"	or.l %%d4,%%d5\n"
		"	move.l %%d5,(%[l])+\n"
		"	move.l %%d1,%%d5\n"
		"	or.l %%d4,%%d5\n"
		"	move.l %%d5,(%[l])+\n"
		"	move.l %%d2,%%d5\n"
		"	or.l %%d4,%%d5\n"
		"	move.l %%d5,(%[l])+\n"
		"	move.l %%d3,%%d5\n"
		"	or.l %%d4,%%d5\n"
		"	move.l %%d5,(%[l])+\n"
		"	dbra %%d6,2b\n"
		: [h] "+a"(hi), [l] "+a"(lo), [t] "+a"(t), [x] "+a"(x)
		: [v] "a"(v), [inc] "a"(0x10001000u)
		: "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "cc", "memory");
}
/* (the speed pass 8) The brightness alone (no flash: fx_channel's table is fx_scale's column of the brightness, t[c]
 * = (c * b + 7) / 15) makes one of 14 tables (1-14: 0 and 15 go by longs, fx_long): each level's hi / lo pair made at
 * the build, in ROM (10,752 bytes), so a fade's step builds none (fx_tables ~6,600 cycles, ~33 per mille each frame of
 * a fade, twice in a frame with palette loads). A table is taken for a level when all its 16 bytes are the level's
 * (t[15] is the level); any other (the flash's) is made as before. FX_TEST checks every level's pair against
 * fx_tables. */
#define FX_T(c, lv) (((c) * (lv) + 7) / 15)
#define FX_LH(i) (uint16_t)((((i) & 0xf0) | FX_T((i) & 15, FX_LV)) << 8)
#define FX_LL(i) (uint8_t)(FX_T((i) >> 4, FX_LV) << 4 | FX_T((i) & 15, FX_LV))
#define FX_LT(c) (uint8_t)FX_T(c, FX_LV)
struct fx_level { uint16_t hi[256]; uint8_t lo[256]; uint8_t t[16]; };
#define FX_LEVEL { { PAL_256(FX_LH) }, { PAL_256(FX_LL) }, { PAL_16(FX_LT, 0) } }
static const struct fx_level fx_levels[16] = {
#define FX_LV 0
	FX_LEVEL,
#undef FX_LV
#define FX_LV 1
	FX_LEVEL,
#undef FX_LV
#define FX_LV 2
	FX_LEVEL,
#undef FX_LV
#define FX_LV 3
	FX_LEVEL,
#undef FX_LV
#define FX_LV 4
	FX_LEVEL,
#undef FX_LV
#define FX_LV 5
	FX_LEVEL,
#undef FX_LV
#define FX_LV 6
	FX_LEVEL,
#undef FX_LV
#define FX_LV 7
	FX_LEVEL,
#undef FX_LV
#define FX_LV 8
	FX_LEVEL,
#undef FX_LV
#define FX_LV 9
	FX_LEVEL,
#undef FX_LV
#define FX_LV 10
	FX_LEVEL,
#undef FX_LV
#define FX_LV 11
	FX_LEVEL,
#undef FX_LV
#define FX_LV 12
	FX_LEVEL,
#undef FX_LV
#define FX_LV 13
	FX_LEVEL,
#undef FX_LV
#define FX_LV 14
	FX_LEVEL,
#undef FX_LV
#define FX_LV 15
	FX_LEVEL,
#undef FX_LV
};
/* the level whose table t is, else 0 (t a level 1-14's: 0 and 15 never come here, fx_long takes them) */
static const struct fx_level *fx_level_of(const uint8_t *t)
{
#ifdef FX_ROM_C
	return 0;                                        /* (the A/B switch: every table made, as before) */
#endif
	unsigned lv = t[15];
	if (lv - 1 >= 14) return 0;
	typedef uint32_t __attribute__((may_alias)) u32a;
	const u32a *a = (const u32a *)t, *b = (const u32a *)fx_levels[lv].t;
	return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3] ? &fx_levels[lv] : 0;
}
#ifdef FX_TEST
/* (a test build: fx_tables against its C as it was, on random tables; then each level's ROM pair against fx_tables
 * of fx_channel's table at that level, the flash off; the checks / misses at $FFF8F4 / $FFF8F6) */
static void fx_tables_ref(const uint8_t *t, uint16_t *hi, uint8_t *lo)
{
	for (unsigned a = 0; a < 16; a++)
		for (unsigned b = 0; b < 16; b++) { hi[a * 16 + b] = (uint16_t)((a << 4 | t[b]) << 8); lo[a * 16 + b] = (uint8_t)(t[a] << 4 | t[b]); }
}
static void fx_test(void)
{
	uint32_t x = 1234567u;
	uint8_t t[16] __attribute__((aligned(2))), lo[2][256] __attribute__((aligned(2)));
	uint16_t hi[2][256];
	for (unsigned n = 0; n < 3000; n++) {
		for (unsigned c = 0; c < 16; c++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; t[c] = (uint8_t)(x & 15); }
		fx_tables(t, hi[0], lo[0]);
		fx_tables_ref(t, hi[1], lo[1]);
		unsigned bad = 0;
		for (unsigned i = 0; i < 256; i++) bad |= hi[0][i] != hi[1][i] || lo[0][i] != lo[1][i];
		if (bad || fx_level_of(t) != 0) (*(volatile uint16_t *)0xFFF8F6)++;   /* (a random table: no level's, mostly) */
		(*(volatile uint16_t *)0xFFF8F4)++;
	}
	uint8_t keep = fx_bright;
	for (unsigned lv = 0; lv < 16; lv++) {
		fx_bright = (uint8_t)lv;
		for (unsigned flash = 0; flash < 2; flash++) {
			fx_channel(t, (int)flash);                   /* (fx_mode 0 here: the flash's table is the level's too) */
			fx_tables(t, hi[0], lo[0]);
			const struct fx_level *L = fx_level_of(t);
			unsigned bad = (lv - 1 < 14) != (L != 0);
			if (L) for (unsigned i = 0; i < 256; i++) bad |= L->hi[i] != hi[0][i] || L->lo[i] != lo[0][i];
			for (unsigned c = 0; c < 16; c++) bad |= fx_levels[lv].t[c] != t[c];
			if (bad) (*(volatile uint16_t *)0xFFF8F6)++;
			(*(volatile uint16_t *)0xFFF8F4)++;
		}
	}
	fx_bright = keep;
}
#endif
/* n words from the copy through the tables: the high byte's word (hi, the word's top), the low byte's (lo) put in,
 * one word store to the palette RAM (68000: two byte loads, an indexed word load, an indexed byte load into it, a
 * word store). The palette RAM is written by words only: byte stores there (7496b5a's) are suspected of not reaching
 * jtcps2's palette (a MiSTer capture of master: no fade and no black at an area's end and start, the new
 * area straight at full brightness, where MAME shows the 32-frame fades) */
static void fx_range_to(const uint16_t *hi, const uint8_t *lo, volatile uint16_t *d, const volatile uint8_t *b, unsigned n)
{
	if (!n) return;
	unsigned cnt = n - 1, x = 0, y = 0, w = 0;
	if (!(n & 3)) {                                    /* (the speed pass 3: four a turn, the palettes' 16 a time: a
		                                                * fade's every step ~200 per mille, its loop's DBRA a seventh) */
		cnt = (n >> 2) - 1;
		__asm__ volatile(
			"1:	moveq #0,%[x]\n"
			"	move.b (%[b])+,%[x]\n"
			"	move.b (%[b])+,%[y]\n"
			"	add.w %[x],%[x]\n"
			"	move.w (%[hi],%[x].w),%[w]\n"
			"	move.b (%[lo],%[y].w),%[w]\n"
			"	move.w %[w],(%[d])+\n"
			"	moveq #0,%[x]\n"
			"	move.b (%[b])+,%[x]\n"
			"	move.b (%[b])+,%[y]\n"
			"	add.w %[x],%[x]\n"
			"	move.w (%[hi],%[x].w),%[w]\n"
			"	move.b (%[lo],%[y].w),%[w]\n"
			"	move.w %[w],(%[d])+\n"
			"	moveq #0,%[x]\n"
			"	move.b (%[b])+,%[x]\n"
			"	move.b (%[b])+,%[y]\n"
			"	add.w %[x],%[x]\n"
			"	move.w (%[hi],%[x].w),%[w]\n"
			"	move.b (%[lo],%[y].w),%[w]\n"
			"	move.w %[w],(%[d])+\n"
			"	moveq #0,%[x]\n"
			"	move.b (%[b])+,%[x]\n"
			"	move.b (%[b])+,%[y]\n"
			"	add.w %[x],%[x]\n"
			"	move.w (%[hi],%[x].w),%[w]\n"
			"	move.b (%[lo],%[y].w),%[w]\n"
			"	move.w %[w],(%[d])+\n"
			"	dbra %[n],1b\n"
			: [b] "+a"(b), [d] "+a"(d), [n] "+d"(cnt), [x] "+d"(x), [y] "+d"(y), [w] "+d"(w)
			: [hi] "a"(hi), [lo] "a"(lo)
			: "cc", "memory");
		return;
	}
	__asm__ volatile(
		"1:	moveq #0,%[x]\n"
		"	move.b (%[b])+,%[x]\n"
		"	move.b (%[b])+,%[y]\n"
		"	add.w %[x],%[x]\n"
		"	move.w (%[hi],%[x].w),%[w]\n"
		"	move.b (%[lo],%[y].w),%[w]\n"
		"	move.w %[w],(%[d])+\n"
		"	dbra %[n],1b\n"
		: [b] "+a"(b), [d] "+a"(d), [n] "+d"(cnt), [x] "+d"(x), [y] "+d"(y), [w] "+d"(w)
		: [hi] "a"(hi), [lo] "a"(lo)
		: "cc", "memory");
}
static inline void fx_range(const uint16_t *hi, const uint8_t *lo, unsigned from, unsigned n)
{
	volatile uint16_t *d = (volatile uint16_t *)CPS2_PALETTE + from;
	fx_range_to(hi, lo, d, (const volatile uint8_t *)(d + CPS2_PAL_BASE), n);
}
/* (the speed pass 4) The palettes an effect goes over, in three groups by the table each is made with and when:
 * scroll2's (BG1), the front pieces' (sprite palettes 17 on) with scroll3's (BG2), and the sprites' (0-16) with
 * scroll1's (0-15). Each group keeps the table its palettes were last made with (fx_at; 0xFF: none yet): a step
 * makes the group's palettes again when its table changed, else only those written since (cps2_pal_dirty: the
 * palette RAM of every other one already holds its colours through that table); a group made whole marks the
 * palettes past its count on its pages (another area's) as to be made, as they were not. The control as before: a
 * frame that wrote a palette under an effect made all of them (an area's start, its fade-in with the palette loads:
 * ~1,500 words, ~470 per mille), now the palettes written. */
static uint8_t fx_at[3][16] __attribute__((aligned(2))) = { { 0xff }, { 0xff }, { 0xff } };
typedef uint32_t __attribute__((may_alias)) fx_u32;   /* (a table's 16 bytes as four longs: t, last, fx_at even) */
struct fx_tabs { uint16_t hi[256]; uint8_t lo[256]; const uint16_t *hp; const uint8_t *lp; const uint8_t *t; unsigned kind, st; };
/* (the speed pass 4) A table of all 0 (the brightness 0: an area's black, where its first frames load the palettes)
 * keeps only each word's brightness nibble, one of 0..15 in order keeps the word: those by longs, not the tables
 * (a word ~16 / ~10 cycles against ~60) */
static void fx_long(unsigned from, unsigned n, unsigned kind)   /* (n even) */
{
	volatile uint32_t *d = (volatile uint32_t *)((volatile uint16_t *)CPS2_PALETTE + from);
	const volatile uint32_t *s = (const volatile uint32_t *)((volatile uint16_t *)CPS2_PALETTE + from + CPS2_PAL_BASE);
	unsigned c = n / 2 - 1;
	if (kind == 1)
		__asm__ volatile("1:	move.l (%[s])+,%%d0\n"
		                 "	and.l %[m],%%d0\n"
		                 "	move.l %%d0,(%[d])+\n"
		                 "	dbra %[c],1b\n"
		                 : [s] "+a"(s), [d] "+a"(d), [c] "+d"(c) : [m] "d"(0xF000F000u) : "d0", "cc", "memory");
	else
		__asm__ volatile("1:	move.l (%[s])+,(%[d])+\n"
		                 "	dbra %[c],1b\n"
		                 : [s] "+a"(s), [d] "+a"(d), [c] "+d"(c) : : "cc", "memory");
}
/* (the speed pass 8) A fade's next step made ahead in the idle time: after a frame's screen_fx, fx_stage_plan names
 * the palettes the next frame's step will make and the level it will make them at (a brightness step every second
 * frame: the BG's palettes at the next level, $1E21 + $1E20 as bright_step will leave it, then the sprites' half at
 * that level), and play's idle loop makes them a palette at a time (fx_stage_one) through that level's tables into a
 * stage in the GFX RAM ($916000, the palette RAM's layout), until the vertical blank; a palette whose copy is written
 * after it was staged is no longer staged (cps2_pal_stage, cleared by every writer of the copy). The step then copies
 * a staged palette (eight longs) where it would have made it (~60 cycles a word: a step's ~600 words ~180 per mille,
 * every frame of a fade). The same words from the same copy through the same table: what shows is as before. Not
 * under the flash (fx_mode), nor at the levels 0 / 15 (by longs). FX_STAGE_C: none staged. */
#define FX_STAGE_W ((volatile uint16_t *)0x916000)
#define FX_STAGE_IDLE 14                               /* (a palette staged: ~1,050 cycles, the idle loop's ~76 a turn) */
static const struct fx_level *fx_stage_L;             /* the level staged (0: none) */
static uint32_t fx_stage_todo[4];
static uint8_t fx_stage_any, fx_half;
static void fx_stage_one(void)
{
	static const uint8_t order[4] = { 2, 3, 0, 1 };      /* (the BG's first: scroll2, scroll3, then page 0 from its top:
	                                                     * the front pieces' 17 on before the sprites') */
	for (unsigned j = 0; j < 4; j++) {
		unsigned pg = order[j];
		uint32_t m = fx_stage_todo[pg];
		if (!m) continue;
		unsigned p = 31;
		while (!(m >> p & 1)) p--;
		fx_stage_todo[pg] = m & ~(1u << p);
		unsigned from = pg * 0x200 + p * 16;
		fx_range_to(fx_stage_L->hi, fx_stage_L->lo, FX_STAGE_W + from,
			(const volatile uint8_t *)((volatile uint16_t *)CPS2_PALETTE + from + CPS2_PAL_BASE), 16);
		cps2_pal_stage[pg] |= 1u << p;
		return;
	}
	fx_stage_any = 0;
}
static void fx_copy16(unsigned from)                   /* a staged palette into the palette RAM */
{
	volatile uint32_t *d = (volatile uint32_t *)((volatile uint16_t *)CPS2_PALETTE + from);
	const volatile uint32_t *s = (const volatile uint32_t *)(FX_STAGE_W + from);
	__asm__ volatile("move.l (%[s])+,(%[d])+\n\tmove.l (%[s])+,(%[d])+\n\tmove.l (%[s])+,(%[d])+\n\tmove.l (%[s])+,(%[d])+\n\t"
	                 "move.l (%[s])+,(%[d])+\n\tmove.l (%[s])+,(%[d])+\n\tmove.l (%[s])+,(%[d])+\n\tmove.l (%[s])+,(%[d])+"
	                 : [s] "+a"(s), [d] "+a"(d) : : "memory");
}
#ifdef FX_TEST
/* (a test build: palettes of random words staged at each level 1-14 against fx_range's into the palette RAM, the copy
 * written through cps2_palette, a staged one then written again (its bit cleared); checks / misses at $FFF8F4 / 6) */
static void fx_stage_test(void)
{
	uint32_t x = 7654321u;
	uint16_t w[64];
	for (unsigned n = 0; n < 200; n++) {
		for (unsigned k = 0; k < 64; k++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; w[k] = (uint16_t)(0xF000 | (x & 0xfff)); }
		cps2_palette(3, 0, w, 64);                       /* (palettes 0-3 of page 3) */
		unsigned lv = 1 + n % 14;
		fx_stage_L = &fx_levels[lv];
		fx_stage_todo[0] = fx_stage_todo[1] = fx_stage_todo[2] = 0; fx_stage_todo[3] = 15;
		fx_stage_any = 1;
		while (fx_stage_any) fx_stage_one();
		unsigned bad = (cps2_pal_stage[3] & 15) != 15;
		fx_range(fx_levels[lv].hi, fx_levels[lv].lo, 3 * 0x200, 64);
		for (unsigned k = 0; k < 64; k++) bad |= FX_STAGE_W[3 * 0x200 + k] != ((volatile uint16_t *)CPS2_PALETTE)[3 * 0x200 + k];
		cps2_palette(3, 16, w, 16);                      /* (palette 1 written again: no longer staged) */
		bad |= (cps2_pal_stage[3] & 15) != 13;
		if (bad) (*(volatile uint16_t *)0xFFF8F6)++;
		(*(volatile uint16_t *)0xFFF8F4)++;
	}
	fx_stage_L = 0;
	for (unsigned k = 0; k < 4; k++) cps2_pal_stage[k] = 0;
}
#endif
static void fx_stage_plan(void)
{
	fx_stage_any = 0;
	fx_stage_todo[0] = fx_stage_todo[1] = fx_stage_todo[2] = fx_stage_todo[3] = 0;
#ifndef FX_STAGE_C
	if (fx_mode) return;
	unsigned lv, bg = !fx_half;
	if (!bg) lv = fx_bright;                            /* (the sprites' half next frame, at this level) */
	else {
		unsigned a = r8(0x1e21) + r8(0x1e20);
		lv = (a > 0xff ? 0xff : a) >> 4;
		if (lv == fx_bright) return;                    /* (no step next frame) */
	}
	if (lv - 1 >= 14) return;
	const struct fx_level *L = &fx_levels[lv];
	if (L != fx_stage_L) {
		fx_stage_L = L;
		for (unsigned k = 0; k < 4; k++) cps2_pal_stage[k] = 0;
	}
	/* (the sprites' too after the BG's: a frame that writes a palette makes every group at once, and the half after
	 * the BG's step is at the same level) */
	fx_stage_todo[0] = cps2_pal_bits(0, 16); fx_stage_todo[1] = cps2_pal_bits(0, 15);
	if (bg) {
		if (bga->nfront) fx_stage_todo[0] |= cps2_pal_bits(17, 17 + bga->nfront - 1);
		if (bga->layer[0].npal) fx_stage_todo[2] = cps2_pal_bits(0, bga->layer[0].npal - 1);
		if (bga->layer[1].npal) fx_stage_todo[3] = cps2_pal_bits(0, bga->layer[1].npal - 1);
	}
	unsigned any = 0;
	for (unsigned k = 0; k < 4; k++) any |= (fx_stage_todo[k] &= ~cps2_pal_stage[k]) != 0;
	fx_stage_any = (uint8_t)any;
#endif
}
static void fx_pages(struct fx_tabs *b, const uint8_t *t, unsigned page, unsigned p0, unsigned n, unsigned whole)
{
	if (!n) return;
	uint32_t m = cps2_pal_bits(p0, p0 + n - 1), d = whole ? m : cps2_pal_dirty[page] & m;
	if (d) {
		if (b->t != t) {
			const fx_u32 *w = (const fx_u32 *)t;
			unsigned z = !(w[0] | w[1] | w[2] | w[3]);
			unsigned id = w[0] == 0x00010203u && w[1] == 0x04050607u && w[2] == 0x08090a0bu && w[3] == 0x0c0d0e0fu;
			b->kind = z ? 1 : id ? 2 : 0;
			if (!b->kind) {
				const struct fx_level *L = fx_level_of(t);   /* (a level's: its pair in ROM) */
				if (L) { b->hp = L->hi; b->lp = L->lo; }
				else { fx_tables(t, b->hi, b->lo); b->hp = b->hi; b->lp = b->lo; }
				b->st = L && L == fx_stage_L;           /* (this level staged: fx_stage_plan) */
			}
			b->t = t;
		}
		uint32_t sg = !b->kind && b->st ? d & cps2_pal_stage[page] : 0;
		if (sg) {
			for (unsigned p = p0; d >> p; p++)
				if (d >> p & 1) {
					if (sg >> p & 1) fx_copy16(page * 0x200 + p * 16);
					else fx_range(b->hp, b->lp, page * 0x200 + p * 16, 16);
				}
		} else if (d == m) {
			if (b->kind) fx_long(page * 0x200 + p0 * 16, n * 16, b->kind);
			else fx_range(b->hp, b->lp, page * 0x200 + p0 * 16, n * 16);
		} else
			for (unsigned p = p0; d >> p; p++)
				if (d >> p & 1) {
					if (b->kind) fx_long(page * 0x200 + p * 16, 16, b->kind);
					else fx_range(b->hp, b->lp, page * 0x200 + p * 16, 16);
				}
		cps2_pal_dirty[page] &= ~d;
	}
	if (whole && p0 + n < 32 && page >= 2) cps2_pal_dirty[page] |= cps2_pal_bits(p0 + n, 31);   /* (the BG pages' rest) */
	if (whole && page == 0 && p0 == 17 && p0 + n < 32) cps2_pal_dirty[0] |= cps2_pal_bits(p0 + n, 31);
}
#define FX_S2 0
#define FX_F3 1
#define FX_SP 2
static void fx_apply(struct fx_tabs *b, unsigned g, const uint8_t *t)
{
	uint8_t *at = fx_at[g];
	unsigned whole = 0;
	fx_u32 *a = (fx_u32 *)at;
	const fx_u32 *w = (const fx_u32 *)t;
	if ((a[0] ^ w[0]) | (a[1] ^ w[1]) | (a[2] ^ w[2]) | (a[3] ^ w[3])) {
		whole = 1;
		a[0] = w[0]; a[1] = w[1]; a[2] = w[2]; a[3] = w[3];
	}
	if (g == FX_S2) fx_pages(b, t, 2, 0, bga->layer[0].npal, whole);
	else if (g == FX_F3) { fx_pages(b, t, 0, 17, bga->nfront, whole); fx_pages(b, t, 3, 0, bga->layer[1].npal, whole); }
	else { fx_pages(b, t, 0, 0, 17, whole); fx_pages(b, t, 1, 0, 16, whole); }
}
static void screen_fx(void)
{
	static uint8_t on, bright_on, last[16] __attribute__((aligned(2)));       /* (half: a brightness step's sprites still to do; last: the
	                                                     * BG's channel table as last applied) */
	static uint8_t am, al, pend, bg2;                  /* (the flash's mode / level as last applied; pend: look again
	                                                     * next frame; bg2: a flash step's front pieces and BG2 still
	                                                     * to do) */
	unsigned written = (on && cps2_pal_written) || pal_held;   /* (a palette made again under an effect; held: into
	                                                     * the copy only, pal_put) */
	cps2_pal_written = 0; pal_held = 0;
	if (!fx_changed && !fx_half && !written && !pend && !bg2) return;
	unsigned changed = fx_changed;
	fx_changed = 0;
	unsigned all = fx_bright != 15 || bright_on;         /* (the brightness: every palette; the flash alone: BG1 / BG2) */
	bright_on = fx_bright != 15;
	on = bright_on || fx_mode;
	uint8_t t[16] __attribute__((aligned(2)));
	struct fx_tabs tb;                                   /* (on the stack: the work RAM is nearly full) */
	tb.t = 0;
	/* (a brightness step over two frames: its level moves every second frame, a step's two halves alike to the eye) */
	if (fx_half && !written && (!changed || !all)) {      /* (before a flash's change: that one next frame) */
		fx_half = 0;
		if (changed) pend = 1;
		fx_channel(t, 0);
		fx_apply(&tb, FX_SP, t);                       /* the sprites, the HUD's (8-15), P3's (16); scroll1's: the
		                                                * font (0), the HUD (8-15) */
		return;
	}
	/* the flash alone: a step when its level has moved a CPS step (4 of the SNES's 31 added and halved, 2
	 * subtracted: a channel's 4 bits change no oftener) or its mode changed, a level held applied when it stops
	 * moving; a step over two frames (BG1, then the front pieces and BG2 from the same table). (The flash at the
	 * last area's end moves its level every frame for ~250 frames: BG1 / BG2 each frame was 400 per mille.) */
	if (!all && !written) {
		if (bg2) {
			bg2 = 0; pend = 1;
			fx_apply(&tb, FX_F3, last);                /* the BG's front pieces (sprite palettes 17 on), scroll3 (BG2) */
			return;
		}
		pend = 0;
		unsigned lv = fx_level, d = lv > al ? lv - al : al - lv;
		if (fx_mode == am && (!d || (changed && d < (fx_mode == 0x43 ? 4u : 2u)))) { pend = d != 0; return; }
		am = fx_mode; al = (uint8_t)lv;
		fx_channel(t, 1);
		unsigned same = 1;
		for (unsigned c = 0; c < 16; c++) if (t[c] != last[c]) { same = 0; last[c] = t[c]; }
		if (same) return;
		fx_apply(&tb, FX_S2, t);                       /* scroll2 (BG1) */
		bg2 = 1;
		return;
	}
	bg2 = 0; pend = 0; am = fx_mode; al = fx_level;
	fx_channel(t, 1);
	for (unsigned c = 0; c < 16; c++) last[c] = t[c];
	fx_apply(&tb, FX_F3, t);
	fx_apply(&tb, FX_S2, t);
	if (!all) { fx_half = 0; return; }
	if (!written && !fx_mode) { fx_half = 1; return; }     /* (the sprites' half next frame) */
	fx_half = 0;
	uint8_t t0[16] __attribute__((aligned(2)));
	fx_channel(t0, 0);
	fx_apply(&tb, FX_SP, t0);
}
void scene_frame_wait(void);
/* $C0:1311: an area's fade-out, the picture held (the SNES's loop runs no task): the brightness down by $1E20 a frame
 * to 0 */
static void fade_out(void)
{
	while (r8(0x1e21)) {
		scene_frame_wait();
		bright_down();
		screen_fx();
	}
}

/* The round's title: the SNES's event task writes it straight to VRAM after a vertical blank ($C0:D289: 8 x 2
 * tiles $3CC0 / $3CD0 at $5D8B, the number's 2 x 2 from $C0:3EEB at $5D93) and blanks 64 words from $5D8B when it
 * goes ($C0:D302); here from the event task's resume point (game/engine/event.c: $D2EA while shown). */
static void round_title(void)
{
	static int shown;
	int on = 0;
	if (r8(0x0426))
		for (unsigned i = 0; i < 36; i++) {
			unsigned b = 0x22 + i * 6;
			if (r16(b) == 0xd2ea && r8(b + 2) == 0xc0) { on = 1; break; }
		}
	if (on == shown) return;
	shown = on;
	bg3_title_on = on;                                  /* (1:1: bg3_layout_check, after this) */
	if (on) {
		for (unsigned k = 0; k < 8; k++) { bg3_put(0x18b + k, 0x3cc0 + k); bg3_put(0x1ab + k, 0x3cd0 + k); }
		unsigned n = (cart8(0xc03eeb + r8(0x0426)) | 0x3c00) & 0xFFFF;
		bg3_put(0x193, n); bg3_put(0x194, n + 1); bg3_put(0x1b3, n + 0x10); bg3_put(0x1b4, n + 0x11);
	} else
		for (unsigned k = 0; k < 64; k++) bg3_put(0x18b + k, 0);
}

/* the frame's BG3: the queues the SNES main loop sends ($1E4A, $1E50, $1E53, in its order), the round title; then
 * the layout (last: a text's first cells are moved to scroll1 before a frame draws them widened) */
static void events(void)
{
	bg3_palettes();
	bg3_queue(0x1e4a, 0);
	bg3_queue(0x1e50, 2);
	bg3_queue(0x1e53, 1);
	round_title();
	bg3_layout_check();
	bg_patch_take();                                 /* the scenery's BG patch ($C0:BE9C) */
}

void text_clear(void)
{
	for (int row = 0; row < 32; row++) text(0, row, "                                                ");
	s1_bars = 0;                                         /* (play_bands' black rows: gone) */
#ifdef PROF_BENCH
	for (unsigned k = 0; k < sizeof hud_last / sizeof hud_last[0]; k++) hud_last[k] = 0xffff;   /* (the old text HUD) */
#endif
}
static void text_restore(void) { text_clear(); bg3_redraw(); }
void frame_wait(void)                                    /* a frame with nothing drawn (sprites off) */
{
	bg3_bank_layout[0] = bg3_bank_layout[1] = 0;        /* (the HUD block is overwritten: both banks again) */
	tail_layout = 0;                                    /* (the next play list: no tail to mix with) */
	uint32_t w = vbl;
	while (vbl == w) ;
	watchdog();
	cps2_sprites_begin();
	cps2_sprites_end();
}

/* the cutscenes (scene.c: the SNES shell's, $1F00 = $20-$22 after stages 1-3, $23 the last scene, $30 the ending) */
void cutscene(unsigned req);
/* the continues of this game (continue_screen: every player's GO counts one), for the ending's length: a byte of
 * the game's work RAM the SNES game leaves unused (work RAM's statics are full) */
#define CONTINUES 0x1549
void scene_frame_wait(void) { uint32_t w = vbl; while (vbl == w) ; watchdog(); }
unsigned pad_snes(int p)                                 /* player 0 / 1's SNES pad word (Start $1000) */
{
	unsigned in0 = in0_read(), in2 = ~in2_read();
	return p ? pad_bits(in0 >> 8) | (in2 & 0x200 ? 0x1000 : 0) : pad_bits(in0 & 0xff) | (in2 & 0x100 ? 0x1000 : 0);
}
void scene_no_split(void) { split_line_next = -1; strip_off(); }   /* (scene.c: no raster split while a scene plays) */
static void scene_after(void)                            /* the game's screen again after a scene */
{
	cps2_video_init();
	font_init();
	bg_pal_seen = 0x100;
	bg3_pal_load = 0x100;
	spr_pal_reset = 1;
	static const uint16_t black = 0xF000;                /* (a scene's gradient takes pen 0 of sprite palettes 8-31;
	                                                      * bg3_palettes rewrites palette 8 only when the HUD's change:
	                                                      * play_bands' black) */
	cps2_palette(0, 8 * 16, &black, 1);
	text_restore();
}
void screen_after(void)                                  /* (arcade.c: after a shell screen, as after a scene) */
{
	scene_after();
	for (unsigned k = 0; k < 32; k++) bg3_pal_seen[k] = 0xffff;
	bg3_bank_layout[0] = bg3_bank_layout[1] = 0;
	tail_layout = 0;
}
void screen_after_inplace(void)                          /* (arcade.c: after the continue screen over the play, its work
                                                          * RAM put back: the area's layers drawn again where they were) */
{
	screen_after();
	bg_invalidate();
}

/* The shell's screens (the attract, the select, the continue, GAME OVER, the test menu) are the arcade shell's:
 * game/cps2/arcade.c (M4). */
static uint8_t play_end;                                     /* the game (or the demo) is over: the attract again */

/* The game's end ($C0:0177, the next area $48 on): the last scene ($1F00 = $23), the music off, the ending ($30;
 * docs/endings.md). Its inputs: the route $1F74 as the stage data left it; the character $1F75 as $C0:1340 left it at
 * the last area's end (flow.c area_end: the character of the player who last fought an enemy, $0453: P1 or P2,
 * never P3, whose slot is past the $0700 its writers take), else P1's,
 * P2's or P3's; the difficulty $1F11 by the rule, the total continues picking the length: none the Expert
 * path (both pages, END, no "next level" line), one Normal's (the character's page), more Easy's (the
 * congratulations only). Then the title. */
static void ending(void)
{
	for (unsigned a = 7 * 32; a < 25 * 32; a++) bg3_put(a, 0);
#ifndef NO_SCENES
	cutscene(0x23);
	snd_command(0x04, 0);
	if (!r8(0x1f75))                                      /* (none fought: the first player still in) */
		w8(0x1f75, r8(0x0500) & 1 ? r8(0x0501) & 0x3f : r8(0x0600) & 1 ? r8(0x0601) & 0x3f
			: p3_game() && r8(P3_IN) ? r8(P3_CHAR) : r8(0x1f15));
	w8(0x1f11, r8(CONTINUES) == 0 ? 3 : r8(CONTINUES) == 1 ? 1 : 0);
	cutscene(0x30);
	scene_after();
#endif
}

/* (the speed pass 8) The rest of an area's first picture in the black, after the layout (bg3_layout_check): the
 * 1:1 texts' cells it left to write (bg3_s1_flush: all 114 after a layout, ~70 per mille of the first frame in 3P,
 * ~260 in 2P), written now in the black (the brightness 0: every palette black) where the first frame's bg3_sprites
 * wrote them; a cell that changes again on the way is marked again (bg3_show) and written in its frame as before. And
 * the task table's ports looked up (tasks_prewarm, a memo). A_BLACK_C: as before */
static void area_black(void)
{
#ifndef A_BLACK_C
	if (!fx_bright) bg3_s1_flush();
	tasks_prewarm();
#endif
	fx_stage_plan();                                   /* (the first frame's step, if it has one, in the idle time) */
}
/* the main loop left ($C0:130E): the area's end ($1340), the shell's next step ($010E), the next area's start */
static void area_change(void)
{
	area_end();
	unsigned next = flow_next();
	if (next != FLOW_NEXT_AREA) { screen_bright(0xff); screen_fx(); screen_fx(); }   /* (the shell's screens at full brightness;
	                                                     * the next area stays black until it fades in) */
again:
	switch (next) {
	case FLOW_NEXT_AREA: break;
	case FLOW_STAGE_CLEAR:                                /* the next stage ($1F03 set by flow_next) after the cutscene
	                                                     * between stages ($1F00 = $20-$22, scene.c).
	                                                     * The SNES's shell redraws the screen there: BG3's middle
	                                                     * rows (a scene list's texts) go; the HUD's rows stay */
		for (unsigned a = 7 * 32; a < 25 * 32; a++) bg3_put(a, 0);
#ifndef NO_SCENES
		{
			unsigned old = r8(0x0000);                  /* (flow_next: the area left) */
			cutscene(old == 0x03 ? 0x20 : old == 0x12 ? 0x21 : 0x22);
			scene_after();
		}
#endif
		break;
	case FLOW_CONTINUE:                                   /* nobody plays on at an area's end: the SNES's continue screen
	                                                     * (one human) or the HUD's counts (two or three), then the
	                                                     * next area for whoever continues, else the game is over */
		if (!arcade_demo && (next = (unsigned)arcade_continue_restart()) != FLOW_CONTINUE) goto again;
		play_end = 1;
		return;
	case FLOW_ENDING:                                     /* the last stage cleared: the ending, then the game is over
	                                                     * (the initials entry, the attract) */
		ending();
		play_end = 1;
		return;
	default:                                              /* (the title: the game is over) */
		play_end = 1;
		return;
	}
	game_stage_start();
	arcade_area_started();                               /* (two or three humans out as the last area ended: counting) */
	screen_bright(r8(0x1e21));                           /* (black: the area's fade-in) */
	screen_fx(); screen_fx();                            /* (both halves at once) */
	bg_area_start();
	/* The area's first picture made here, in the black (its palettes at the brightness, 0: pal_put / screen_fx), not
	 * in its first frame: after a scene that frame laid BG3 out again (scene_after: bg3_redraw, ~640,000 cycles),
	 * made every palette and streamed both layers whole: 5 vertical blanks long, the curtain, the fade-in and the
	 * round title 4 frames behind the SNES's (Mesen s20: none of its frames is long there) */
	sprite_palettes();
	bg_draw();
	bg3_palettes();
	bg3_layout_check();
	screen_fx();
	area_black();
}

/* a game's (or the demo's) start: the engine's work RAM and options as at power-on, the shell's players, the first
 * area */
static void game_begin(void)
{
	for (unsigned i = 0; i < RAM_SIZE; i++) ram[i] = 0;
	/* the colour math off at a game's start, as at power-on (screen_flash turns it off only at the end of its count,
	 * $042E, now 0): the last area's end flash ($2A, the panel's explosion) is still on when the area ends (fade_out
	 * runs no game_frame), and the next game (or the demo) after the ending had it on: BG1 / BG2 washed out all game
	 * (CGADSUB $43, white added and halved, level $1D), and no fade step staged (fx_stage_plan: none under it) */
	screen_math(0, 0xe0);
	game_options();
	w8(0x1e20, 8);                                       /* the fades' step, as the SNES's shell leaves it */
	for (unsigned i = 0; i < 32; i++) w16(0x1800 + 2 * i, cart16(0xc35cc2 + 2 * i));   /* the BG3 palettes: the
	                                                     game's load script $C3:43A5 (CGRAM 0-31 and its copy) */
	for (unsigned a = 0; a < 2048; a++) bg3_put(a, 0);  /* (no HUD left from the last game) */
#ifdef START_AREA
	w8(0x1f03, START_AREA);                              /* a debug start (not in the default build) */
#endif
#ifdef TEST_SCENE
	cutscene(TEST_SCENE);                                /* a debug build only: a scene at once ($20-$22) */
	scene_after();
#endif
#ifdef TEST_ENDING
	/* a debug build only: the ending at once with chosen inputs, TEST_ENDING = continues << 8 | route << 4 |
	 * character (e.g. 0x102: one continue, SHIP, Haggar) */
	w8(CONTINUES, TEST_ENDING >> 8 & 15);
	w8(0x1f74, TEST_ENDING >> 4 & 15);
	w8(0x1f75, TEST_ENDING & 15);
	ending();
	game_options();
#endif
#if !defined(PROF_BENCH)
	arcade_players();
#endif
	game_stage_start();
	bg_area_start();
#ifndef G_BLACK_C
	/* (the speed pass 8) the first picture in the black, as area_change makes it: the game's first frame laid BG3 out
	 * (screen_after's bg3_redraw: ~2 blanks), made every palette and streamed both layers whole (~4.4 blanks in all) */
	screen_bright(r8(0x1e21));
	screen_fx(); screen_fx();
	sprite_palettes();
	bg_draw();
	bg3_palettes();
	bg3_layout_check();
	screen_fx();
	area_black();
#endif
	BG_MISS = 0;
	play_end = 0;
}

static uint32_t f, idle_max;                             /* frames of play, the idle count of an empty frame */
/* (the speed pass 8) the idle time's fade staging, a palette at a time until the blank (a call of its own: in play's
 * loop its pointer took a register from play's own code, ~2 per mille a frame) */
static uint32_t __attribute__((noinline)) fx_stage_wait(uint32_t last)
{
	uint32_t n = 0;
	while (vbl == last && fx_stage_any) { fx_stage_one(); n += FX_STAGE_IDLE; }
	return n;
}
#ifdef GF_TRACE
/* a compare build (the speed pass's A/B checks, tools/cps2/mame_play.lua GF_EVERY): the play frame whose work is
 * done and whether the next one's is under way, so two builds' RAM and pictures are compared at the same game frame
 * (their MAME frames drift as one overruns where the other does not). The game runs a frame every two vertical
 * blanks here: each frame's work (its scroll1 writes, which show at once, the sprites and scroll values latched at
 * the next blank) done a whole frame before the one shown, so the picture with GF_FRAME = k is frame k's in any build
 * (the meter means nothing in these builds) */
#define GF_FRAME (*(volatile uint32_t *)0xFFF8F8)
#define GF_BUSY (*(volatile uint16_t *)0xFFF8FC)
#endif
static void play(int demo)
{
	uint32_t last = vbl;
	for (;;) {
		volatile uint32_t idle = 0;
		while (vbl == last) {
			if (fx_stage_any) idle += fx_stage_wait(last);   /* (a fade's next step ahead: the meter's idle counts it
			                                                * as the turns it took) */
			else idle++;
		}
		uint32_t now = vbl;
		if (now - last > 1 && f > 60) METER.dropped += (uint16_t)(now - last - 1);
		last = now;
		f++;
		watchdog();
		bg_patch_vblank();                               /* (in the vertical blank: a patch's columns) */
		if (f <= 30) { if (idle > idle_max) idle_max = idle; continue; }
		uint16_t load = 0;
		if (idle < idle_max) {                         /* (the quotient under 1000: DIVU.W, not libgcc's divide) */
			uint32_t v = idle * 1000;
			if (idle_max <= 0xffff) __asm__("divu.w %1,%0" : "+d"(v) : "d"((uint16_t)idle_max) : "cc");
			else v /= idle_max;
			load = (uint16_t)(1000 - (uint16_t)v);
		}
#ifdef GF_TRACE
		GF_BUSY = 1;
#endif
		METER.load = load; METER.frame = now;
		if (f > 120 && load > METER.worst) METER.worst = load;
		cps2_sprites_begin();
#ifdef BOT
		bot_frame();
#endif
		unsigned in0 = in0_read(), in1 = in1_read(), in2 = in2_read();   /* (each once a frame: the bot counts) */
#if defined(PROF_BENCH) && defined(PROF_AT)
		if (f == PROF_AT) prof(0);                     /* the costs in the middle of play (the bot's input) */
#endif
#ifndef PROF_NO_GAME
#ifdef TEST_WEAKEN
		/* a debug build only (as the Mesen recordings' KEEP_ALIVE / WEAKEN_FROM): the enemies at 1, P1 refilled */
		for (unsigned b = 0x0700; b <= 0x0a00; b += 0x100) if ((r8(b) & 1) && r16(b + 0x58) > 1) w16(b + 0x58, 1);
		if ((r8(0x0500) & 1) && r16(0x0558) && r16(0x0558) < 0x47) w16(0x0558, 0x47);
#endif
		unsigned st2 = ~in2;                               /* Start 1-3 (bits 8-10, active low): the SNES Start */
		uint16_t pads[3] = { (uint16_t)(pad_bits(in0 & 0xff) | (st2 & 0x100 ? 0x1000 : 0)),
			(uint16_t)(pad_bits(in0 >> 8) | (st2 & 0x200 ? 0x1000 : 0)),
			(uint16_t)(pad_bits(in1 & 0xff) | (st2 & 0x400 ? 0x1000 : 0)) };
#if !defined(PROF_BENCH)
		if (arcade_game_frame(in0, in1, in2, pads)) { cps2_sprites_end(); return; }   /* (the demo's end) */
#endif
		w8(SPRITE_QUEUE, 0);                             /* (the SNES main loop's pass sends its queue: sprite_queue_note) */
#ifdef SHOT
		int st = 0;
		if (!(SHOT_CTL & 1)) st =
#else
		int st =
#endif
		game_frame(pads[0], pads[1], pads[2]);          /* FF3's main loop and its tasks */
#else
		(void)in1; (void)in2;
		int st = 0;
#endif
		/* the list bottom to top (the last entry is on top): the objects far to near, the BGs' front pixels (BG2's,
		 * then BG1's), the HUD, the black bands (play_bands) */
		cps2_obj_end -= 4 * BANDS_MAX;                     /* (the bands' entries kept: they come last) */
		bg_front_under();
		draw_objects();
		bg3_sprites();
		cps2_obj_end += 4 * BANDS_MAX;
		play_bands();
		tail_end();
		cps2_sprites_end();
#ifndef PROF_NO_PRESENT
		sprite_palettes();
		bg_draw();
		/* (the HUD is FF3's own now: BG3, events()) */
		events();
		screen_fx();                                     /* (the brightness, the screen flash: over the palettes) */
		fx_stage_plan();                                 /* (the next frame's step, made in the idle time) */
#endif
		/* the continue (arcade.c arcade_play_check): a human's last life gone in a game with one human (alone or with
		 * CPU partners): the SNES's continue screen over the play, who continues drops back in where they fell; two
		 * or three humans: their counts in the HUD, the play going on with nobody in it ($C0:12F7's $0406 = $FF
		 * cleared) and an area's end held while only counting humans are left; none left: GAME OVER */
		if (demo) { if ((st & GAME_AREA_OVER) && r8(0x0406) == 0xff) return; }
		else {
			int a = arcade_play_check((st & GAME_AREA_OVER) != 0);
			if (a < 0) return;
			if (a & 1) { if (r8(0x0406) == 0xff) w8(0x0406, 0); st &= ~GAME_AREA_OVER; }
			if (a) last = vbl;
		}
		/* the slow motion ($C0:12BF: LDX #4 ... DEX / BPL, five more frames): a step every 6 frames, as the SNES */
		if (st & GAME_SLOW) { uint32_t w = vbl + 5; while ((int32_t)(vbl - w) < 0) ; last = vbl; }
		if (st & GAME_AREA_OVER) {
			if (demo) return;                            /* (the demo ends with its area) */
			fade_out();
			area_change();
			if (play_end) return;
			last = vbl;
		}
#if !LOAD_METER
		if (0)                                         /* (a release: no LOAD line, LOAD_METER above) */
#endif
#ifdef SHOT
		if (0)
#endif
		if (!(f & 15)) { text(2, 26, "LOAD"); dec3(7, 26, load / 10); hex_digits(12, 26, METER.np_pc, 6); }
#ifdef GF_TRACE
		{ uint32_t w = vbl; while (vbl == w) ; last = vbl; }
		GF_FRAME = f; GF_BUSY = 0;
#endif
	}
}

int main(void)
{
	cps2_video_init();
	font_init();
	snd_init();                                          /* (the Z80 released first: the EEPROM's port keeps it so) */
	for (unsigned i = 0; i < RAM_SIZE; i++) ram[i] = 0;
	__asm__ volatile("move.w #0x2000, %sr");
	METER.worst = 0; METER.dropped = 0; METER.np_count = 0; METER.np_pc = 0;
	for (unsigned k = 0; k < sizeof(struct draw_miss) / 2; k++) ((volatile uint16_t *)&DRAW_MISS)[k] = 0;
	(*(volatile uint16_t *)0xFFF8D6) = 0;                /* (the scenery patches taken: bg_patch_take) */
#ifdef MATCH_TEST
	{   /* (a test build: chr.c's command matcher, its asm against its C; the meter's np fields: misses, trials) */
		extern void match_test(void);
		match_test();
		uint16_t miss = *(volatile uint16_t *)0xFFF8F6;
		METER.np_pc = miss ? 0xBAD000u | miss : 0; METER.np_count = *(volatile uint16_t *)0xFFF8F4;
	}
#endif
#ifdef FRONT_TEST
	{   /* (a test build: the front pieces against the C as it was; the meter's np fields: misses, checks) */
		front_test();
		front_shift_test();
		uint16_t miss = *(volatile uint16_t *)0xFFF8F6;
		METER.np_pc = miss ? 0xBAD000u | miss : 0; METER.np_count = *(volatile uint16_t *)0xFFF8F4;
	}
#endif
#ifdef FX_TEST
	{   /* (a test build: fx_tables's 68000 against its C; the meter's np fields: misses, checks) */
		fx_test();
		fx_stage_test();
		uint16_t miss = *(volatile uint16_t *)0xFFF8F6;
		METER.np_pc = miss ? 0xBAD000u | miss : 0; METER.np_count = *(volatile uint16_t *)0xFFF8F4;
	}
#endif
#ifdef SPRITE_TEST
	{   /* (a test build: obj_sprite's 68000 against its C; the meter's np fields: misses, checks) */
		sprite_test();
		small_test();
		uint16_t miss = *(volatile uint16_t *)0xFFF8F6;
		METER.np_pc = miss ? 0xBAD000u | miss : 0; METER.np_count = *(volatile uint16_t *)0xFFF8F4;
	}
#endif
#if defined(ANIMBOX_TEST) || defined(FBOX_TEST) || defined(HURT_TEST)
	{   /* (a test build: anim_boxes' / frame_boxes' 68000 against its C; the meter's np fields: misses, checks) */
#ifdef ANIMBOX_TEST
		extern void animbox_test(void);
		animbox_test();
#endif
#ifdef FBOX_TEST
		extern void fbox_test(void);
		fbox_test();
#endif
#ifdef HURT_TEST
		extern void hurt_test(void);
		hurt_test();
#endif
		uint16_t miss = *(volatile uint16_t *)0xFFF8F6;
		METER.np_pc = miss ? 0xBAD000u | miss : 0; METER.np_count = *(volatile uint16_t *)0xFFF8F4;
	}
#endif
#ifdef ORDER_TEST
	{   /* (a test build: draw_order_snes against the SNES's swaps in C; the meter's np fields: misses, trials) */
		order_test();
		uint16_t miss = *(volatile uint16_t *)0xFFF8F6;
		METER.np_pc = miss ? 0xBAD000u | miss : 0; METER.np_count = *(volatile uint16_t *)0xFFF8F4;
	}
#endif
#if defined(PROF_BENCH)
	game_begin();
#if !defined(PROF_AT)
	prof(120);
#endif
	play(0);
	for (;;) watchdog();
#else
	arcade_boot();                                       /* the settings and scores (EEPROM), the power-on notice */
	for (;;) {
		int demo = arcade_attract();                     /* the title, the demo's turn, the scores, the select */
		game_begin();
		play(demo);
		arcade_play_over(demo);                          /* the initials entry after a game */
	}
#endif
}
