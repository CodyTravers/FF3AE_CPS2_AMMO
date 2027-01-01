/*
 * Slice-by-slice and call-by-call check of the C engine against FF3 recordings (tools/mesen/session.lua REC=1).
 *
 * usage: ff3_check <cart> <capture dir> [-v n] [-only pc] [-pages 1] [-reads file] [-ranges file]
 *
 * FF3 runs every object as cooperative tasks (scheduler $C0:EBF2, yield $C0:EC30). A recording is the exact work
 * RAM history (tools/harness/rec_check.py proves it complete): the first dump plus every write, with each task
 * slice's resume (R) and yield (Y) or end (K), and, for the routines named in CALLS, each call's entry (C: D, A,
 * X, Y, P, DBR) and return (E: A, X, Y, P). For every slice or call that has a port (the tables below), the
 * harness loads the work RAM as it was at the start into the engine, runs the port, applies the writes interrupts
 * made meanwhile, and compares all of bank $7E with Mesen's, plus the yield point (slices) or the registers the
 * port declares as results (calls). Not compared: the stack page ($1F80-$1FDF); the scratch bytes
 * $0000-$000F are compared (routines pass results there). A port that reaches a path not ported yet (not_ported) is counted apart.
 */
#define _GNU_SOURCE   /* (REG_EFL: -reads / -ranges single-step the pointer streams) */
#include "../../game/shell/shell.h"
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>

#include "../../game/engine/anim.h"
#include "../../game/engine/mem.h"
#include "../../game/engine/collide.h"
#include "../../game/engine/camera.h"
#include "../../game/engine/chr.h"
#include "../../game/engine/hit.h"
#include "../../game/engine/script.h"
#include "../../game/engine/small.h"
#include "../../game/engine/spawn.h"
#include "../../game/engine/stage.h"
#include "../../game/engine/frame.h"
#include "../../game/engine/hud.h"
#include "../../game/engine/seq.h"
#include "../../game/engine/event.h"
#include "../../game/engine/flow.h"
#include "../../game/engine/scenery.h"
#include "../../game/engine/join.h"
#include "../../game/engine/sys.h"
#include "../../game/engine/step.h"

uint8_t ram[RAM_SIZE] __attribute__((aligned(2)));
static uint8_t *cart;
static long cart_size;
static uint8_t page_read[0x400];   /* the cart's 4 KB pages the ports read (-pages: what the 68000 build must carry) */
/* -reads <file>: every cart byte the ports read, a bit a byte (OR'd into the file: runs accumulate); -ranges <file>:
 * the ranges the 68000 build links (out/game/assets/cart_ranges.txt), a read outside them counted and the first
 * shown. Both see the pointer streams too: cart_ptr then gives a pointer into a copy of the cart with no access, each
 * read of it faulting into rd_fault (the bytes marked, the page opened for one instruction, closed by rd_trap). */
static uint8_t *rd_map, *rd_linked, *rd_mirror;
static long rd_out, rd_out_first = -1;
static int rd_quiet;                    /* (reads CPS-2 does not make: not counted) */
static void rd_mark(long o, int n)
{
	for (; n > 0; n--, o++) {
		if (o < 0 || o >= cart_size) continue;
		if (rd_map) rd_map[o >> 3] |= (uint8_t)(1 << (o & 7));
		if (rd_linked && !(rd_linked[o >> 3] >> (o & 7) & 1)) {
			if (rd_out_first < 0) rd_out_first = o;
			rd_out++;
		}
	}
}
uint8_t cart8(uint32_t addr)
{
	unsigned bank = addr >> 16 & 0xFF, off = addr & 0xFFFF;
	if (bank == 0x7E || bank == 0x7F || ((bank & 0x40) == 0 && off < 0x8000)) {
		fprintf(stderr, "cart8: %06x is not ROM\n", (unsigned)addr);
		exit(2);
	}
	long o = (long)(bank & 0x3F) << 16 | off;
	if (o >= cart_size) { fprintf(stderr, "cart8: %06x outside the cart\n", (unsigned)addr); exit(2); }
	page_read[o >> 12] = 1;
	if (rd_mirror && !rd_quiet) rd_mark(o, 1);
	return cart[o];
}

const uint8_t *cart_ptr(uint32_t addr)
{
	(void)cart8(addr);                    /* the same checks, and the page counted */
	long o = (long)((addr >> 16) & 0x3F) << 16 | (addr & 0xFFFF);
	return (rd_mirror ? rd_mirror : cart) + o;
}

