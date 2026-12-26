/* Coins and credits (coin.h): FF2AE's shell.c, its coin part unchanged. */
#include "coin.h"

static void add_credits(Coins *c, uint8_t n)
{
	uint8_t v = (uint8_t)(c->credits + n);
	c->credits = v > COIN_CREDITS_MAX ? COIN_CREDITS_MAX : v;
}

/* A coin's counter pulse: on for CTR_ON frames, then off for CTR_OFF before the next coin's, so an electromechanical
 * meter gets about 100 ms whatever the coins' rate (coins that come faster wait their turn). */
#define CTR_ON 6
#define CTR_OFF 6
static void counters(Coins *c)
{
	c->counter_pulse = 0;
	for (int k = 0; k < 2; k++) {
		if (!c->ctr_t[k] && c->ctr_pend[k]) { c->ctr_pend[k]--; c->ctr_t[k] = CTR_ON + CTR_OFF; }
		if (!c->ctr_t[k]) continue;
		if (c->ctr_t[k] > CTR_OFF) c->counter_pulse |= (uint8_t)(1 << k);
		c->ctr_t[k]--;
	}
}

void coins_frame(Coins *c, const ShellDips *d, uint8_t coin, uint8_t service)
{
	uint8_t now = (uint8_t)(coin & ~c->prev_coin);
	c->prev_coin = coin;
	for (int k = 0; k < 3; k++) {
		if (!(now & (1 << k))) continue;
		if (k < 2 && c->ctr_pend[k] < 255) c->ctr_pend[k]++;
		uint8_t need = k == 1 ? d->coins_b : d->coins_a;
		uint8_t give = k == 1 ? d->credits_b : d->credits_a;
		if (++c->coin_acc[k] >= need) { c->coin_acc[k] = 0; add_credits(c, give); }
	}
	if (service && !c->prev_service) add_credits(c, 1);
	c->prev_service = service;
	counters(c);
}

int coins_pay(Coins *c, const ShellDips *d, uint8_t cost)
{
	if (d->free_play) return 1;
	if (c->credits < cost) return 0;
	c->credits = (uint8_t)(c->credits - cost);
	return 1;
}
