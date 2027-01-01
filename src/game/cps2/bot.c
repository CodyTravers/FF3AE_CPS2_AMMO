/* The in-ROM bot (a -DBOT build only): plays P1 and P2 so a board or core with no one at the controls (MiSTer, a
 * B-board) runs stage 1 through, as FF2AE's game/sandbox/bot.c does. The game reads its inputs through bot_in0() /
 * bot_in2() (main.c's in0_read / in2_read), so the game's own input path runs unchanged; the words are the CPS-2
 * input registers as the hardware gives them (active low).
 *
 * In play: mame_play.lua's PLAY=hunt, read from the engine's work RAM: walk to the nearest live enemy's depth, then
 * within reach, face it, attack in bursts, a jump attack now and then; no enemy: the way the camera is free
 * ($0D83's locks, as the GO arrow: on, up, down, back); stuck (not moved for 120 frames: an enemy waiting where the
 * player can't go), 120 frames another way each time (the camera's, left, right, down, up). Each player's bot runs
 * while its slot is live. Start is never pressed in play (it is the SNES Start: the pause).
 *
 * At the arcade shell's screens (game/cps2/arcade.c's screen id, $FFF81C) the bot works the cabinet: the notice
 * skipped with button 1; on the title (or the demo, the table) a coin per player and the Starts (P1; P2 with
 * BOT_CHAR2, P3 with BOT_CHAR3); on the select each player's Right presses to its character (the cursors start on
 * Guy, Haggar, Lucia; the SNES's order Guy, Dean, Lucia, Haggar), then Start; on the continue a coin and Start, then
 * Start on the pick; on the initials entry button 1. BOT_CHAR1 / BOT_CHAR2 / BOT_CHAR3 are the character ids (slot
 * +01: 1 Guy, 2 Haggar, 3 Lucia, 4 Dean), BOT_CHAR1 defaults to Guy, BOT_CHAR2 not defined: 1P. BOT_P2_JOIN = n:
 * P2 joins in play instead (a coin at n - 60, Start at n and again 60 frames later: the in-game select, then the
 * character). The frame count is kept by bot_in2(), read once a frame in every loop.
 * P3 (3P builds, BOT_P3, set by BOT_CHAR3; in other builds $1C00 is other data and is never read or written):
 * bot_in1() is the IN1 word (P3 in bits 0-7, active low), hunting from P3's slot BOT_P3_SLOT (default $1C00).
 * The demo (every build): bot_demo_pad, the hunt for one slot.
 * BOT_DRAIN = n (BOT_DRAIN_TO = m to stop): from frame n each live player's lives (+15) go to 0 and health (+58) to
 * at most 1, as the Mesen recorder's DRAIN_FROM does, so the last life, the continue and GAME OVER come quickly.
 * BOT_P3_JOIN = n (BOT_P3_JOIN_COIN: a coin at n - 30): P3's Start in play at n and n + 60.
 * BOT_DRAIN_SLOT = $0600 (or $0500, $1C00): only that slot drained.
 * BOT_KEEP: the live players' lives (+15) kept at 3 or more, so a long run (tools/cps2/bg_check.sh) never ends.
 * BOT_AREA_OUT = n: at frame n the area ends with nobody left (the area's-end continue), see area_out. */
#include <stdint.h>
#include "../engine/mem.h"
#include "bot.h"

#ifndef BOT_CHAR1
#define BOT_CHAR1 1
#endif
/* the title's CPU partners' menu (player 1 alone with CPU PARTNERS not OFF): BOT_MENU Right presses, then Start
 * (default 2: the last choice the setting allows, as many COMs as PARTNERS_FORCE gives: the runs before the menu) */
#ifndef BOT_MENU
#define BOT_MENU 2
#endif
#if defined(BOT_CHAR3) && !defined(BOT_P3)
#define BOT_P3 1
#endif
#ifndef BOT_P3_SLOT
#define BOT_P3_SLOT 0x1c00
#endif
#ifndef BOT_P3_CUR0
#define BOT_P3_CUR0 2
#endif
/* a character id's place in the select's order (Guy, Dean, Lucia, Haggar) */
#define SEL_POS(id) ((id) == 4 ? 1u : (id) == 3 ? 2u : (id) == 2 ? 3u : 0u)


