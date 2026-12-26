/* The DIP sheet, reused from FF2AE (ff2-arcade-cps1 game/arcade/shell.h, shell.c shell_read_dips, test_menu.c
 * dip_items; its docs/arcade_hw.md "Proposed sheet"): arcade Final Fight's switches with C5 as Players. The three
 * banks are kept as switch bytes (On = 1) taken relative to Final Fight's factory positions, so all Off is the
 * factory setting (1 coin 1 credit, Normal, 2 lives, 100k, demo sounds, continues, 2 players). CPS-2 has no DIP
 * switches: the bytes live in the board's EEPROM (game/hw/eeprom.c), set in the settings screen (main.c; the full
 * test menu comes with the arcade shell, M4). In M1 the game reads Players; the rest is the shell's (M4). */
#pragma once
#include <stdint.h>

typedef struct {
	uint8_t coins_a, credits_a;   /* Coin A (slots 1 and 3): coins per credits_a credits */
	uint8_t coins_b, credits_b;   /* Coin B (slot 2) */
	uint8_t two_to_start;         /* A7: a start costs 2 credits, a continue 1 */
	uint8_t infinite_time;        /* A8 */
	uint8_t difficulty;           /* B1-3: 0 easiest .. 7 hardest */
	uint8_t difficulty2;          /* B4-5: 0 easy .. 3 hardest */
	uint8_t extend;               /* B6-7: 0 none, 1 100k, 2 200k, 3 100k and every 200k */
	uint8_t friendly_fire;        /* B8 */
	uint8_t lives;                /* C1-2: 1-4 per credit */
	uint8_t free_play;            /* C3 */
	uint8_t freeze;               /* C4 */
	uint8_t two_players;          /* C5 Off: a 2-player cabinet (Start 3 and player 3's pad ignored); On: 3 players */
	uint8_t demo_sounds;          /* C6 Off: silent attract */
	uint8_t allow_continue;       /* C7 */
	uint8_t test;                 /* C8: test mode */
} ShellDips;

void shell_read_dips(ShellDips *d, const uint8_t dsw[3]);

#define DIP_ITEMS 7                                     /* the items the DIP SWITCH screen shows (dips.c) */
const char *dip_name(int item);
const char *dip_text(int item, int value);
int dip_values(int item);                                  /* how many values the item has */
int dip_live(int item, const uint8_t dsw[3]);              /* the item's value as the bytes stand (Off = 1) */
void dip_set(int item, int value, uint8_t dsw[3]);         /* the item to that value (FF2AE tm_dip_want's rule) */
