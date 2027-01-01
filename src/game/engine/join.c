/* An absent player's slot ($C0:6993, the character task of a player slot that is not playing): PRESS START
 * blinking in the HUD, and on Start (with a credit left in $1F58) the character select (Left / Right, skipping
 * the partner's character (the arcade's DUP_OK: none skipped), a 10-step countdown that confirms by itself), then the player is set up from the
 * options and goes on as a character task ($C0:4E7E). +92 is the mode: 0 PRESS START, 1 the continue countdown
 * (a player out of lives while the partner plays: op $25), 2 the select, 3 waiting while the partner is scripted or a stage event runs, 4 no credit.
 * Texts go to the BG3 queue at $1300 ($1E4A / $1E53), as the SNES has them (tables at $C0:6E96). */
#include "p3.h"
#include "join.h"
#include "chr.h"
#include "mem.h"
#include "obj.h"
#include "spawn.h"

static int queue_busy(void) { return (r16(0x1e53) | r16(0x1e4a) | r16(0x0fc0)) != 0; }

/* $C0:6D51: the slot's input as a code (its HUD position into $0006): 6 while the partner is scripted or a stage
 * event runs, 0 when the game is paused ($0400 bit 0), else Start 1, Left 2, Right 3, Up 4, Down 5, none 0 */
static unsigned input(unsigned o)
{
	w16(0x0006, o == 0x0500 ? 0x5c61 : o == 0x0600 ? 0x5c72 : 0x5c61 + 0x400);   /* (P3: its own map, main.c) */
	if (r16(o16(o, 0x9b)) & 0x0008) return 6;
	if ((r16(0x0424) | r16(0x0426)) & 0x00ff) return 6;
	if (r16(0x0400) & 0x0001) return 0;
	unsigned p = o16(o, 0x26);
	if (p & 0x1000) return 1;
	if (p & 0x0200) return 2;
	if (p & 0x0100) return 3;
	if (p & 0x0800) return 4;
	if (p & 0x0400) return 5;
	return 0;
}

/* $C0:6DC9: blank the slot's HUD text box (entry x of the table) through $1E53; 1 when the queue is busy */
static int box_clear(unsigned x)
{
	if (queue_busy()) return 1;
	w16(0x1e53, 0x1300);
	w8(0x1e55, 0);
	unsigned y = 0x1300, h = r16(0x0006);
	w16(y, cart16(0xc06e96 + x));
	w16(y + 2, cart16(0xc06e98 + x));
	w16(y + 4, cart16(0xc06e9a + x) + h);
	w16(y + 6, 6);
	w16(y + 8, 1);
	w16(y + 10, 0x02c2 + h);
	w16(y + 12, 0);
	return 0;
}

/* $C0:6E21: a text (entry x: blocks of size, size, position, attribute, characters up to $40; a 0 word ends)
 * through $1E4A; 1 when the queue is busy */
static int text(unsigned x)
{
	if (queue_busy()) return 1;
	w16(0x1e4a, 0x1300);
	w8(0x1e4c, 0);
	unsigned y = 0x1300;
	for (;;) {
		unsigned w = cart16(0xc06e96 + x);
		if (!w) break;
		w16(y, w);
		w16(y + 2, cart16(0xc06e98 + x));
		w16(y + 4, (cart16(0xc06e9a + x) + r16(0x0006)) & 0xFFFF);
		y += 6;
		x += 6;
		w8(0x0000, cart8(0xc06e96 + x));
		x++;
		for (unsigned b; (b = cart8(0xc06e96 + x)) != 0x40; x++) {
			w8(y, b);
			w8(y + 1, r8(0x0000));
			y += 2;
		}
		x++;
	}
	w16(y, 0);
	return 0;
}

/* the character c is the partner's (+9B; the SNES's test) or, with three players (arcade), a present player's; never
 * with DUP_OK (arcade: duplicates allowed) */
static int taken(unsigned o, unsigned c)
{
	if (r8(DUP_OK)) return 0;
	if ((r8(o16(o, 0x9b) + 1) & 0x3f) == c) return 1;
#if ARCADE_3P
	if (p3_game()) {
		static const uint16_t slot[3] = { 0x0500, 0x0600, P3 };
		for (int k = 0; k < 3; k++)
			if (slot[k] != o && (r8(slot[k]) & 1) && (r8(slot[k] + 1) & 0x3f) == c) return 1;
	}
#endif
	return 0;
}

