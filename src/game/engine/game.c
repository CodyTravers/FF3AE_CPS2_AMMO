/* A frame of FF3 as the SNES runs it ($C0:1239's logic, without the SNES video): the sound effects, the pads,
 * the RNG's churn, the AI's turn, every task in table order through its port, the clock. Shared by the CPS-2
 * program (game/cps2/main.c) and the host runner (tools/harness/game_host.c). */
#include "game.h"
#include "hud.h"
#include "p3.h"
#include "anim.h"
#include "camera.h"
#include "chr.h"
#include "frame.h"
#include "hit.h"
#include "mem.h"
#include "script.h"
#include "small.h"
#include "seq.h"
#include "event.h"
#include "scenery.h"
#include "join.h"
#include "spawn.h"
#include "stage.h"

TaskFn task_of(uint32_t pc)
{
	switch (pc) {
	case 0xc07519: case 0xc07530: case 0xc07550: case 0xc0757c: case 0xc07588: case 0xc07597: case 0xc075a4:
	case 0xc075b5: case 0xc075c3: case 0xc075d7: case 0xc07605: case 0xc07504:
		return anim_ctl_task;
	case 0xc07b14: case 0xc07b20: case 0xc07d0f: case 0xc0814a: case 0xc08bcd: case 0xc097bc: case 0xc07aea:
		return anim_script_task;
	case 0xc04e9f: case 0xc04eae: case 0xc04ee8: case 0xc04ef6: case 0xc04f4a: case 0xc04f58: case 0xc04f82:
	case 0xc04fb5: case 0xc04ffa: case 0xc0500a: case 0xc0505d: case 0xc050cc: case 0xc04e7e:
		return chr_task;
	case 0xc0c135: case 0xc0c27e: case 0xc0c123: return hit_task;
	case 0xc0adc7: case 0xc0ad96: return camera_task;
	case 0xc06f70: case 0xc06fc3: case 0xc071f6: case 0xc07398: case 0xc073a9: case 0xc06f63: return spawn_task;
	case 0xc0c869: case 0xc0c9b3: return small_task;
	case 0xc0bbcc: case 0xc0bc33: case 0xc0bc47: case 0xc0bcc2: return scenery_task;
	case 0xc0ba9f: case 0xc0bb7d: case 0xc0bbc9: return bg_anim_task;
	case 0xc0b3aa: case 0xc0b4a6: case 0xc0b4e4: case 0xc0b5b1: case 0xc0b5d0: case 0xc0b609: case 0xc0b65a: case 0xc0b69b: case 0xc0b819:
	case 0xc0b849: case 0xc0b9bd: case 0xc0ba0a: case 0xc0b93c:
		return seq_task;
	case 0xc0d02f: case 0xc0d03b: case 0xc0d0ad: case 0xc0d0c3: case 0xc0d0f7: case 0xc0d119: case 0xc0d1cc: case 0xc0d2ea:
	case 0xc0d31f: case 0xc0d394: case 0xc0d398: case 0xc0d39c: case 0xc0d49a:
	case 0xc0d5cf:
		return event_task;
	case 0xc069ff: case 0xc06a1a: case 0xc06b84: case 0xc06b8d: case 0xc06c52: case 0xc06cf1: case 0xc06d12:
	case 0xc06a82: case 0xc06a95: case 0xc06aa3: case 0xc06ac7: case 0xc06b46: case 0xc06bd8: case 0xc06c3a:
	case 0xc06d35: case 0xc06d48: case 0xc069d3: case 0xc06a31: case 0xc06d07:
		return join_task;
	default: return 0;
	}
}

#if defined(__m68k__)
/* the port of a resume point, cached (task_of is a long compare chain; ~70 slices a frame; 128 entries: each task's own
 * entry keeps its last one too, tasks_from, so this sees only the changes; the speed pass 3 took 1 KB of it) */
static uint32_t tc_pc[128];
static TaskFn tc_fn[128];
static TaskFn task_fn(uint32_t pc)
{
	unsigned h = (pc ^ (pc >> 8)) & 127;
	if (tc_pc[h] != pc) { tc_pc[h] = pc; tc_fn[h] = task_of(pc); }
	return tc_fn[h];
}

