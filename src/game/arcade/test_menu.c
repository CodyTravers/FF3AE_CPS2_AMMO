/* The test / service menu's logic (test_menu.h): FF2AE's, Mega Man's controls (player 1's stick up and down and
 * button 1 in the menu; 1P START with 2P START leaves a screen; the sound test's code by player 1's stick, button 1
 * sends it, button 2 stops; the output test's buttons drive the counters; the DIP guide's values by player 1's stick
 * and buttons). On CPS-2 the guide is the setting itself (no switches to match). */
#include "test_menu.h"
#include "dips.h"

#define P_RIGHT 0x01
#define P_LEFT 0x02
#define P_DOWN 0x04
#define P_UP 0x08
#define P_B1 0x10
#define P_B2 0x20
#define START_BOTH (TM_SYS_START1 | TM_SYS_START2)

void tm_init(TestMenu *t)
{
	uint8_t *b = (uint8_t *)t;
	for (unsigned i = 0; i < sizeof *t; i++) b[i] = 0;
	t->screen = TM_MENU;
	t->redraw = 1;
	t->sound = -1;
	t->prev_sys = 0xFFFF;                     /* what is held on entry is not a press */
	t->prev_pad[0] = t->prev_pad[1] = t->prev_pad[2] = 0xFF;
}

void tm_back(TestMenu *t)
{
	t->screen = TM_MENU;
	t->redraw = 1;
}

/* a direction's press, or its repeat while held (the sound code) */
static int dir_step(TestMenu *t, uint8_t held_dirs, uint8_t pressed, uint8_t dir)
{
	if (pressed & dir) { t->held_dir = dir; t->held = 0; return 1; }
	if (!(held_dirs & dir) || t->held_dir != dir) return 0;
	if (++t->held < TM_REPEAT_FIRST) return 0;
	if (t->held >= TM_REPEAT_FIRST + TM_REPEAT_EVERY) t->held = TM_REPEAT_FIRST;
	return t->held == TM_REPEAT_FIRST;
}

static void leave_screen(TestMenu *t)
{
	if (t->screen == TM_SOUND) t->sound = 0x00;               /* the sound test's sounds stopped */
	t->screen = TM_MENU;
	t->redraw = 1;
}

void tm_frame(TestMenu *t, const TestInput *in, uint8_t dsw[3], uint8_t opt[TM_OPT_ROWS])
{
	uint16_t sys_new = (uint16_t)(in->sys & ~t->prev_sys);
	uint8_t p1 = (uint8_t)(in->pad[0] & ~t->prev_pad[0]), p2 = (uint8_t)(in->pad[1] & ~t->prev_pad[1]),
		p3 = (uint8_t)(in->pad[2] & ~t->prev_pad[2]);
	int both = (in->sys & START_BOTH) == START_BOTH && (sys_new & START_BOTH);
	t->sound = -1;
	if (t->ctr[0]) t->ctr[0]--;
	if (t->ctr[1]) t->ctr[1]--;
	switch (t->screen) {
	case TM_MENU:
		if (p1 & P_UP) { t->cursor = (uint8_t)(t->cursor ? t->cursor - 1 : TM_ITEMS - 1); t->redraw |= 2; }
		if (p1 & P_DOWN) { t->cursor = (uint8_t)(t->cursor == TM_ITEMS - 1 ? 0 : t->cursor + 1); t->redraw |= 2; }
		if (p1 & P_B1) {
			if (t->cursor == TM_ITEMS - 1) { t->exit = 1; break; }   /* 9 EXIT */
			t->screen = (uint8_t)(TM_INPUT + t->cursor);
			t->redraw = 1;
			if (t->screen == TM_OUTPUT) { t->lock = 0; t->ctr[0] = t->ctr[1] = 0; }
			if (t->screen == TM_DIP || t->screen == TM_PARTNER) t->dip_cur = 0;
		}
		break;
	case TM_INPUT:
	case TM_COLOR:
	case TM_DOT:
		if (both) leave_screen(t);
		break;
	case TM_OUTPUT:
		if (p1 & P_B1) t->lock ^= 1;             /* FF2AE's: SHOT1 a slot's coin lock, SHOT2 a counter */
		if (p2 & P_B1) t->lock ^= 2;
		if (p3 & P_B1) t->lock ^= 4;
		if (p1 & P_B2) t->ctr[0] = TM_COUNTER_TIME;
		if (p2 & P_B2) t->ctr[1] = TM_COUNTER_TIME;
		if (both) leave_screen(t);
		break;
	case TM_SOUND: {
		uint8_t h = in->pad[0];
		if (dir_step(t, h, p1, P_UP)) t->code = (uint8_t)(t->code + 0x01);
		if (dir_step(t, h, p1, P_DOWN)) t->code = (uint8_t)(t->code - 0x01);
		if (dir_step(t, h, p1, P_RIGHT)) t->code = (uint8_t)(t->code + 0x10);
		if (dir_step(t, h, p1, P_LEFT)) t->code = (uint8_t)(t->code - 0x10);
		if (p1 & P_B1) t->sound = t->code;          /* REQUEST */
		if (p1 & P_B2) t->sound = 0x00;             /* STOP */
		if (both) leave_screen(t);
		t->redraw |= (p1 & (P_UP | P_DOWN | P_LEFT | P_RIGHT)) || (in->pad[0] & (P_UP | P_DOWN | P_LEFT | P_RIGHT)) ? 4 : 0;
		break;
	}
	case TM_DIP: {
		int k = t->dip_cur, n = dip_values(k), v = dip_live(k, dsw);
		if (p1 & P_UP) { t->dip_cur = (uint8_t)(k ? k - 1 : DIP_ITEMS - 1); t->redraw |= 2; }
		if (p1 & P_DOWN) { t->dip_cur = (uint8_t)(k == DIP_ITEMS - 1 ? 0 : k + 1); t->redraw |= 2; }
		if (p1 & (P_RIGHT | P_B1)) { dip_set(k, (v + 1) % n, dsw); t->dip_changed = 1; t->redraw |= 2; }
		if (p1 & (P_LEFT | P_B2)) { dip_set(k, (v + n - 1) % n, dsw); t->dip_changed = 1; t->redraw |= 2; }
		if (both) leave_screen(t);
		break;
	}
	case TM_PARTNER: {                                        /* the DIP guide's controls on the two rows */
		int k = t->dip_cur, v = opt[k];
		if (p1 & P_UP) { t->dip_cur = (uint8_t)(k ? k - 1 : TM_OPT_ROWS - 1); t->redraw |= 2; }
		if (p1 & P_DOWN) { t->dip_cur = (uint8_t)(k == TM_OPT_ROWS - 1 ? 0 : k + 1); t->redraw |= 2; }
		if (p1 & (P_RIGHT | P_B1)) { opt[k] = (uint8_t)((v + 1) % TM_OPT_VALUES); t->dip_changed = 1; t->redraw |= 2; }
		if (p1 & (P_LEFT | P_B2)) { opt[k] = (uint8_t)((v + TM_OPT_VALUES - 1) % TM_OPT_VALUES); t->dip_changed = 1; t->redraw |= 2; }
		if (both) leave_screen(t);
		break;
	}
	default:                                                  /* TM_MEMORY: the platform's */
		break;
	}
	t->prev_sys = in->sys;
	t->prev_pad[0] = in->pad[0]; t->prev_pad[1] = in->pad[1]; t->prev_pad[2] = in->pad[2];
}