static uint32_t join_slice(uint32_t resume);
uint32_t join_task(uint32_t resume)
{
#if ARCADE_3P
	unsigned to = task_obj();
	if (to == P3 || (to == 0x0600 && r8(JOIN_APART))) {   /* (arcade) P3's select / countdown state apart; P2's
		                                                   * too while JOIN_APART (two humans out at once) */
		unsigned c = to == P3 ? P3_JOIN : P2_JOIN;
		uint8_t keep[5];
		for (int i = 0; i < 5; i++) { keep[i] = (uint8_t)r8(0x0455 + i); w8(0x0455 + i, r8(c + i)); }
		uint32_t y = join_slice(resume);
		for (int i = 0; i < 5; i++) { w8(c + i, r8(0x0455 + i)); w8(0x0455 + i, keep[i]); }
		return y;
	}
#endif
	return join_slice(resume);
}
static uint32_t join_slice(uint32_t resume)
{
	unsigned o = task_obj();
	unsigned c;
	switch (resume) {
	case 0xc06993: goto top;
	case 0xc069ff: c = input(o); goto start_code;
	case 0xc06a1a: c = input(o); if (c) goto start_code; goto start_text;
	case 0xc06b84: input(o); goto sel_name;
	case 0xc06b8d: c = input(o); goto sel_code;
	case 0xc06c52: c = input(o); if (c) goto sel_code; goto sel_text;
	case 0xc06b46: input(o); goto sel_box;
	case 0xc06bd8: c = input(o); if (c) goto sel_code; goto sel_digit;
	case 0xc06c3a: c = input(o); if (c) goto sel_code; goto sel_blank;
	case 0xc06cf1: return chr_task(0xc04e7e);
	case 0xc06d12: c = input(o); if (c == 6) return 0xc06d12; goto wait_over;
	case 0xc06d35: input(o); goto nc_box;
	case 0xc06d07: c = input(o); if (c != 6) goto wait_over; return 0xc06d12;   /* $6D07: the box was busy */
	case 0xc069d3: c = input(o);                   /* $69D3: the box busy: Start / an event still count */
		if (c == 6) { so8(o, 0x92, 3); goto top; }
		if (c == 1) { so8(o, 0x92, 2); goto top; }
		goto m0_box;
	case 0xc06a31: c = input(o); if (!c) goto next_blink; goto blink_box;   /* $6A31 */
	case 0xc06d48: input(o); goto nc_text;
	case 0xc06a82: input(o); goto cont_box;
	case 0xc06a95: input(o); goto cont_text;
	case 0xc06aa3: c = input(o); if (c == 1) goto cont_go; goto cont_tick;
	case 0xc06ac7: c = input(o); if (c == 1) goto cont_go; goto cont_digit;
	default: not_ported(resume);
	}
top:
	if (!r8(0x1f58)) goto no_credit;              /* $6D20 */
	if (r8(0x041b) & 0x40) { so8(o, 0x01, 0); return 0; }   /* $69A4: the stage's end: the slot's task ends */
	switch (o8(o, 0x92) & 0x0f) {
	case 0:                                         /* $69C0: PRESS START */
		input(o);
		goto m0_box;
	case 1:                                         /* $6A4D: the continue countdown (a partner plays on) */
		if (!r8(0x1f58)) { so8(o, 0x01, 0); so8(o, 0x92, 4); goto top; }
		input(o);
		w8(0x0455, 1);
		w8(0x0457, 0x0a);
		w8(0x0459, ((o8(o, 0x01) - 2) & 0x03) + 1);   /* the select starts on the same character */
		goto cont_box;
	case 2:                                         /* $6B28: the character select */
		input(o);
		w8(0x0455, 0);
		w8(0x0457, 0x0a);
		w8(0x0458, 0);
		goto sel_box;
	case 3:                                         /* $6CF4: wait while the partner is scripted / an event runs */
		input(o);
		if (box_clear(0)) return 0xc06d07;
		return 0xc06d12;
	case 4:                                         /* $6D20: no credit */
		goto no_credit;
	default:
		not_ported(cart16(0xc069b6 + (o8(o, 0x92) & 0x0f) * 2) | 0xc00000);
	}

m0_box:                                             /* $69C5 */
	if (box_clear(0)) return 0xc069d3;
	so8(o, 0x18, 0); so8(o, 0x19, 0); so8(o, 0x1a, 0); so8(o, 0x1b, 0);
	w8(0x0455, 0);
blink:                                              /* $69EB: PRESS START on ($0455 bit 5 clear) / off, $20 frames */
	if (r8(0x0455) & 0x1f) return 0xc069ff;
	if (r8(0x0455) & 0x20) {
	blink_box:                                      /* $6A23 */
		if (box_clear(0x0c)) return 0xc06a31;
		goto next_blink;
	}
start_text:
	if (text(0x0c)) return 0xc06a1a;
next_blink:
	w8(0x0455, r8(0x0455) + 1);
	goto blink;
start_code:
	if (c == 6) { so8(o, 0x92, 3); goto top; }
	if (c == 1) { so8(o, 0x92, 2); goto top; }
	goto next_blink;

sel_box:
	if (box_clear(0)) return 0xc06b46;
	w8(0x0000, 1);
sel_step:                                           /* $6B50: the next / previous character, not the partner's */
	do {
		w8(0x0459, (((r8(0x0459) - 1 + r8(0x0000)) & 0x03) + 1));
	} while (taken(o, r8(0x0459)));
sel_name:
	if (text(cart16(0xc06ef3 + (r8(0x0459) - 1) * 2))) return 0xc06b84;
	return 0xc06b8d;
sel_code:                                           /* $6B90 */
	if (c == 6) { so8(o, 0x92, 3); goto top; }      /* $6C62: the partner scripted / an event: wait */
	if (c == 1) goto confirm;
	if (c == 2) { w8(0x0000, 0xff); goto sel_step; }
	if (c == 3) { w8(0x0000, 1); goto sel_step; }
	w8(0x0458, r8(0x0458) - 1);
	if (r8(0x0458) & 0x80) {                        /* a second: the countdown */
		if (((r8(0x0457) - 1) & 0x80)) goto confirm;   /* $6BBF: run out: the character shown is taken */
		w8(0x0458, 0x3c);
	sel_digit:
		if (queue_busy()) return 0xc06bd8;
		w16(0x0457, r16(0x0457) - 1);
		w16(0x1e4a, 0x1300);
		w8(0x1e4c, 0);
		w16(0x1300, 1);
		w16(0x1302, 1);
		w16(0x1304, r16(0x0006) + 0x2b);
		w16(0x1306, (r8(0x0457) + 0x2030) & 0xFFFF);
		w16(0x1308, 0);
	}
	if (!(r8(0x0455) & 0x1f)) {                     /* the name blinks */
		if (r8(0x0455) & 0x20) {
		sel_blank:
			if (box_clear(0x34)) return 0xc06c3a;
		} else {
		sel_text:
			if (text(0x34)) return 0xc06c52;
		}
	}
	w8(0x0455, r8(0x0455) + 1);
	return 0xc06b8d;

confirm:                                            /* $6C69: a credit spent, the player in */
	if (box_clear(0x06)) not_ported(0xc06c73);
	w8(0x1f58, r8(0x1f58) - 1);
	so8(o, 0x92, 1);
	if (o == 0x0500) {                              /* $6C8B */
		w8(0x1f2a, 0x47);
		so8(o, 0x58, 0);
		w8(0x1f28, 0x05);
		so8(o, 0x15, 0x05);
		so8(o, 0x04, 0x01);
	} else if (ARCADE_3P && o == P3) {              /* (arcade: P3, with P1's player bit) */
		w8(P3_HEALTH, 0x47);
		so8(o, 0x58, 0);
		w8(P3_LIVES, 0x05);
		so8(o, 0x15, 0x05);
		so8(o, 0x04, 0x01);
	} else {
		w8(0x1f2c, 0x47);
		so8(o, 0x58, 0);
		w8(0x1f29, 0x05);
		so8(o, 0x15, 0x05);
		so8(o, 0x04, 0x02);
	}
	so8(o, 0x01, r8(0x0459));
	so8(o, 0x8e, 0);
	so8(o, 0x8d, 0);
	so8(o, 0x00, 0x01);
	so8(o, 0x11, 0);
	so8(o, 0xaa, 0);
	so8(o, 0x91, 0x01);
	chr_init(o);
	so8(o, 0x03, 0x15);
	set8(o + 0x07, 0x20);
	so16(o, 0x34, r16(0x0d84) + 0x0800);
	so16(o, 0x36, r16(0x0d86) + 0x0c00);
	so16(o, 0x38, 0);
	return 0xc06cf1;

cont_box:
	if (box_clear(0)) return 0xc06a82;
cont_text:
	if (text(0x21)) return 0xc06a95;                /* CONTINUE */
cont_tick:                                          /* $6A9A: a step of $3C frames */
	w8(0x0455, r8(0x0455) - 1);
	if (r8(0x0455)) return 0xc06aa3;
	w8(0x0457, r8(0x0457) - 1);
	if (r8(0x0457) & 0x80) {                        /* $6B15: run out: back to PRESS START */
		so8(o, 0x18, 0); so8(o, 0x19, 0); so8(o, 0x1a, 0); so8(o, 0x1b, 0);
		so8(o, 0x01, 0); so8(o, 0x16, 0); so8(o, 0x17, 0); so8(o, 0x92, 0);
		goto top;
	}
	w8(0x0455, 0x3c);
cont_digit:                                         /* $6AB6: the digit into the queue */
	if (queue_busy()) return 0xc06ac7;
	w16(0x1e4a, 0x1300);
	w8(0x1e4c, 0);
	w16(0x1300, 1);
	w16(0x1302, 1);
	w16(0x1304, r16(0x0006) + 0x2b);
	w16(0x1306, (r8(0x0457) + 0x2030) & 0xFFFF);
	w16(0x1308, 0);
	return 0xc06aa3;
cont_go:                                            /* $6B0C: Start: the select, a continue counted in the score */
	so8(o, 0x92, 2);
	so8(o, 0x18, o8(o, 0x18) + 1);
	goto top;

no_credit:                                          /* $6D20: no credit left: the box's text, the task ends */
	so8(o, 0x01, 0);
	input(o);
nc_box:
	if (box_clear(0)) return 0xc06d35;
nc_text:
	if (text(0x4a)) return 0xc06d48;
	return 0;

wait_over:                                          /* $6D19 */
	so8(o, 0x01, 0);
	so8(o, 0x92, 0);
	goto top;
}
