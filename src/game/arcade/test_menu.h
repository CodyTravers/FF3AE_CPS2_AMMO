/* The test / service menu's logic, reused from FF2AE (ff2-arcade-cps1 game/arcade/test_menu.c, docs/m6_test_menu.md:
 * Mega Man: The Power Battle's test mode with three players, three coin slots and the DIP sheet), on CPS-2: the
 * board has no DIP switches, so the DIP SWITCH screen edits the settings bytes (dips.h, kept in the EEPROM by the
 * platform) and leaving it saves them; the coin lockouts are the board's own. It holds no hardware: each frame the
 * platform passes the inputs, plays `sound`, drives the counters and draws the screen (redraw). The memory check
 * is the platform's (TM_MEMORY): it calls tm_back when done. Freestanding C. */
#pragma once
#include <stdint.h>

/* screens: the menu's items 1-8 in order after TM_MENU; 9 EXIT is not a screen. TM_PARTNER (FF3AE's, not FF2AE's):
 * the CPU partners (docs/partner.md), its two rows in opt[] (tm_frame): CPU PARTNERS, PARTNER LEVEL */
enum { TM_MENU, TM_INPUT, TM_OUTPUT, TM_SOUND, TM_COLOR, TM_DOT, TM_DIP, TM_MEMORY, TM_PARTNER };
#define TM_ITEMS 9
#define TM_OPT_ROWS 2
#define TM_OPT_VALUES 3           /* each row: 0-2 (OFF / P2 / P2+P3; WEAK / NORMAL / STRONG) */
#define TM_COUNTER_TIME 7         /* frames a counter is driven (Mega Man's output test) */
#define TM_REPEAT_FIRST 20        /* a held direction repeats after this many frames, */
#define TM_REPEAT_EVERY 4         /* then every this many */

/* one frame of inputs, active high: pad k R L D U B1 B2 B3 (bits 0-6); sys: bits 0-2 coins 1-3, 4-6 starts 1-3,
 * 7 service coin, 8 the test switch */
#define TM_SYS_START1 0x10
#define TM_SYS_START2 0x20
typedef struct {
	uint16_t sys;
	uint8_t pad[3];
} TestInput;

typedef struct {
	uint8_t screen;               /* TM_* */
	uint8_t cursor;               /* the menu's item, 0-7 */
	uint8_t dip_cur;              /* the DIP guide's item */
	uint8_t ctr[2];               /* output test: frames counter 1 / 2 is still driven */
	uint8_t held;                 /* frames the direction in `held_dir` has been held */
	uint8_t held_dir;
	uint8_t redraw;               /* the whole screen is to be drawn (bit 1: only the cursor) */
	uint8_t exit;                 /* leave test mode */
	uint8_t dip_changed;          /* the DIP screen changed a value (the platform saves on leaving it) */
	uint8_t code;                 /* the sound test's code */
	int16_t sound;                /* a sound command to send this frame, -1 none */
	uint16_t prev_sys;
	uint8_t prev_pad[3];
	uint8_t lock;                 /* output test: bit k coin slot k + 1 locked out (FF2AE's COIN LOCK items; last:
	                               * the struct's size as before, 20) */
} TestMenu;

void tm_init(TestMenu *t);
/* dsw: the settings bytes (dips.h), changed by the DIP screen; opt: the CPU PARTNERS screen's values (0-2 each),
 * changed there (dip_changed set by either) */
void tm_frame(TestMenu *t, const TestInput *in, uint8_t dsw[3], uint8_t opt[TM_OPT_ROWS]);
void tm_back(TestMenu *t);        /* the platform's check is done: the menu again */