static long rd_open[4], rd_faults;
static int rd_nopen;
static void rd_fault(int sig, siginfo_t *si, void *ctx)
{
	uint8_t *a = si->si_addr;
	long o = a - rd_mirror;
	if (!rd_mirror || o < 0 || o >= cart_size || rd_nopen >= 4) { signal(SIGSEGV, SIG_DFL); return; }
	rd_faults++;
	if (!rd_quiet) rd_mark(o, 8);                        /* (the access's width is not known here: 8 bytes counted) */
	long pg = o & ~4095L;
	mprotect(rd_mirror + pg, 4096, PROT_READ);
	rd_open[rd_nopen++] = pg;
	((ucontext_t *)ctx)->uc_mcontext.gregs[REG_EFL] |= 0x100;   /* one instruction, then rd_trap */
	(void)sig;
}
static void rd_trap(int sig, siginfo_t *si, void *ctx)
{
	for (int i = 0; i < rd_nopen; i++) mprotect(rd_mirror + rd_open[i], 4096, PROT_NONE);
	rd_nopen = 0;
	((ucontext_t *)ctx)->uc_mcontext.gregs[REG_EFL] &= ~0x100L;
	(void)sig; (void)si;
}
static void rd_setup(const char *ranges)
{
	long sz = (cart_size + 4095) & ~4095L;
	rd_mirror = mmap(0, sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (rd_mirror == MAP_FAILED) { perror("mmap"); exit(2); }
	memcpy(rd_mirror, cart, cart_size);
	mprotect(rd_mirror, sz, PROT_NONE);
	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_flags = SA_SIGINFO | SA_NODEFER;
	sa.sa_sigaction = rd_fault; sigaction(SIGSEGV, &sa, 0);
	sa.sa_sigaction = rd_trap; sigaction(SIGTRAP, &sa, 0);
	if (!ranges) return;
	FILE *f = fopen(ranges, "r");
	if (!f) { perror(ranges); exit(2); }
	rd_linked = calloc(cart_size / 8 + 1, 1);
	char line[256];
	while (fgets(line, sizeof line, f)) {   /* "first end" as 24-bit addresses (end exclusive); # a comment */
		unsigned lo, hi;
		if (line[0] == '#' || sscanf(line, "%x %x", &lo, &hi) != 2) continue;
		for (long a = lo; a < (long)hi; a++) {
			long o = (a >> 16 & 0x3F) << 16 | (a & 0xFFFF);
			if (o < cart_size) rd_linked[o >> 3] |= (uint8_t)(1 << (o & 7));
		}
	}
	fclose(f);
	if (rd_map) return;
	for (long pg = 0; pg + 4096 <= cart_size; pg += 4096) {   /* (-ranges alone: a page linked whole needs no
	                                                            * trap, so the whole banks' streams run at speed) */
		long i = pg >> 3;
		while (i < (pg + 4096) >> 3 && rd_linked[i] == 0xff) i++;
		if (i == (pg + 4096) >> 3) mprotect(rd_mirror + pg, 4096, PROT_READ);
	}
}
static void rd_save(const char *path)
{
	long n = cart_size / 8 + 1;
	uint8_t *old = calloc(n, 1);
	FILE *f = fopen(path, "rb");
	if (f) { if (fread(old, 1, n, f)) {} fclose(f); }
	for (long i = 0; i < n; i++) old[i] |= rd_map[i];
	f = fopen(path, "wb");
	if (!f || fwrite(old, 1, n, f) != (size_t)n) { perror(path); exit(2); }
	fclose(f);
	free(old);
}

static jmp_buf np_jmp;
static uint32_t np_pc;
void not_ported(uint32_t pc)
{
	np_pc = pc;
	longjmp(np_jmp, 1);
}

/* ---- the ports ---- */
typedef uint32_t (*TaskFn)(uint32_t resume);
static const struct { uint32_t resume; TaskFn fn; const char *name; } tasks[] = {
	/* the animation control task: every yield returns to its loop top $C0:7504 */
	{ 0xc07519, anim_ctl_task, "anim_ctl" }, { 0xc07530, anim_ctl_task, "anim_ctl" },
	{ 0xc07550, anim_ctl_task, "anim_ctl" }, { 0xc0757c, anim_ctl_task, "anim_ctl" },
	{ 0xc07588, anim_ctl_task, "anim_ctl" }, { 0xc07597, anim_ctl_task, "anim_ctl" },
	{ 0xc075a4, anim_ctl_task, "anim_ctl" }, { 0xc075b5, anim_ctl_task, "anim_ctl" },
	{ 0xc075c3, anim_ctl_task, "anim_ctl" }, { 0xc075d7, anim_ctl_task, "anim_ctl" },
	{ 0xc07605, anim_ctl_task, "anim_ctl" },
	/* the animation script task: its loop top and the frame wait */
	{ 0xc07b14, anim_script_task, "anim_script" }, { 0xc07b20, anim_script_task, "anim_script" },
	{ 0xc07d0f, anim_script_task, "anim_script" }, { 0xc0814a, anim_script_task, "anim_script" },
	{ 0xc08bcd, anim_script_task, "anim_script" }, { 0xc097bc, anim_script_task, "anim_script" },
	/* the character logic task: every yield returns to its loop top $C0:4E7E */
	{ 0xc04e9f, chr_task, "chr" }, { 0xc04eae, chr_task, "chr" }, { 0xc04ee8, chr_task, "chr" },
	{ 0xc04ef6, chr_task, "chr" }, { 0xc04f4a, chr_task, "chr" }, { 0xc04f58, chr_task, "chr" },
	{ 0xc04f82, chr_task, "chr" }, { 0xc04fb5, chr_task, "chr" }, { 0xc04ffa, chr_task, "chr" },
	{ 0xc0500a, chr_task, "chr" }, { 0xc0505d, chr_task, "chr" }, { 0xc050cc, chr_task, "chr" },
	/* the hit detection task */
	{ 0xc0c135, hit_task, "hit" }, { 0xc0c27e, hit_task, "hit" },
	{ 0xc0adc7, camera_task, "camera" },
	/* the stage's enemy script */
	{ 0xc06f70, spawn_task, "spawn" }, { 0xc06fc3, spawn_task, "spawn" }, { 0xc071f6, spawn_task, "spawn" },
	{ 0xc07398, spawn_task, "spawn" }, { 0xc073a9, spawn_task, "spawn" },
	/* the small objects (items, thrown weapons) */
	{ 0xc0c869, small_task, "small" }, { 0xc0c9b3, small_task, "small" },
	/* the breakable scenery / floor triggers */
	{ 0xc0bbcc, scenery_task, "scenery" }, { 0xc0bc33, scenery_task, "scenery" },
	{ 0xc0bc47, scenery_task, "scenery" }, { 0xc0bcc2, scenery_task, "scenery" },
	/* the BG animation task */
	{ 0xc0ba9f, bg_anim_task, "bg_anim" }, { 0xc0bb7d, bg_anim_task, "bg_anim" }, { 0xc0bbc9, bg_anim_task, "bg_anim" },
	/* the shell's frame loop (the cutscenes: game/shell) */
	{ 0xec027f, shell_frame, "shell" },
	/* the stage sequence */
	{ 0xc0b3aa, seq_task, "seq" }, { 0xc0b4a6, seq_task, "seq" }, { 0xc0b4e4, seq_task, "seq" }, { 0xc0b5b1, seq_task, "seq" },
	{ 0xc0b5d0, seq_task, "seq" }, { 0xc0b609, seq_task, "seq" }, { 0xc0b65a, seq_task, "seq" },
	{ 0xc0b819, seq_task, "seq" }, { 0xc0b69b, seq_task, "seq" }, { 0xc0b849, seq_task, "seq" }, { 0xc0b9bd, seq_task, "seq" }, { 0xc0ba0a, seq_task, "seq" }, { 0xc0b93c, seq_task, "seq" },
	/* the stage's events (GO arrow, round title, round clear) */
	{ 0xc0d02f, event_task, "event" }, { 0xc0d03b, event_task, "event" }, { 0xc0d0ad, event_task, "event" },
	{ 0xc0d0c3, event_task, "event" }, { 0xc0d0f7, event_task, "event" }, { 0xc0d119, event_task, "event" }, { 0xc0d1cc, event_task, "event" },
	{ 0xc0d2ea, event_task, "event" }, { 0xc0d31f, event_task, "event" }, { 0xc0d394, event_task, "event" },
	{ 0xc0d398, event_task, "event" }, { 0xc0d39c, event_task, "event" }, { 0xc0d49a, event_task, "event" },
	{ 0xc0d5cf, event_task, "event" },
	/* an absent player's slot: PRESS START, the select */
	{ 0xc069ff, join_task, "join" }, { 0xc06a1a, join_task, "join" }, { 0xc06b84, join_task, "join" },
	{ 0xc06b8d, join_task, "join" }, { 0xc06c52, join_task, "join" }, { 0xc06cf1, join_task, "join" },
	{ 0xc06d12, join_task, "join" },
	{ 0xc06a82, join_task, "join" },
	{ 0xc06a95, join_task, "join" },
	{ 0xc06aa3, join_task, "join" },
	{ 0xc06ac7, join_task, "join" },
	{ 0xc06b46, join_task, "join" },
	{ 0xc06bd8, join_task, "join" },
	{ 0xc06c3a, join_task, "join" },
	{ 0xc06d35, join_task, "join" },
	{ 0xc06d48, join_task, "join" },
	{ 0xc069d3, join_task, "join" },
	{ 0xc06a31, join_task, "join" },
	{ 0xc06d07, join_task, "join" },
};
#define NTASKS (int)(sizeof tasks / sizeof tasks[0])

/* a routine port gets the entry registers and returns the result registers; out names those compared */
enum { OUT_A = 1, OUT_X = 2, OUT_Y = 4, OUT_A8 = 8 };
typedef void (*CallFn)(Regs *r);
#define ON_D(fn) static void fn##_call(Regs *r) { fn(r->d); }
ON_D(obj_screen_pos) ON_D(obj_probe) ON_D(obj_bounds) ON_D(obj_move_check) ON_D(obj_edge) ON_D(obj_height)
ON_D(obj_apply_move) ON_D(obj_ground) ON_D(obj_step)
static void map_at_call(Regs *r) { r->a = (uint16_t)map_at(); }
static void body_in_way_call(Regs *r) { r->a = (uint16_t)body_in_way(r->d); }
static void vram_slot_call(Regs *r) { vram_slot(); }
static void stage_load_call(Regs *r) { stage_load(); }
static void area_end_call(Regs *r) { area_end(); }
static void rng_churn_call(Regs *r) { rng_churn(); }
static void ai_turn_call(Regs *r) { ai_turn(); }
static void stage_clock_call(Regs *r) { stage_clock(); }
static void sfx_consume_call(Regs *r) { sfx_consume(); }
void snd_command(unsigned cmd, unsigned arg) { (void)cmd; (void)arg; }   /* the SNES sound driver: not modelled */
void vram_put(unsigned v, unsigned w) { (void)v; (void)w; }               /* VRAM: not compared */
void shell_wait_frame(void);                                                /* (below: the VRAM dumps' checks) */
/* the PPU writes: not compared; for -reads / -ranges, the cart reads CPS-2 makes there (game/cps2/scene.c
 * gradient(): channel 6's HDMA table, walked when the channel goes on), made here the same way */
static uint8_t hdma6[11], hdma_on;
void shell_ppu(unsigned r, unsigned v)
{
	if (r >= 0x4360 && r <= 0x436a) { hdma6[r - 0x4360] = (uint8_t)v; return; }
	if (r != 0x420c) return;
	unsigned on = v >> 6 & 1;
	if (on && !hdma_on && hdma6[0] == 0 && hdma6[1] == 0x32) {
		uint32_t t = (uint32_t)hdma6[4] << 16 | hdma6[3] << 8 | hdma6[2];
		for (unsigned line = 0, n; line < 224 && (n = cart8(t++)); ) {
			unsigned rep = n & 0x80;
			n &= 0x7f;
			for (unsigned k = 0; k < n && line < 224; k++, line++)
				if (!k || rep) { (void)cart8(t); if (rep) t++; }
			if (!rep) t++;
		}
	}
	hdma_on = (uint8_t)on;
}
/* the reads CPS-2 does not make: the shell's unpacks (its blocks come pre-unpacked, scene.c shell_unpack) and its
 * VRAM DMAs' sources (converted at build time); build.sh links unpack's callers in other files here (--wrap), the
 * engine's own load scripts (stage.c) unwrapped */
void __real_unpack(void);
void __wrap_unpack(void)
{
	int shell = r8(0x1e06) >= 0xeb;     /* (the shell's blocks: banks $EB-$EF) */
	rd_quiet += shell;
	__real_unpack();
	rd_quiet -= shell;
}
void shell_scroll(void) { }
/* the shell's VRAM, as far as its own writes make it (op $96 reads its maps back); the words it wrote are compared
 * with the console's at the recordings' VRAM_AT dumps (vram_<frame>.bin), see check_vram */
static int verbose = 5;
static uint8_t truth[0x20000];
/* the pads: the shell reads the hardware ($4218-$421B), which the recording has no write of; its held bytes $20-$23
 * after the slice are those reads (truth holds the slice's end while it runs) */
unsigned shell_joy(unsigned x) { return truth[0x20 + (x & 3)]; }
static uint16_t vram_shadow[0x8000];
static uint8_t vram_written[0x8000];
static void vput(unsigned v, unsigned w) { vram_shadow[v & 0x7fff] = (uint16_t)w; vram_written[v & 0x7fff] = 1; }
void shell_vram_fill(unsigned v, unsigned n) { for (unsigned i = 0; i < n / 2; i++) vput(v + i, 0); }
void shell_vram_word(unsigned v, unsigned w) { vput(v, w); }
void shell_vram_byte(unsigned v, unsigned b, int hi)
{
	unsigned w = vram_shadow[v & 0x7fff];
	vput(v, hi ? (w & 0x00ff) | (b & 0xff) << 8 : (w & 0xff00) | (b & 0xff));
}
unsigned shell_vram_read(unsigned v) { return vram_shadow[v & 0x7fff]; }
void shell_brightness(unsigned v) { (void)v; }
void shell_vram_dma(unsigned v, uint32_t s, unsigned n)
{
	rd_quiet++;
	for (unsigned i = 0; i + 1 < n; i += 2) vput(v + i / 2, long8(s + i) | long8(s + i + 1) << 8);
	rd_quiet--;
}
/* CGRAM likewise (cgram_<frame>.bin) */
static uint16_t cg_shadow[0x100];
static uint8_t cg_written[0x100];
void shell_cgram_dma(unsigned i, uint32_t s, unsigned n)
{
	int eb = (s >> 16) == 0xeb || ((s >> 16) == 0xee && (s & 0xffff) >= 0x0100);   /* (bank $EB's palettes, $EE's past
	                                                  * $0100: CPS-2 has them in shell_blocks, scene.c) */
	rd_quiet += eb;
	for (unsigned k = 0; k + 1 < n; k += 2) {
		cg_shadow[(i + k / 2) & 0xff] = (uint16_t)(long8(s + k) | long8(s + k + 1) << 8);
		cg_written[(i + k / 2) & 0xff] = 1;
	}
	rd_quiet -= eb;
}
void shell_cgram_fill(unsigned i, unsigned n)
{
	for (unsigned k = 0; k + 1 < n; k += 2) { cg_shadow[(i + k / 2) & 0xff] = 0; cg_written[(i + k / 2) & 0xff] = 1; }
}
static long vram_dumps, vram_words, vram_bad, cg_words, cg_bad;
static long shell_ran = -1;                       /* the last frame with a shell slice */
static int shell_open;                             /* a shell entry runs (its loop's slices until its 'K') */
/* A shell slice spans a frame's end: its loop top, the step and the script (VRAM written at once: text, numbers),
 * the wait for the vertical blank, the queues sent after it. A dump at that frame's end holds the slice's part before
 * the wait, which the port makes only when the slice is replayed (at its 'Y'): the dump of the frame ending inside an
 * open shell slice is checked at the port's own wait (shell_wait_frame); if it makes none, at the slice's end. */
static int shell_slice;                            /* a shell slice open (its 'R' read, not its 'Y' / 'K') */
static long vq[16];
static int vqn, vqi;
static const char *cap_dir;
static void check_vram(const char *dir, long f);
void shell_wait_frame(void) { if (vqi < vqn) check_vram(cap_dir, vq[vqi++]); }
static void vq_flush(void) { while (vqi < vqn) check_vram(cap_dir, vq[vqi++]); vqn = vqi = 0; }
static void check_vram(const char *dir, long f)
{
	char path[1024];
	uint8_t v[0x10000];
	snprintf(path, sizeof path, "%s/vram_%06ld.bin", dir, f);
	FILE *fp = fopen(path, "rb");
	if (!fp) return;
	size_t got = fread(v, 1, sizeof v, fp);
	fclose(fp);
	if (got != sizeof v) return;
	vram_dumps++;
	int shown_here = 0;
	for (unsigned a = 0; a < 0x8000; a++) {
		if (!vram_written[a]) continue;
		vram_words++;
		unsigned want = v[a * 2] | v[a * 2 + 1] << 8;
		if (vram_shadow[a] == want) continue;
		vram_bad++;
		if (shown_here++ < (verbose ? 16 : 0)) printf("vram %ld %04x: %04x (want %04x)\n", f, a, vram_shadow[a], want);
	}
	snprintf(path, sizeof path, "%s/cgram_%06ld.bin", dir, f);
	if (!(fp = fopen(path, "rb"))) return;
	got = fread(v, 1, 0x200, fp);
	fclose(fp);
	if (got != 0x200) return;
	for (unsigned c = 0; c < 0x100; c++) {
		if (!cg_written[c]) continue;
		cg_words++;
		unsigned want = (v[c * 2] | v[c * 2 + 1] << 8) & 0x7fff;
		if ((cg_shadow[c] & 0x7fff) == want) continue;
		cg_bad++;
		if (shown_here++ < (verbose ? 16 : 0)) printf("cgram %ld %02x: %04x (want %04x)\n", f, c, cg_shadow[c], want);
	}
}
void vram_copy(unsigned long s, unsigned v, unsigned n) { (void)s; (void)v; (void)n; }
int run_slice(uint32_t (*fn)(uint32_t), uint32_t pc, uint32_t *yield) { (void)fn; (void)pc; (void)yield; return 0; }
static void obj_move_by_call(Regs *r) { obj_move_by(r->d); }
static void sfx_push_call(Regs *r) { sfx_push(); }
static void hud_push_call(Regs *r) { hud_push(r->d, r->x); }
static void hud_update_call(Regs *r) { hud_update(); }
static void hdma_strip_ptr_call(Regs *r) { hdma_strip_ptr(); }
static void hdma_strip_call(Regs *r) { hdma_strip(); }
static void curtain_step_call(Regs *r) { curtain_step(); }
static const struct { uint32_t entry; CallFn fn; const char *name; int out; } calls[] = {
	{ 0xc09d81, obj_step_call, "obj_step 9d81", 0 },
	{ 0xc01687, stage_load_call, "stage_load 1687", 0 },
	{ 0xc01340, area_end_call, "area_end 1340", 0 },
	{ 0xc014aa, rng_churn_call, "rng_churn 14aa", 0 },
	{ 0xc01572, ai_turn_call, "ai_turn 1572", 0 },
	{ 0xc01623, stage_clock_call, "clock 1623", 0 },
	{ 0xc0343d, hud_update_call, "hud 343d", 0 },
	{ 0xc0222c, hdma_strip_ptr_call, "strip_ptr 222c", 0 },
	{ 0xc02266, hdma_strip_call, "strip 2266", 0 },
	{ 0xc030a2, curtain_step_call, "curtain 30a2", 0 },
	{ 0xc0277e, sfx_consume_call, "sfx_consume 277e", 0 },
	{ 0xc0747f, vram_slot_call, "vram_slot 747f", 0 },
	{ 0xc0a827, obj_move_by_call, "move_by a827", 0 },
	{ 0xc0ad76, sfx_push_call, "sfx_push ad76", 0 },
	{ 0xc0ad0f, hud_push_call, "hud_push ad0f", 0 },
	{ 0xc0a019, step_pieces_call, "pieces a019", 0 },
	{ 0xc0a0dd, obj_screen_pos_call, "screen_pos a0dd", 0 },
	{ 0xc0aa39, map_at_call, "map_at aa39", OUT_A },
	{ 0xc0a6b7, body_in_way_call, "body_in_way a6b7", OUT_A },
	{ 0xc0a229, obj_probe_call, "probe a229", 0 },
	{ 0xc0a24d, obj_bounds_call, "bounds a24d", 0 },
	{ 0xc0a2d2, obj_move_check_call, "move_check a2d2", 0 },
	{ 0xc0a67f, obj_edge_call, "edge a67f", 0 },
	{ 0xc0a15b, obj_height_call, "height a15b", 0 },
	{ 0xc0a76e, obj_apply_move_call, "apply_move a76e", 0 },
	{ 0xc0ab26, obj_ground_call, "ground ab26", 0 },
};
#define NCALLS (int)(sizeof calls / sizeof calls[0])

/* the engine's RAM holds each byte at address ^ RAM_XOR (game/engine/mem.h) */
static void load_ram(const uint8_t *img) { for (unsigned a = 0; a < RAM_SIZE; a++) ram[a ^ RAM_XOR] = img[a]; }
#define RAM(a) ram[(a) ^ RAM_XOR]
/* not compared in either build: the stack (the shared task stack $1F80-$1FDF and the deeper calls' bytes up to
 * $1FE7), and the SNES sound driver's work RAM (its command block $1ECC-$1EDF and the buffer it uploads a song
 * through, $7D00-$7FFF): the CPS-2 build plays the music with its own QSound player (snd_command) */
static int sound_or_stack(unsigned a)
{
	return (a >= 0x1F80 && a < 0x1FE8) || (a >= 0x1ECC && a < 0x1EE0) || (a >= 0x7D00 && a < 0x8000);
}
#if FF3_SNES_VIDEO
static int ignored(unsigned a) { return sound_or_stack(a); }
#else
/* the CPS-2 configuration (build.sh's ff3_check_cps): the SNES presentation is not kept, so it is not compared:
 * the scratch bytes, the depth list and its blocks ($0320-$03FF), the sprite DMA queue ($0FC0 on, 7 bytes an
 * entry: up to $10FF with many small objects out; nothing else uses $1040-$10FF), the
 * OAM-style display lists ($7000-$7FFF), and in each object slot the piece list pointers (+C9-+CB, +F6-+F8) and the second sprite's (+F9-+FB). Everything else must still
 * match: game logic that read any of these would show here. */
static int ignored(unsigned a)
{
	if (sound_or_stack(a)) return 1;
	if (a < 0x10 || (a >= 0x0320 && a < 0x0400) || (a >= 0x0fc0 && a < 0x1100)) return 1;
	if (a >= 0x7000 && a < 0x8000) return 1;
	if (a >= 0x0500 && a < 0x1000) {
		unsigned f = a & 0xff;
		if ((f >= 0xc9 && f <= 0xcb) || (f >= 0xf6 && f <= 0xfb)) return 1;
	}
	return 0;
}
#endif

/* ---- counts ---- */
static struct { const char *name; long n, match, differ, np; } stat[64];
static int nstat;
static int stat_of(const char *name)
{
	for (int i = 0; i < nstat; i++) if (!strcmp(stat[i].name, name)) return i;
	stat[nstat].name = name;
	return nstat++;
}
static struct { uint32_t pc; long n; } nps[128];
static int nnps;
static void count_np(void)
{
	int j;
	for (j = 0; j < nnps && nps[j].pc != np_pc; j++) ;
	if (j == nnps && nnps < 128) { nps[nnps].pc = np_pc; nps[nnps].n = 0; nnps++; }
	if (j < 128) nps[j].n++;
}

static int run_task(TaskFn fn, uint32_t resume, uint32_t *yield)
{
	if (setjmp(np_jmp)) return 0;
	*yield = fn(resume);
	return 1;
}
static int run_call(CallFn fn, Regs *r)
{
	if (setjmp(np_jmp)) return 0;
	fn(r);
	return 1;
}

/* ---- open units (a slice, or calls nested in it) ---- */
#define MAXIW 8192
typedef struct {
	int kind;           /* 0 slice, 1 call */
	int port;           /* index in tasks / calls, -1: none */
	uint32_t pc;        /* resume point / entry */
	Regs in;
	uint8_t pre[RAM_SIZE];
	int niw;
	unsigned iw_a[MAXIW];
	uint8_t iw_v[MAXIW];
} Unit;
static Unit units[8];
static int nunits;

static long frame;
static long shown;

static void compare(Unit *u, const char *name, int s, const char *extra)
{
	for (int j = 0; j < u->niw; j++) if (u->iw_a[j] < RAM_SIZE) RAM(u->iw_a[j]) = u->iw_v[j];
	int nd = 0;
	for (unsigned a = 0; a < RAM_SIZE; a++) if (!ignored(a) && RAM(a) != truth[a]) nd++;
	if (nd || extra[0]) {
		stat[s].differ++;
		if (shown < verbose) {
			shown++;
			printf("frame %ld %s %06x D %04x:%s %d bytes differ:", frame, name, u->pc, u->in.d, extra, nd);
			int c = 0;
			for (unsigned a = 0; a < RAM_SIZE && c < (verbose > 100 ? 4000 : 16); a++)
				if (!ignored(a) && RAM(a) != truth[a]) {
					printf(" %04x:%02x(want %02x,was %02x)", a, RAM(a), truth[a], u->pre[a]);
					c++;
				}
			printf("\n");
		}
	} else stat[s].match++;
}

int main(int argc, char **argv)
{
	if (argc < 3) { fprintf(stderr, "usage: ff3_check <cart> <capture dir> [-v n] [-only pc] [-pages 1] [-reads file] [-ranges file]\n"); return 2; }
	uint32_t only = 0;
	int pages = 0;
	const char *reads = 0, *ranges = 0;
	for (int i = 3; i + 1 < argc; i += 2) {
		if (!strcmp(argv[i], "-v")) verbose = atoi(argv[i + 1]);
		else if (!strcmp(argv[i], "-only")) only = (uint32_t)strtoul(argv[i + 1], 0, 16);
		else if (!strcmp(argv[i], "-pages")) pages = atoi(argv[i + 1]);
		else if (!strcmp(argv[i], "-reads")) reads = argv[i + 1];
		else if (!strcmp(argv[i], "-ranges")) ranges = argv[i + 1];
	}
	FILE *f = fopen(argv[1], "rb");
	if (!f) { perror(argv[1]); return 2; }
	fseek(f, 0, SEEK_END); cart_size = ftell(f); fseek(f, 0, SEEK_SET);
	cart = malloc(cart_size);
	if (fread(cart, 1, cart_size, f) != (size_t)cart_size) return 2;
	fclose(f);
	if (reads) rd_map = calloc(cart_size / 8 + 1, 1);
	if (reads || ranges) rd_setup(ranges);

	char path[1024], line[256];
	snprintf(path, sizeof path, "%s/rec.txt", argv[2]);
	FILE *rec = fopen(path, "r");
	if (!rec) { perror(path); return 2; }
	if (!fgets(line, sizeof line, rec) || line[0] != 'F') { fprintf(stderr, "rec.txt: no F line first\n"); return 2; }
	frame = atol(line + 2);
	cap_dir = argv[2];
	snprintf(path, sizeof path, "%s/wram_%06ld.bin", argv[2], frame - 1);
	f = fopen(path, "rb");
	if (!f || fread(truth, 1, sizeof truth, f) != sizeof truth) { fprintf(stderr, "%s: missing\n", path); return 2; }
	fclose(f);

	while (fgets(line, sizeof line, rec)) {
		char k = line[0];
		if (k == 'w' || k == 'o' || k == 'i') {
			unsigned a, v;
			sscanf(line + 2, "%x %x", &a, &v);
			if (a >= 0x7E0000) a -= 0x7E0000;
			truth[a] = (uint8_t)v;
			if (k == 'w')                 /* the slice's own write after an interrupt's: the port makes it */
				for (int j = 0; j < nunits; j++)
					for (int n = 0; n < units[j].niw; n++)
						if (units[j].iw_a[n] == a) units[j].iw_a[n] = ~0u;
			if (k == 'i')
				for (int j = 0; j < nunits; j++)
					if (units[j].port >= 0 && units[j].niw < MAXIW) {
						units[j].iw_a[units[j].niw] = a; units[j].iw_v[units[j].niw++] = (uint8_t)v;
					}
		} else if (k == 'F') {
			long prev = frame;
			frame = atol(line + 2);
			/* (only while the shell runs: the game's own VRAM writes are not shadowed; a slice's first frame only: the
			 * frames a blocking fade waits through inside one slice are not compared) */
			if (shell_ran == prev) {
				if (shell_slice) { if (vqn < 16) vq[vqn++] = frame - 1; }
				else check_vram(argv[2], frame - 1);
			}
		} else if (k == 'R') {
			unsigned t, resume, d, p26, sp;
			sscanf(line + 2, "%x %x %x %x %x", &t, &resume, &d, &p26, &sp);
			if (resume == 0xec027f) {
				/* a new entry of the shell (none open): from power-on ($1F00 = 0 / $40) its entry clears VRAM and
				 * CGRAM (shell_power_on, outside the slices: the shadows cleared here) */
				if (!shell_open && (truth[0x1f00] == 0 || truth[0x1f00] == 0x40)) {
					shell_vram_fill(0, 0x10000);
					shell_cgram_fill(0, 0x200);
				}
				shell_open = 1;
				shell_ran = frame;
				shell_slice = 1;
				vqn = vqi = 0;
			}
			nunits = 1;
			Unit *u = &units[0];
			u->kind = 0; u->pc = resume; u->port = -1; u->niw = 0;
			memset(&u->in, 0, sizeof u->in);
			for (int i = 0; i < NTASKS; i++)
				if (tasks[i].resume == resume && (!only || only == resume)) { u->port = i; break; }
			if (u->port >= 0) { memcpy(u->pre, truth, RAM_SIZE); u->in.d = (uint16_t)(truth[0x25 + (truth[0x20] | truth[0x21] << 8)] | truth[0x26 + (truth[0x20] | truth[0x21] << 8)] << 8); }
		} else if (k == 'C') {
			unsigned pc, d, a, x, y, p, dbr;
			sscanf(line + 2, "%x %x %x %x %x %x %x", &pc, &d, &a, &x, &y, &p, &dbr);
			if (nunits >= 8) continue;
			Unit *u = &units[nunits++];
			u->kind = 1; u->pc = pc; u->port = -1; u->niw = 0;
			u->in.d = d; u->in.a = a; u->in.x = x; u->in.y = y; u->in.p = p; u->in.dbr = dbr;
			for (int i = 0; i < NCALLS; i++)
				if (calls[i].entry == pc && (!only || only == pc)) { u->port = i; break; }
			if (u->port >= 0) memcpy(u->pre, truth, RAM_SIZE);
		} else if (k == 'E' || k == 'Z') {
			unsigned pc, a = 0, x = 0, y = 0, p = 0;
			sscanf(line + 2, "%x %x %x %x %x", &pc, &a, &x, &y, &p);
			if (nunits < 1 || units[nunits - 1].kind != 1 || units[nunits - 1].pc != pc) continue;
			Unit *u = &units[--nunits];
			if (k == 'Z' || u->port < 0) continue;
			int s = stat_of(calls[u->port].name);
			stat[s].n++;
			load_ram(u->pre);
			Regs r = u->in;
			if (!run_call(calls[u->port].fn, &r)) { stat[s].np++; count_np(); continue; }
			char extra[96] = "";
			int out = calls[u->port].out;
			if ((out & OUT_A) && r.a != a) snprintf(extra + strlen(extra), 32, " A %04x (want %04x)", r.a, a);
			if ((out & OUT_A8) && (r.a & 0xFF) != (a & 0xFF)) snprintf(extra + strlen(extra), 32, " A %02x (want %02x)", r.a & 0xFF, a & 0xFF);
			if ((out & OUT_X) && r.x != x) snprintf(extra + strlen(extra), 32, " X %04x (want %04x)", r.x, x);
			if ((out & OUT_Y) && r.y != y) snprintf(extra + strlen(extra), 32, " Y %04x (want %04x)", r.y, y);
			compare(u, calls[u->port].name, s, extra);
		} else if (k == 'Y' || k == 'K') {
			if (k == 'K') shell_open = 0;
			int was_shell = shell_slice;
			shell_slice = 0;
			uint32_t yield = 0;
			if (k == 'Y') sscanf(line + 2, "%x", &yield);
			Unit *u = &units[0];
			if (nunits >= 1 && u->kind == 0 && u->port >= 0) {
				int s = stat_of(tasks[u->port].name);
				stat[s].n++;
				load_ram(u->pre);
				uint32_t got = 0;
				if (!run_task(tasks[u->port].fn, u->pc, &got)) { stat[s].np++; count_np(); }
				else {
					char extra[64] = "";
					if (got != yield) snprintf(extra, sizeof extra, " yield %06x (want %06x)", got, yield);
					compare(u, tasks[u->port].name, s, extra);
				}
			}
			if (was_shell) vq_flush();
			nunits = 0;
		}
	}
	fclose(rec);
	int bad = 0;
	for (int i = 0; i < nstat; i++) {
		printf("%-16s runs %7ld  match %7ld  differ %6ld  not ported %6ld\n", stat[i].name, stat[i].n,
		       stat[i].match, stat[i].differ, stat[i].np);
		if (stat[i].differ) bad = 1;
	}
	for (int j = 0; j < nnps; j++) printf("  not ported %06x: %ld\n", nps[j].pc, nps[j].n);
	if (vram_dumps) {
		printf("vram: %ld dumps, %ld words the port wrote compared, %ld differ; cgram: %ld colours, %ld differ\n",
		       vram_dumps, vram_words, vram_bad, cg_words, cg_bad);
		if (vram_bad || cg_bad) bad = 1;
	}
	if (reads) { rd_save(reads); printf("cart reads by pointer streams: %ld\n", rd_faults); }
	if (ranges) {
		printf("cart reads outside the linked ranges: %ld", rd_out);
		if (rd_out) printf(" (the first %06lx)", (rd_out_first >> 16 | 0xc0) << 16 | (rd_out_first & 0xffff));
		printf("\n");
		if (rd_out) bad = 1;
	}
	if (pages) {
		printf("cart pages read:");
		for (int i = 0; i < 0x300; i++) if (page_read[i]) printf(" %02x:%x000", 0xc0 + (i >> 4), i & 15);
		printf("\n");
	}
	return bad;
}
