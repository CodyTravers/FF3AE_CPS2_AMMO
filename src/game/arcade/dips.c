/* The DIP sheet (dips.h): FF2AE's decode unchanged; its guide table cut to the switches FF3AE applies (below). */
#include "dips.h"

/* Coin A / Coin B switch value (Off = 1, as MAME's ffight lists it) -> coins and credits */
static const uint8_t coin_coins[8] = { 4, 3, 2, 1, 1, 1, 1, 1 };
static const uint8_t coin_credits[8] = { 1, 1, 1, 6, 4, 3, 2, 1 };
/* Lives (C1-2) switch value -> lives */
static const uint8_t lives_of[4] = { 1, 4, 3, 2 };
/* Bonus Life (B6-7) switch value -> extend rule */
static const uint8_t extend_of[4] = { 0, 3, 2, 1 };

/* Final Fight's factory settings as switch positions (On = 1: B1, B2, B4, C6, C7); every switch Off reads as them */
static const uint8_t dsw_factory[3] = { 0x00, 0x0B, 0x60 };

void shell_read_dips(ShellDips *d, const uint8_t dsw[3])
{
	uint8_t a = (uint8_t)~(dsw[0] ^ dsw_factory[0]), b = (uint8_t)~(dsw[1] ^ dsw_factory[1]),
		c = (uint8_t)~(dsw[2] ^ dsw_factory[2]);   /* Final Fight's switch values, Off = 1 */
	d->coins_a = coin_coins[a & 7];
	d->credits_a = coin_credits[a & 7];
	d->coins_b = coin_coins[(a >> 3) & 7];
	d->credits_b = coin_credits[(a >> 3) & 7];
	d->two_to_start = (uint8_t)!(a & 0x40);
	d->infinite_time = (uint8_t)!(a & 0x80);
	d->difficulty = (uint8_t)(7 - (b & 7));
	d->difficulty2 = (uint8_t)(3 - ((b >> 3) & 3));
	d->extend = extend_of[(b >> 5) & 3];
	d->friendly_fire = (uint8_t)((b >> 7) & 1);
	d->lives = lives_of[c & 3];
	d->free_play = (uint8_t)!(c & 0x04);
	d->freeze = (uint8_t)!(c & 0x08);
	d->two_players = (uint8_t)!!(c & 0x10);   /* C5 Off: the 2-player cabinet */
	d->demo_sounds = (uint8_t)!(c & 0x20);
	d->allow_continue = (uint8_t)!(c & 0x40);
	d->test = (uint8_t)!(c & 0x80);
}

/* the guide's items (FF2AE test_menu.c dip_items: name, first bit, bits; a value is the switches' bits, Off = 1) */
typedef struct {
	const char *name;
	uint8_t bit, bits;
	const char *const *text;
} DipItem;
static const char *const t_coin[8] = { "4 COINS 1 CREDIT", "3 COINS 1 CREDIT", "2 COINS 1 CREDIT", "1 COIN 6 CREDITS",
	"1 COIN 4 CREDITS", "1 COIN 3 CREDITS", "1 COIN 2 CREDITS", "1 COIN 1 CREDIT" };
static const char *const t_on_off[2] = { "ON", "OFF" };
static const char *const t_off_on[2] = { "OFF", "ON" };
static const char *const t_no_yes[2] = { "NO", "YES" };
static const char *const t_players[2] = { "3", "2" };
/* The DIP SWITCH screen shows the switches FF3AE applies (the ruling "Keep FF3's own, hide them": FF3 keeps
 * its own 5 lives and play, so FF2AE's INFINITE TIME, DIFFICULTY, DIFFICULTY 2, EXTRA LIFE, PLAYERS HIT EACH OTHER,
 * LIVES and FREEZE are not shown). Each item keeps its own bits, so the settings bytes (and the EEPROM) are laid out
 * as FF2AE's sheet: the hidden switches keep what they hold (factory unless an earlier build changed them), unread. */
static const DipItem dip_items[DIP_ITEMS] = {
	{ "COIN A", 0, 3, t_coin },
	{ "COIN B", 3, 3, t_coin },
	{ "2 CREDITS TO START", 6, 1, t_on_off },
	{ "FREE PLAY", 18, 1, t_on_off },
	{ "PLAYERS", 20, 1, t_players },
	{ "DEMO SOUNDS", 21, 1, t_off_on },
	{ "ALLOW CONTINUE", 22, 1, t_no_yes },
};
const char *dip_name(int item) { return dip_items[item].name; }
const char *dip_text(int item, int value) { return dip_items[item].text[value]; }
int dip_values(int item) { return 1 << dip_items[item].bits; }
int dip_live(int item, const uint8_t dsw[3])
{
	const DipItem *d = &dip_items[item];
	return (uint8_t)~dsw[d->bit >> 3] >> (d->bit & 7) & ((1 << d->bits) - 1);
}
void dip_set(int item, int value, uint8_t dsw[3])
{
	const DipItem *d = &dip_items[item];
	uint8_t m = (uint8_t)(((1 << d->bits) - 1) << (d->bit & 7));
	uint8_t on = (uint8_t)((uint8_t)(~value << (d->bit & 7)) & m);
	dsw[d->bit >> 3] = (uint8_t)((dsw[d->bit >> 3] & ~m) | on);
}