/* one slice of task i (its entry's resume point and its port) */
static void task_slice(unsigned i)
{
	unsigned b = 0x22 + i * 6;                    /* even */
	unsigned lo = r16e(b), bank = r8(b + 2);
	if (!(lo | bank)) return;                      /* an empty entry */
	uint32_t pc = lo | (uint32_t)bank << 16;
	TaskFn fn = task_fn(pc);
	if (!fn) return;
	w16e(0x0020, i * 6);
	uint32_t y = fn(pc);
	if (!y) { w16e(b, 0); w16e(b + 2, 0); w16e(b + 4, 0); return; }   /* the task ended */
	w16e(b, y);
	w8(b + 2, y >> 16);
}

void prof_slice(unsigned i) { extern void *game_np_buf[5]; if (__builtin_setjmp(game_np_buf)) return; task_slice(i); }
/* the 68000: one guard a frame (a slice that reaches a path not ported is dropped, the next task runs) */
void *game_np_buf[5];
/* the slices from the entry at offset off (i * 6) on: its own function, so its locals stay in registers (setjmp's
 * caller keeps them in memory); the entries, the cache and the offset walked by pointer and step, not by index */
static struct { uint32_t pc; TaskFn fn; } last[36];   /* most tasks resume where they did last frame */
/* (the speed pass 8) the entries' ports looked up at an area's start (game_stage_start's new table), in the black
 * before its first frame: that frame's slices found in last[] (each a miss there, ~45 per mille of an area's first
 * frame). A memo only: the slices run as before */
void tasks_prewarm(void)
{
#if !defined(TASKS_C) && !defined(PREWARM_C)
	for (unsigned i = 0; i < 36; i++) {
		unsigned b = 0x22 + i * 6;
		uint32_t pc = r16e(b) | (uint32_t)r8(b + 2) << 16;
		if (!pc || pc == last[i].pc) continue;
		last[i].pc = pc;
		last[i].fn = task_fn(pc);
	}
#endif
}
static void __attribute__((noinline)) tasks_from(unsigned off)
{
	typedef uint32_t __attribute__((may_alias)) u32a;
	typedef uint16_t __attribute__((may_alias)) u16a;
#if defined(__mc68000__) && !defined(TASKS_C)
	/* the 68000 (the speed pass 3: the loop in C cost ~230 cycles an entry, ~40 per mille a frame): the entries walked
	 * in registers kept across the calls (d6-d7 / a4-a5: the callee's to keep under build_game.sh's -fcall-used flags,
	 * the speed pass 5; not a6, the frame pointer's: an experiment with it pinned had GCC spill over the return
	 * address); an entry whose resume point is not the one cached leaves the loop for task_fn in C, then the loop
	 * goes on from it */
	if (off >= 36 * 6) return;                         /* (the guard's restart after the last entry: none left) */
	{
		register uint8_t *e asm("a4") = &ram[0x22 + off];
		register void *c asm("a5") = &last[(uint16_t)off / 6u];
		register unsigned o asm("d6") = off;
		register uint32_t mask asm("d7") = 0xffff00ffu;
		for (;;) {
			register uint32_t pc asm("d0");             /* (the outputs in d0 / d1: the calls clobber d0-d5 / a0-a3) */
			register unsigned miss asm("d1");
			__asm__ volatile(
				"1:	move.l (%[e]),%%d0\n"
				"	and.l %[mask],%%d0\n"
				"	beq.s 5f\n"                       /* (an empty entry) */
				"	swap %%d0\n"                      /* (the resume point: the long's halves swapped, +3 the bank) */
				"	cmp.l (%[c]),%%d0\n"
				"	bne.s 6f\n"
				"	move.l 4(%[c]),%%d1\n"
				"	beq.s 5f\n"                       /* (no port) */
				"	move.l %%d1,%%a0\n"
				"	move.w %[o],%[r20]\n"             /* ($0020: the entry; the guard's restart point too) */
				"	move.l %%d0,-(%%sp)\n"
				"	jsr (%%a0)\n"
				"	addq.l #4,%%sp\n"
				"	tst.l %%d0\n"
				"	beq.s 7f\n"
				"	move.w %%d0,(%[e])\n"
				"	swap %%d0\n"
				"	move.b %%d0,3(%[e])\n"           /* (w8(entry + 2): the XOR layout's byte) */
				"5:	addq.w #6,%[o]\n"
				"	addq.l #6,%[e]\n"
				"	addq.l #8,%[c]\n"
				"	cmp.w #216,%[o]\n"
				"	blo.s 1b\n"
				"	moveq #0,%[m]\n"
				"	bra.s 9f\n"
				"7:	clr.l (%[e])\n"                   /* (the task ended) */
				"	clr.w 4(%[e])\n"
				"	bra.s 5b\n"
				"6:	move.l %%d0,%[pc]\n"
				"	moveq #1,%[m]\n"
				"9:\n"
				: [e] "+a"(e), [c] "+a"(c), [o] "+d"(o), [pc] "=&d"(pc), [m] "=&d"(miss),
				  [r20] "+m"(*(uint16_t *)&ram[0x0020])
				: [mask] "d"(mask)
				: "d2", "d3", "d4", "d5", "a0", "a1", "a2", "a3", "cc", "memory");   /* (the callee's to clobber here) */
			if (!miss) return;
			typeof(last[0]) *cc = c;
			cc->pc = pc;
			cc->fn = task_fn(pc);
		}
	}
#endif
	uint8_t *e = &ram[0x22 + off];
	for (__typeof__(last[0]) *c = &last[(uint16_t)off / 6u]; off < 36 * 6; off += 6, e += 6, c++) {
		/* the entry's first two words in one read (even: native words); +2's low byte (at +3) is the bank, so the
		 * masked long's halves swapped are the resume point */
		uint32_t v = *(const u32a *)e & 0xffff00ffu;
		if (!v) continue;
		uint32_t pc = v << 16 | v >> 16;           /* (the 68000's swap) */
		TaskFn fn = c->fn;
		if (pc != c->pc) { fn = task_fn(pc); c->pc = pc; c->fn = fn; }
		if (!fn) continue;
		*(u16a *)&ram[0x0020] = (uint16_t)off;      /* (also the guard's restart point: only this loop writes $0020) */
		uint32_t y = fn(pc);
		if (!y) { *(u32a *)e = 0; *(u16a *)(e + 4) = 0; continue; }
		*(u16a *)e = (uint16_t)y;
		e[3] = (uint8_t)(y >> 16);                 /* (w8(entry + 2): the XOR layout's byte) */
	}
}
void run_tasks(void)
{
	/* (a slice that stopped: the loop goes on after it; $0020 holds its entry, written before each slice) */
	if (__builtin_setjmp(game_np_buf)) { tasks_from(r16e(0x0020) + 6u); return; }
	tasks_from(0);
}
#else
void tasks_prewarm(void) { }
void run_tasks(void)
{
	for (unsigned i = 0; i < 36; i++) {
		unsigned b = 0x22 + i * 6;
		uint32_t pc = r16(b) | (uint32_t)r8(b + 2) << 16;
		TaskFn fn = task_of(pc);
		if (!fn) continue;
		w16(0x0020, i * 6);
		uint32_t y;
		if (!run_slice(fn, pc, &y)) continue;
		if (!y) { w16(b, 0); w16(b + 2, 0); w16(b + 4, 0); continue; }
		w16(b, y);
		w8(b + 2, y >> 16);
	}
}
#endif

