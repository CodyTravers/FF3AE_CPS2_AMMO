/* Coins and credits, reused from FF2AE (ff2-arcade-cps1 game/arcade/shell.c: coins, counters, add_credits, pay):
 * coin slots 1 and 3 count toward Coin A's credits, slot 2 toward Coin B's (the DIP sheet, dips.h), the service
 * coin gives a credit, at most 9 credits; each coin pulses its counter (on 6 frames, then off 6 before the next).
 * Freestanding C, no hardware: the platform passes the coin bits and writes the counters. */
#pragma once
#include <stdint.h>
#include "dips.h"

#define COIN_CREDITS_MAX 9

typedef struct {
	uint8_t credits;
	uint8_t coin_acc[3];          /* coins counted toward the next credit, per slot */
	uint8_t prev_coin, prev_service;
	uint8_t counter_pulse;        /* counters 1-2 on this frame (bits 0-1) */
	uint8_t ctr_t[2];             /* counter 1-2: frames left of the pulse in progress (on, then off) */
	uint8_t ctr_pend[2];          /* counter 1-2: coins whose pulse has not started */
} Coins;

/* one frame: coin bit k = slot k + 1 held (1-3), service = the service coin held */
void coins_frame(Coins *c, const ShellDips *d, uint8_t coin, uint8_t service);
/* take `cost` credits (free play: nothing); 0 when there are not enough */
int coins_pay(Coins *c, const ShellDips *d, uint8_t cost);
/* what a start costs (A7: 2 credits to start) */
#define coins_start_cost(d) ((uint8_t)((d)->two_to_start ? 2 : 1))
/* a Start could be paid now */
#define coins_can_start(c, d) ((d)->free_play || (c)->credits >= coins_start_cost(d))
