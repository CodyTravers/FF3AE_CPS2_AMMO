/* Between areas: what the main loop does when it leaves ($C0:1340) and the shell's choice of what comes next
 * ($C0:010E). The fades, the music hand-shakes and the cutscenes ($C0:EC0000 by $1F00) are the SNES's own shell
 * and are left to the platform (flow_next says which cutscene would run). */
#include "p3.h"
#include "flow.h"
#include "mem.h"

/* $C0:1340: an area is over: a player whose health ran out loses a life (or leaves), then both players' state
 * into the options block for the next area, the ending's character ($1F75), who plays on */
void area_end(void)
{
	if (r8(0x0507) & 0x20) w8(0x0558, 0x47);
	if (r8(0x0607) & 0x20) w8(0x0658, 0x47);
	for (unsigned p = 0x0500; p <= 0x0600; p += 0x100) {
		if (!(r8(p) & 1) || r16(p + 0x58)) continue;
		if (r8(p + 0x15)) {
			w8(p + 0x15, r8(p + 0x15) - 1);
			w16(p + 0x58, 0x0047);
		} else
			w8(p, 0);
	}
	static const struct { uint16_t opt, slot; uint8_t word; } keep[] = {
		{ 0x1f2a, 0x58, 1 }, { 0x1f2e, 0x16, 1 }, { 0x1f32, 0x1c, 1 }, { 0x1f50, 0x18, 1 }, { 0x1f52, 0x1a, 1 },
		{ 0x1f15, 0x01, 0 }, { 0x1f28, 0x15, 0 }, { 0x1f39, 0x9d, 0 }, { 0x1f0e, 0xaf, 0 } };
	static const uint16_t p2[] = { 0x1f2c, 0x1f30, 0x1f34, 0x1f54, 0x1f56, 0x1f16, 0x1f29, 0x1f3a, 0x1f0f };
	for (unsigned i = 0; i < sizeof keep / sizeof keep[0]; i++) {
		if (keep[i].word) w16(keep[i].opt, r16(0x0500 + keep[i].slot));
		else w8(keep[i].opt, r8(0x0500 + keep[i].slot));
	}
	for (unsigned i = 0; i < sizeof keep / sizeof keep[0]; i++) {
		if (keep[i].word) w16(p2[i], r16(0x0600 + keep[i].slot));
		else w8(p2[i], r8(0x0600 + keep[i].slot));
	}
#if ARCADE_3P
	if (p3_game()) {                          /* (arcade) P3 as the players: a life spent, its state kept */
		unsigned p = P3;
		if (r8(p + 0x07) & 0x20) w8(p + 0x58, 0x47);
		if ((r8(p) & 1) && !r16(p + 0x58)) {
			if (r8(p + 0x15)) { w8(p + 0x15, r8(p + 0x15) - 1); w16(p + 0x58, 0x0047); }
			else w8(p, 0);
		}
		w16(P3_HEALTH, r16(p + 0x58)); w16(P3_SUPER, r16(p + 0x16)); w16(P3_1C, r16(p + 0x1c));
		w16(P3_SCORE, r16(p + 0x18)); w16(P3_SCORE + 2, r16(p + 0x1a));
		if (r8(p + 0x01)) w8(P3_CHAR, r8(p + 0x01));
		w8(P3_IN, r8(p) & 1);
		w8(P3_LIVES, r8(p + 0x15)); w8(P3_9D, r8(p + 0x9d)); w8(P3_AF, r8(p + 0xaf));
	}
#endif
	unsigned x = r16(0x0453);
	if (x) w8(0x1f75, r8(x + 1) & 0x3f);      /* the ending's character: the player who last fought an enemy */
	if (r8(0x1f10) != 0xff) {
		unsigned a = r8(0x0500) & 5;
		w8(0x0000, a);
		w8(0x1f10, cart8(0xc01330 + (a | (r8(0x0600) & 5) << 1)));
	}
}

/* $C0:010E: after an area: the next area into $1F03 or the end. Returns the next step. */
int flow_next(void)
{
	unsigned old = r8(0x1f03);
	w8(0x0000, old);
	unsigned next = r8(0x0406);
	if (ARCADE_3P && p3_game() && r8(P3_IN) && !r8(P3_CPU) && (r8(0x1f10) & 0x80))
		w8(0x1f10, 0x04);                     /* (arcade) P1 and P2 out, P3 plays on: the mode "absent, absent" (a
		                                       * CPU P3 does not: the SNES's CPU partner alone at an area's end is
		                                       * nobody, $C0:1330's $FF) */
	if ((r8(0x1f10) & 0x80) || next == 0 || (next & 0x80)) {
		w8(0x1f0d, 0);                    /* $0195: nobody left: the continue screen (music off, $1F00 = $10) */
		return FLOW_CONTINUE;
	}
	w8(0x1f03, next);
	if (next >= 0x48) return FLOW_ENDING;
	if (old == 0x03 || old == 0x12 || old == 0x23) {
		w8(0x1f0d, 0);                    /* a cutscene ($1F00 = $20 / $21 / $22) between stages */
		if (old == 0x03 && r8(0x1ff9)) return FLOW_TITLE;
		if (r8(0x1f0a) & 0x08) not_ported(0xc00a67);
		return FLOW_STAGE_CLEAR;
	}
	if (r8(0x1f0a) & 0x08) not_ported(0xc00a67);
	return FLOW_NEXT_AREA;
}

/* $C0:01A7: after the continue screen ($EC:0000 with $1F00 = $10), which leaves $1F15 / $1F16 = the character of
 * each player who goes on (0: not): their score + 1 (the last digit counts the continues), who plays into $1F10
 * (the table at $C0:01DC), both players' health $47 and 5 lives, and the area ($1F03) again from its start.
 * 0 when nobody goes on (the shell's title, $002E). */
int continue_apply(void)
{
	unsigned x = 0;
	if (r8(0x1f15)) { x += 1; w8(0x1f50, r8(0x1f50) + 1); }
	if (r8(0x1f16)) { x += 2; w8(0x1f54, r8(0x1f54) + 1); }
	unsigned t = cart8(0xc001dc + x);
#if ARCADE_3P
	if (p3_game() && r8(P3_IN) && r8(P3_CPU) && (t & 0x80)) w8(P3_IN, 0);   /* (arcade) a CPU P3 goes on only
	                                                  * with a human: alone it is nobody, as the SNES's partner */
	if (p3_game() && r8(P3_IN)) {                 /* (arcade) P3 goes on (the platform's continue sets P3_IN) */
		if (!r8(P3_CPU)) w8(P3_SCORE, r8(P3_SCORE) + 1);   /* (a CPU partner takes no continue) */
		w8(P3_HEALTH, 0x47);
		w8(P3_LIVES, 5);
		if (t & 0x80) t = 0x04;                    /* only P3: the mode "absent, absent" */
	}
#endif
	if (t & 0x80) return 0;
	w8(0x1f10, t);
	w8(0x1f2a, 0x47); w8(0x1f2c, 0x47);
	w8(0x1f28, 5); w8(0x1f29, 5);
	return 1;
}