void game_options(void)
{
	static const uint8_t opt[0x60] = {
		[0x03] = 1, [0x0c] = 1, [0x11] = 1, [0x13] = 1, [0x15] = 1, [0x16] = 4,
		[0x19] = 0x40, [0x1b] = 0x80, [0x1c] = 0x80, [0x1e] = 0x30,
		[0x21] = 0x40, [0x23] = 0x80, [0x24] = 0x80, [0x26] = 0x30,
		[0x28] = 5, [0x29] = 5, [0x2a] = 0x47, [0x2c] = 0x47,
		[0x58] = 5 };                             /* $1F58: the credits (joins, continues), 5 as the recordings */
	for (unsigned i = 0; i < 0x60; i++) w8(0x1f00 + i, opt[i]);
}

void game_stage_start(void)
{
	stage_load();
	unsigned x = 0, y = 0;                    /* $C0:EBA5: the task table from $C0:1138, the rest cleared */
	for (;;) {
		unsigned w = cart16(0xc01138 + y);
		if (w == 0xffff) break;
		w16(0x22 + x, w); w16(0x24 + x, cart16(0xc0113a + y)); w16(0x26 + x, cart16(0xc0113c + y));
		x += 6; y += 6;
	}
	for (; x < 0xd8; x += 6) { w16(0x22 + x, 0); w16(0x24 + x, 0); w16(0x26 + x, 0); }
#if ARCADE_3P
	if (p3_game()) {                          /* P3's tasks in the table's last three entries (as a player's) */
		static const uint16_t pc[3] = { 0x4e7e, 0x7504, 0x7aea };
		for (unsigned k = 0; k < 3; k++) {
			x = 0xd8 - 18 + 6 * k;
			w16(0x22 + x, pc[k]); w16(0x24 + x, 0x00c0); w16(0x26 + x, P3 >> 8);
		}
	}
#endif
	w8(0x0402, 0); w8(0x0415, 0x6d); w8(0x1e69, 0x6d); w8(0x0416, 0x6f); w8(0x0417, 0x12); w8(0x0418, 0xd1);
	w8(0x0476, 0);                            /* $C0:3071 */
	w8(0x1e21, 0);                            /* $C0:1236: the screen's brightness from black (bright_step) */
}