static int16_t s16(unsigned v) { return (int16_t)(uint16_t)v; }
static unsigned iabs(int v) { return v < 0 ? (unsigned)-v : (unsigned)v; }
/* t % m (m < 65536) by two 32 / 16 divides (the 68000's DIVU), not libgcc's 32-bit remainder call: the high half's
 * remainder, then that and the low half (its quotient fits 16 bits) */
static inline unsigned umod(uint32_t t, unsigned m)
{
	if (t < (uint32_t)m << 16) {                       /* (the speed pass 8: the quotient fits 16 bits: one divide) */
		uint32_t y = t;
		__asm__("divu.w %1,%0" : "+d"(y) : "d"((uint16_t)m) : "cc");
		return y >> 16;
	}
	uint32_t h = t >> 16, x;
	__asm__("divu.w %1,%0" : "+d"(h) : "d"((uint16_t)m) : "cc");
	x = (h & 0xffff0000u) | (t & 0xffff);
	__asm__("divu.w %1,%0" : "+d"(x) : "d"((uint16_t)m) : "cc");
	return x >> 16;
}
static inline uint32_t mulu16(unsigned a, unsigned b)   /* a 16 x 16 product (MULU: no libgcc call) */
{
	uint32_t x = a & 0xffff;
	__asm__("mulu.w %1,%0" : "+d"(x) : "d"((uint16_t)b) : "cc");
	return x;
}
static inline unsigned umod16(unsigned t, unsigned m)    /* t < 65536: one divide */
{
	uint32_t x = t & 0xffff;
	__asm__("divu.w %1,%0" : "+d"(x) : "d"((uint16_t)m) : "cc");
	return x >> 16;
}

/* one player (slot 0x0500 / 0x0600) in play: the active-high byte R L D U B1 B2 B3 */
static unsigned hunt(unsigned slot, uint32_t t)
{
	if (!(r8(slot) & 1)) return 0;
	int px = s16(r16(slot + 0x34)), py = s16(r16(slot + 0x36));
	unsigned best = 0xffffffffu; int bx = 0, by = 0;
	for (unsigned s = 0x0700; s <= 0x0a00; s += 0x100) {
		if (!(r8(s) & 1) || r16(s + 0x58) == 0) continue;
		int dx = s16(r16(s + 0x34) - (unsigned)px), dy = s16(r16(s + 0x36) - (unsigned)py);
		unsigned d = iabs(dx) + iabs(dy);
		if (d < best) { best = d; bx = dx; by = dy; }
	}
	/* stuck (the player has not moved for 120 frames while hunting: an enemy waiting where the player can't go):
	 * 120 frames the camera's way */
	static int16_t lastx[3], lasty[3];                  /* (small: the work RAM is nearly full) */
	static uint8_t still[3], roam[3], tries[3];
	unsigned w = slot == 0x0600 ? 1 : slot == 0x0500 ? 0 : 2;
	if (px == lastx[w] && py == lasty[w]) still[w]++; else still[w] = 0;
	lastx[w] = (int16_t)px; lasty[w] = (int16_t)py;
	if (still[w] > 120) { roam[w] = 120; still[w] = 0; tries[w]++; }   /* each time stuck: the next way */
	unsigned m = r8(0x0d83), go = !(m & 0x02) ? 0x01 : !(m & 0x04) ? 0x08 : !(m & 0x08) ? 0x04 : !(m & 0x01) ? 0x02 : 0x01;
	if (roam[w]) {
		static const uint8_t ways[4] = { 0x02, 0x01, 0x04, 0x08 };   /* left, right, down, up */
		roam[w]--;
		return (umod16(tries[w], 5) ? ways[umod16(tries[w], 5) - 1] : go) | (umod(t, 30) < 2 ? 0x10 : 0);
	}
	if (best == 0xffffffffu)                            /* no enemy: the way the camera is free (the GO arrow's) */
		return go | (umod(t, 30) < 2 ? 0x10 : 0);
	unsigned toward = bx < 0 ? 0x02 : 0x01, away = bx < 0 ? 0x01 : 0x02, k = 0;
	if (by < -0x50) k |= 0x08; else if (by > 0x50) k |= 0x04;
	if (iabs(bx) > 0x2c0) k |= toward;
	else if (iabs(bx) < 0x100) k |= away;                /* too close: step back */
	else {
		unsigned r = umod(t, 600);                        /* (600: a multiple of 24, 6 and 300) */
		/* (r < 600: r / 24 and r / 6 by 16 x 16 products, exact there) */
		if (r - 24 * (mulu16(r, 2731) >> 16) == 0) k |= toward;   /* face it */
		if (iabs(by) <= 0x60 && r - 6 * (mulu16(r, 10923) >> 16) < 2) k |= 0x10;
		if ((r >= 300 ? r - 300 : r) == 150) k |= 0x20 | toward;
	}
	return k;
}

