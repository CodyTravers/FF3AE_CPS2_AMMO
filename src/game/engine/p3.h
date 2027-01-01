/* The third player (an arcade addition: FF3 on the SNES has two). Everything here is on top of the matched
 * engine and changes nothing while P3 is not in the game (P3_GAME = 0): each place that handles the players does
 * P3 after the SNES's own work, under ARCADE_3P. RAM: pages the SNES code never writes in stage 1 (every
 * recording's write log checked; later stages to be checked again):
 *   $1C00        P3's object slot (+04 = 1: P1's player bit, so ((a | b) & 3) == 3 "player against player"
 *                holds for P2 with P3; +9B partner P1)
 *   $1B00-$1B7F  its input history (+D5), $1B80-$1BBF its box record (+BD)
 *   $1500-$157F  its options and state (below); $1580-$15FF its HUD ring (+86: 16 entries of 8, indexed with
 *                an 8-bit add in its page as the SNES's are). (Area $0A's load clears $1400-$17FF for its strip
 *                effect's buffers, $1400-$14FF and $1600-$16FF: stage.c area_header leaves this page alone.) */
#pragma once
#include "mem.h"

#ifndef ARCADE_3P
#define ARCADE_3P 1
#endif

#define P3          0x1c00
#define P3_HIST     0x1b00
#define P3_BOX      0x1b80
#define P3_RING     0x1580
#define P3_CHAR     0x1500   /* the character (1 Guy, 2 Haggar, 3 Lucia, 4 Dean; 0 not in), as $1F15 / $1F16 */
#define P3_LIVES    0x1501   /* as $1F28 / $1F29 */
#define P3_HEALTH   0x1502   /* word, as $1F2A / $1F2C */
#define P3_SUPER    0x1504   /* word, as $1F2E / $1F30 */
#define P3_1C       0x1506   /* word, as $1F32 / $1F34 */
#define P3_SCORE    0x1508   /* two words (+18, +1A), as $1F50 / $1F54 */
#define P3_9D       0x150c   /* as $1F39 / $1F3A */
#define P3_AF       0x150d   /* as $1F0E / $1F0F */
#define P3_PADS     0x1510   /* word: the pad; +2 the previous */
#define P3_PAL      0x1520   /* 32 bytes: its palette (the loader's copy; CPS sprite palette 16) */
#define P3_PAL_N    0x1540   /* bumped at each palette load */
#define P3_GAME     0x1541   /* nonzero: three players this game (P3 may still be out: slot +00 bit 0) */
#define P3_JOIN     0x1543   /* 5 bytes: P3's copy of the join task's $0455 / $0456 / $0457 / $0458 / $0459 */
#define P3_IN       0x1548   /* P3 plays the next area (as $1F10 says for P1 / P2); P3_CHAR keeps its character */
/* $1549: (not P3's) main.c's count of the continues used this game (the ending's length) */
/* The CPU partners (docs/partner.md): the SNES's AUTO 2P PLAY drives P2's slot by the enemies' AI ($1F10 = 2); the
 * arcade's option may put the same AI on P3's slot too. */
#define P3_CPU      0x154a   /* nonzero: P3 is a CPU partner (its slot +00 bit 2, its AI level P3_9D), as $1F10 = 2 for P2 */
#define P3_EV       0x154b   /* P1's +9E bits 0 / 1 for P3's AI level step (P2's step takes them from P1's own +9E) */
#define CPU_SEATS   0x154c   /* (arcade.c) bit k: slot k is a CPU partner's seat this game */
#define CPU_HUMAN   0x154d   /* (arcade.c) bit k: a human took slot k over from its CPU partner */
#define CPU_TAKE    0x154e   /* (arcade.c) bit k: a human's take-over of slot k under way */
#define CPU_POS     0x1550   /* (arcade.c) 8 bytes: P2's and P3's place (x, y words) when the take-over's select began,
                              * then 2 bytes ($1558): the area ($1F03) it began in */
#define P2_JOIN     0x155a   /* (arcade) 5 bytes: P2's own copy of the join task's $0455-$0459 while JOIN_APART */
#define JOIN_APART  0x155f   /* (arcade) nonzero: P1's and P2's join tasks keep apart counters (both may count or pick
                              * at once: two humans out together, no continue screen); 0 on the SNES */
#define DUP_OK      0x1560   /* (arcade) nonzero: the HUD's select may show a character another player has (duplicates,
                              * each later copy in its own colours: game/cps2/main.c); 0 on the SNES (its select passes
                              * over the partner's) */
#define P3_HUDT     0x1542   /* the HUD writer's turn: the SNES's pass, then P3's (hud.c) */

static inline int p3_game(void) { return ARCADE_3P && r8(P3_GAME); }
static inline int p3_on(void) { return ARCADE_3P && r8(P3_GAME) && (r8(P3) & 1); }