/* $C0:E3F3: the brightness ($1E21, INIDISP's from its top four bits in the NMI) up by $1E20 a frame to $FF: the
 * area's fade-in. The platform shows it (screen_bright: weak default nothing). */
__attribute__((weak)) void screen_bright(unsigned level) { (void)level; }
static void bright_step(void)
{
	unsigned a = r8(0x1e21) + r8(0x1e20);
	w8(0x1e21, a > 0xff ? 0xff : a);
	screen_bright(r8(0x1e21));
}

/* $C0:2818: the screen flash (anim op $42: $0428 frames, $042A one dark step after): while $0428 counts down, on
 * every frame with its low bits 3 the colour math adds white at half (CGADSUB $43: BG1, BG2, halved; COLDATA 31) when
 * bit 2 is set, else subtracts 15 (CGADSUB $83); $042E the fixed colour's intensity | $E0, one less each frame, at 0
 * the colour math off. The platform does the colour math (screen_math: weak default nothing). */
__attribute__((weak)) void screen_math(unsigned cgadsub, unsigned coldata) { (void)cgadsub; (void)coldata; }
void bright_down(void)
{
	unsigned a = r8(0x1e21), d = r8(0x1e20);
	w8(0x1e21, a < d ? 0 : a - d);
	screen_bright(r8(0x1e21));
}
static void screen_flash(void)
{
	unsigned n = r16(0x0428);
	if (n) {
		n = (n - 1) & 0xFFFF;
		w16(0x0428, n);
		if ((n & 3) == 3) {
			if (n & 4) {
				screen_math(0x43, 0xff);
				w8(0x042e, 0xff);
				return;
			}
			goto dark;
		}
	} else if (r8(0x042a)) {
dark:
		screen_math(0x83, 0xef);
		w8(0x042e, 0xef);
		w8(0x042a, 0);
		return;
	}
	unsigned a = r8(0x042e);
	if (!a) return;
	a = ((a - 1) | 0xe0) & 0xFF;
	if (a == 0xe0) { screen_math(0, 0xe0); w8(0x042e, 0); }
	else { screen_math(0x100, a); w8(0x042e, a); }      /* (0x100: CGADSUB as it was) */
}

int game_frame(uint16_t p1, uint16_t p2, uint16_t p3)
{
	int st = 0;
	curtain_step();                           /* $C0:30A2 (as $C0:1255) */
	bg_copy_step();                           /* $C0:245B (before the sound effects, as $C0:1262) */
	hdma_strip_ptr();                         /* $C0:222C (as $C0:126B) */
	bright_step();                            /* $C0:E3F3 (as $C0:1279) */
	screen_flash();                           /* $C0:2818 (as $C0:127D) */
	sfx_consume();
	unsigned o1 = r16(0x1e5a), o2 = r16(0x1e5c);
	w16(0x1e5a, p1); w16(0x1e5c, p2);
	w16(0x1e5e, p1 & ~o1); w16(0x1e60, p2 & ~o2);
	w16(0x0524, r16(0x1e5a)); w16(0x0526, r16(0x1e5e));
	w16(0x0624, r16(0x1e5c)); w16(0x0626, r16(0x1e60));
#if ARCADE_3P
	if (p3_game()) {                          /* P3's pad and its new presses into its +24 / +26 */
		unsigned o3 = r16(P3_PADS);
		w16(P3_PADS, p3);
		w16(P3 + 0x24, p3);
		w16(P3 + 0x26, p3 & ~o3);
	}
#else
	(void)p3;
#endif
	if (r16(0x0470)) {                        /* the slow motion ($C0:12BF) */
		w16(0x0470, r16(0x0470) - 1);
		st |= GAME_SLOW;
	}
	rng_churn();
	ai_turn();
	run_tasks();
	stage_clock();
	hud_update();                             /* $C0:343D */
	bg_scroll();
	hdma_strip();                             /* $C0:2266 (as $C0:12F4) */
	if (!r8(0x0406) && !((r8(0x0500) | r8(0x0600)) & 0x01) && !p3_on()) w8(0x0406, 0xff);   /* $C0:12F7 */
	if (r8(0x0406)) st |= GAME_AREA_OVER;
	return st;
}