static uint32_t demo_f;
unsigned bot_demo_pad(unsigned slot)
{
	if (slot == 0x0500) demo_f++;
	return hunt(slot, demo_f + (slot == 0x0600 ? 13 : slot == 0x0500 ? 0 : 27));
}
#ifdef BOT
static uint32_t f;                                      /* frames (bot_in2 calls) */
/* Right presses (4 frames on, 12 off) from frame `from` of the script, n of them */
static unsigned rights(uint32_t t, uint32_t from, unsigned n)
{
	return t >= from && t < from + 16 * n && (t - from) % 16 < 4 ? 0x01 : 0;
}
#define SCREEN_ID (*(volatile uint16_t *)0xFFF81C)
#define CREDITS (*(volatile uint16_t *)0xFFF81E)
enum { SCR_GAME, SCR_NOTICE, SCR_TITLE, SCR_DEMO, SCR_SCORES, SCR_SELECT, SCR_CONTINUE, SCR_OVER, SCR_ENTRY,
	SCR_TEST, SCR_INTRO, SCR_MENU };                    /* (arcade.c's) */
static unsigned scr_seen = 0xffff;
static uint32_t scr_t;                                  /* frames into the screen shown */
static unsigned nplayers(void)
{
	unsigned n = 1;
#ifdef BOT_CHAR2
	n++;
#endif
#ifdef BOT_CHAR3
	n++;
#endif
	return n;
}
/* the screen's script: t frames into it; the keys of player k (active high), and the system bits (IN2 inverted) */
static unsigned tap(uint32_t t, uint32_t at) { return t >= at && t < at + 4; }
static unsigned screen_keys(unsigned k, uint32_t t)
{
	unsigned s = SCREEN_ID;
	if (s == SCR_NOTICE) return k == 0 && tap(t % 60, 30) ? 0x10 : 0;
	if (s == SCR_SELECT) {
		static const uint8_t start[3] = { 0, 3, 2 };
		unsigned id = k == 0 ? BOT_CHAR1 :
#ifdef BOT_CHAR2
			k == 1 ? BOT_CHAR2 :
#endif
#ifdef BOT_CHAR3
			k == 2 ? BOT_CHAR3 :
#endif
			0;
		if (!id) return 0;
		return rights(t, 40 + 4 * k, (SEL_POS(id) + 4 - start[k]) & 3);
	}
	if (s == SCR_ENTRY) return tap(t % 40, 20) ? 0x10 : 0;
	if (s == SCR_MENU) return k == 0 ? rights(t, 30, BOT_MENU) : 0;
	return 0;
}
static unsigned screen_sys(uint32_t t)
{
	unsigned s = SCREEN_ID, st = 0, n = nplayers();
	if (s == SCR_TITLE || s == SCR_DEMO || s == SCR_SCORES) {
		if (CREDITS < n) { if (tap(t % 20, 4)) st |= 0x1000; }            /* a coin each */
		else if (tap(t % 120, 60)) {
			st |= 0x100;
#ifdef BOT_CHAR2
			st |= 0x200;
#endif
#ifdef BOT_CHAR3
			st |= 0x400;
#endif
		}
	} else if (s == SCR_SELECT) {
		if (tap(t, 150) || tap(t, 190) || tap(t, 230)) st |= 0x100;   /* (then the CPU partners' cards: P1 picks them) */
#ifdef BOT_CHAR2
		if (tap(t, 160)) st |= 0x200;
#endif
#ifdef BOT_CHAR3
		if (tap(t, 170)) st |= 0x400;
#endif
	} else if (s == SCR_MENU) {
		if (tap(t, 30 + 16 * BOT_MENU + 20)) st |= 0x100;   /* (the choice taken) */
	} else if (s == SCR_CONTINUE) {
		if (!CREDITS) { if (tap(t % 20, 4)) st |= 0x1000; }
		else if (tap(t % 60, 30)) {
			st |= 0x100;
#ifdef BOT_CHAR2
			st |= 0x200;
#endif
#ifdef BOT_CHAR3
			st |= 0x400;
#endif
		}
	}
	return st;
}
static int at_screen(void) { return SCREEN_ID != SCR_GAME && SCREEN_ID != SCR_DEMO; }
unsigned bot_in0(void)
{
	/* (scr_t is the last screen's until IN2's read below this frame's turns it: a new screen's first frame reads 0,
	 * else the select's first frame saw the title's count and could press a phantom Right) */
	uint32_t t = SCREEN_ID == scr_seen ? scr_t : 0;
	if (at_screen()) return ~(screen_keys(0, t) | screen_keys(1, t) << 8) & 0xffff;
	unsigned p1 = hunt(0x0500, f), p2 = hunt(0x0600, f + 13);
	return ~(p1 | p2 << 8) & 0xffff;
}
unsigned bot_in1(void)                                   /* P3: IN1 bits 0-7 (bits 8-15 left released) */
{
	unsigned p3 = 0;
#ifdef BOT_P3
	if (at_screen()) p3 = screen_keys(2, SCREEN_ID == scr_seen ? scr_t : 0);
	else p3 = hunt(BOT_P3_SLOT, f + 27);
#endif
	return ~p3 & 0xffff;
}
#ifdef BOT_KEEP
static void keep(void)
{
#ifdef BOT_P3
	static const unsigned slots[3] = { 0x0500, 0x0600, BOT_P3_SLOT };   /* (P3 too in 3P builds) */
	for (unsigned i = 0; i < 3; i++)
#else
	static const unsigned slots[2] = { 0x0500, 0x0600 };
	for (unsigned i = 0; i < 2; i++)
#endif
		if ((r8(slots[i]) & 1) && r8(slots[i] + 0x15) < 3) w8(slots[i] + 0x15, 3);
}
#endif
#ifdef BOT_DRAIN
#ifndef BOT_DRAIN_TO
#define BOT_DRAIN_TO 0xffffffffu
#endif
static void drain(void)
{
	if (f < BOT_DRAIN || f >= BOT_DRAIN_TO) return;
#ifdef BOT_P3
	static const unsigned slots[3] = { 0x0500, 0x0600, BOT_P3_SLOT };
	for (unsigned i = 0; i < 3; i++) {
#else
	static const unsigned slots[2] = { 0x0500, 0x0600 };
	for (unsigned i = 0; i < 2; i++) {
#endif
		unsigned s = slots[i];
		if (!(r8(s) & 1)) continue;
#ifdef BOT_DRAIN_SLOT
		if (s != BOT_DRAIN_SLOT) continue;            /* (that slot only: e.g. $0600, a human who took a CPU's seat) */
#endif
		if (r8(s + 0x15)) w8(s + 0x15, 0);
		unsigned h = r16(s + 0x58);
		if (h > 1 && h < 0x8000) w16(s + 0x58, 1);
	}
}
#endif

#ifdef BOT_AREA_OUT
/* BOT_AREA_OUT = n: from frame n, at the first frame of play, the area ends ($0406 = the next area) with every live
 * player at 0 lives and 0 health: the last life lost as the area ends, so nobody plays on (flow_next's continue:
 * arcade_continue_restart), as mame_play.lua's AREA_OUT_AT; BOT_AREA_OUT_N = k times, BOT_AREA_OUT_EVERY frames
 * apart (default 3000) */
#ifndef BOT_AREA_OUT_N
#define BOT_AREA_OUT_N 1
#endif
#ifndef BOT_AREA_OUT_EVERY
#define BOT_AREA_OUT_EVERY 3000
#endif
static void area_out(void)
{
	static uint8_t n;
	if (n >= BOT_AREA_OUT_N || SCREEN_ID != SCR_GAME || f < BOT_AREA_OUT + (uint32_t)n * BOT_AREA_OUT_EVERY) return;
	n++;
#ifdef BOT_P3
	static const unsigned slots[3] = { 0x0500, 0x0600, BOT_P3_SLOT };
	for (unsigned i = 0; i < 3; i++)
#else
	static const unsigned slots[2] = { 0x0500, 0x0600 };
	for (unsigned i = 0; i < 2; i++)
#endif
		if (r8(slots[i]) & 1) { w8(slots[i] + 0x15, 0); w16(slots[i] + 0x58, 0); }
	w8(0x0406, (r8(0x1f03) + 1) & 0x7f);
}
#endif

#ifdef BOT_WEAPON
/* BOT_WEAPON = kind: P1 given that weapon (+14: 1 the pipe, 2 the nunchaku, 3, 4 the thrown one) at a frame's start
 * whenever it is in play, holds none and no weapon (a small object of kind 1-4) is out, as Mesen's SET_AT did for
 * wset: its next moves are the weapon's and a hit knocks it out (a small object), again and again; by the game's own
 * frames, so two builds play the same game whatever their load */
static void weapon(void)
{
	if (!(r8(0x0500) & 1) || r8(0x0514)) return;
	for (unsigned s = 0x0b00; s != 0x0c80; s += 0x30) if (r8(s) >= 1 && r8(s) <= 4) return;
	w8(0x0514, BOT_WEAPON);
}
#endif

unsigned bot_in2(void)
{
	f++;
#ifdef BOT_DRAIN
	drain();
#endif
#ifdef BOT_KEEP
	keep();
#endif
#ifdef BOT_AREA_OUT
	area_out();
#endif
#ifdef BOT_WEAPON
	weapon();
#endif
	if (SCREEN_ID != scr_seen) { scr_seen = SCREEN_ID; scr_t = 0; } else scr_t++;
	unsigned st = 0;
	if (at_screen() || SCREEN_ID == SCR_DEMO) st = screen_sys(scr_t);
	else {                                               /* in play: a player counting in its HUD box (+92 = 1: two or
		                                                 * three humans, no continue screen) answers as on the
		                                                 * screen: a coin, its Start (the HUD's select), Start again */
		static const uint16_t slots[3] = { 0x0500, 0x0600, 0x1c00 };
		for (unsigned k = 0; k < 3; k++) {
			unsigned o = slots[k];
			if ((r8(o) & 1) || (r8(o + 0x92) & 0x0f) == 0 || (r8(o + 0x92) & 0x0f) > 2) continue;
			if (!CREDITS) { if (tap(f % 20, 4)) st |= 0x1000; }
			else if (tap(f % 60, 30)) st |= 0x100u << k;
			break;
		}
	}
#ifdef BOT_P2_JOIN
	/* a coin, then Start opens the in-game select ($6B28), a second Start takes the character shown ($6C69) */
	else if (f >= BOT_P2_JOIN - 60 && f < BOT_P2_JOIN - 56) st |= 0x1000;
	else if ((f >= BOT_P2_JOIN && f < BOT_P2_JOIN + 4) || (f >= BOT_P2_JOIN + 60 && f < BOT_P2_JOIN + 64)) st |= 0x200;
#endif
#ifdef BOT_P3_JOIN
	/* P3's Start in play at n and n + 60 (a 3-player cabinet: P3's in-game join, or a COM P3's take-over);
	 * BOT_P3_JOIN_COIN: a coin first, at n - 30 */
	if (!at_screen() && SCREEN_ID != SCR_DEMO) {
#ifdef BOT_P3_JOIN_COIN
		if (f >= BOT_P3_JOIN - 30 && f < BOT_P3_JOIN - 26) st |= 0x1000;
#endif
		if ((f >= BOT_P3_JOIN && f < BOT_P3_JOIN + 4) || (f >= BOT_P3_JOIN + 60 && f < BOT_P3_JOIN + 64)) st |= 0x400;
	}
#endif
	return ~st & 0xffff;
}
/* kept for builds that still call them: the frame count now lives in bot_in2 */
void bot_frame(void) { }
unsigned bot_in2_continue(unsigned t) { (void)t; return bot_in2(); }
#endif
