/* The arcade shell on CPS-2 (M4, docs/m4.md): FF2AE's coin-op shell (ff2-arcade-cps1 game/arcade/shell.c,
 * test_menu.c and its sandbox's screens) around FF3's engine, with FF3's own art where FF2AE used FF2's
 * (tools/cps2/arcade_assets.py: the title's logo, the select's cards) and FF3's own rules where the SNES game has
 * them (four characters in its order, its in-game joins and continues in the HUD by the engine's own code). Two or
 * three players may be on one character (this port's rule, not the SNES's: each later copy in its own
 * colours, main.c dup_variants; docs/m4.md "Duplicates").
 *
 *   power-on   the settings (FF2AE's DIP sheet) and the score table from the board's EEPROM; FF2AE's notice
 *   attract    the title (FF3's logo widened 3/2 as FF2AE's, ARCADE EDITION, INSERT COIN / PUSH START / FREE PLAY
 *              blinking 25 of 37 frames, CREDIT n, FF3's CAPCOM logo, the port's line) 10 s, the demo (the in-ROM
 *              bot, game/cps2/bot.c, plays stage 1 with 2 or 3 players by the cabinet), the score table 8 s; a coin
 *              leaves the demo or the table for the title; Start with a credit the select; the test switch the menu
 *   select     FF2AE's full screen in FF3's art: a card per player (FF3's 1PLAYER / 2PLAYER cards, 1:1), Left /
 *              Right in the SNES's order (Guy, Dean, Lucia, Haggar), Start or button 1 takes it (any character, one
 *              another player has taken too: a later copy in its own colours), others may join with a credit, a 15 s
 *              clock
 *   in play    coins and credits (the engine's $1F58 is the shell's count: kept at least 1, Start held back while
 *              there is none), the engine's own joins and continues in the HUD, the players' best scores
 *   continue   nobody left in play: FF2AE's continue in place: the screen over the area as the last life left it,
 *              CONTINUE and a count from 9 per player, a credit and a pick (the card, 5 s), then the players drop
 *              back in there through the engine's own join (join.c's confirm: at the camera, 5 lives)
 *   game over  GAME OVER, then the initials entry for the players whose score made the table (FF2AE's), the table
 *   test menu  FF2AE's (Mega Man's layout): INPUT, OUTPUT, SOUND & VOICE, COLOR BAR, DOT CROSS HATCH, DIP SWITCH (the
 *              settings, saved to the EEPROM), MEMORY CHECK, CPU PARTNERS (FF3AE's: the SNES's AUTO 2P PLAY as a
 *              setting, OFF / P2 / P2+P3: the most COMs a player may choose, and its PARTNER LEVEL;
 *              docs/partner.md), EXIT
 *   partners   with CPU PARTNERS on, player 1's Start alone opens a menu on the title (1 PLAYER / 1P + CPU / 1P + 2
 *              CPU, as many as the setting allows); a human P1's game then gets the SNES's CPU partner (the enemies'
 *              AI on the player's slot) in P2's (and P3's) seat: its COM card on the select picked by P1, no credit,
 *              its own continues (the engine's join: a drop-in); a credit and that seat's Start: the engine's
 *              in-game select, a human there; no human left: game over (partners_frame, the rules); "CPU"
 *              in a COM's HUD box (main.c bg3_cpu_mark)
 *
 * The screen being shown is at $FFF81C for MAME Lua (tools/cps2/mame_play.lua) and the in-ROM bot. Text is FF3's
 * own glyphs 1:1 (the ruling): the HUD font (BG3 tiles $20-$5F are ASCII) and the select's big letters
 * (CONTINUE?, GAME OVER, the table's titles). */
#include <stdint.h>
#include "assets.h"
#include "cps2.h"
#include "eeprom.h"
#include "arcade.h"
#include "bot.h"
#include "../engine/mem.h"
#include "../engine/p3.h"
#include "../engine/flow.h"
#include "../engine/hud.h"
#include "../arcade/dips.h"
#include "../arcade/coin.h"
#include "../arcade/scores.h"
#include "../arcade/test_menu.h"

void scene_frame_wait(void);                           /* main.c: the next vertical blank, the watchdog */

#define SCREEN_ID (*(volatile uint16_t *)0xFFF81C)
#define CREDITS_SHOWN (*(volatile uint16_t *)0xFFF81E)
enum { SCR_GAME, SCR_NOTICE, SCR_TITLE, SCR_DEMO, SCR_SCORES, SCR_SELECT, SCR_CONTINUE, SCR_OVER, SCR_ENTRY,
	SCR_TEST, SCR_INTRO, SCR_MENU };

#ifndef DEMO_TIME
#define DEMO_TIME 2400                                  /* frames of the demo (40 s) */
#endif
#ifndef ARC_IMGS
#define ARC_SET_TITLE 0
#define ARC_SET_SELECT 1
#endif

uint8_t arcade_demo;
/* (the work RAM is nearly full: the shell keeps a few bytes; the score table and the entry live in the engine's
 * work RAM from $2000 while no game runs, as scene.c's scratch does during a scene) */
static uint8_t dsw[3];                                 /* the settings: FF2AE's three DIP banks (dips.h) */
/* the cabinet's players by the settings (C5), not kept (packed for the CPU partners' byte, popt) */
#ifdef CABINET_PLAYERS
#define cab_players ((unsigned)CABINET_PLAYERS)
#else
#define cab_players (dip.two_players ? 2u : 3u)
#endif
/* the CPU PARTNERS screen's settings (test menu; docs/partner.md): [0] 0 OFF, 1 P2, 2 P2+P3; [1] the PARTNER LEVEL
 * 0 WEAK, 1 NORMAL (the SNES's default, $C0:0448), 2 STRONG; EEPROM word 3 ('P' | [0] | [1] << 4). A test build
 * may force them: -DPARTNERS_FORCE=n, -DPARTNER_LEVEL_FORCE=n. The factory setting (a blank or bad word 3) is
 * P2+P3 (the ruling of 2026-12-24: "default it to on with up to 2 CPU": the title's menu offers 1 PLAYER /
 * 1P + CPU / 1P + 2 CPU after coin-in); the bot and bench builds keep OFF (their runs as before: COMs only by
 * PARTNERS_FORCE) */
#ifndef PARTNERS_DEFAULT
#if defined(BOT) || defined(PROF_BENCH)
#define PARTNERS_DEFAULT 0
#else
#define PARTNERS_DEFAULT 2
#endif
#endif
static uint8_t popt[TM_OPT_ROWS] = { PARTNERS_DEFAULT, 1 };
static ShellDips dip;
static Coins coin;
#define sc (*(Scores *)&ram[0x2000])
static uint32_t best[3];                               /* each player's best score in this game (BCD; 0: not in) */
#define CONTINUES 0x1549                               /* the game's continues, for the ending's length (main.c's) */
static uint16_t modes_seen;                            /* each player's join mode (+92) last frame, 4 bits each */
static uint8_t best_look[3];

/* ---------------------------------------------------------------- the settings and the table in the EEPROM */
/* words 0-2 (M1): 'F3', bank A | bank B << 8, bank C | a check byte << 8; words 8-29 the score table: 'S3', the rows
 * (4 words each), a check word. A blank or bad record is the factory setting / the power-on table. */
static unsigned dsw_check(void) { return (0x5a + dsw[0] + dsw[1] + dsw[2]) & 0xff; }
static void settings_apply(void)
{
	shell_read_dips(&dip, dsw);
#ifdef PARTNERS_FORCE
	popt[0] = PARTNERS_FORCE;
#endif
#ifdef PARTNER_LEVEL_FORCE
	popt[1] = PARTNER_LEVEL_FORCE;
#endif
}
static void settings_load(void)
{
	uint16_t w1 = eeprom_read(1), w2 = eeprom_read(2);
	dsw[0] = dsw[1] = dsw[2] = 0;
	if (eeprom_read(0) == 0x4633) {
		dsw[0] = (uint8_t)w1; dsw[1] = (uint8_t)(w1 >> 8); dsw[2] = (uint8_t)w2;
		if ((w2 >> 8) != dsw_check()) dsw[0] = dsw[1] = dsw[2] = 0;
	}
	uint16_t w3 = eeprom_read(3);                       /* the CPU partners ('P', a blank or bad word: P2+P3, NORMAL) */
	popt[0] = PARTNERS_DEFAULT; popt[1] = 1;
	if ((w3 >> 8) == 'P' && (w3 & 15) < TM_OPT_VALUES && (w3 >> 4 & 15) < TM_OPT_VALUES) {
		popt[0] = (uint8_t)(w3 & 15); popt[1] = (uint8_t)(w3 >> 4 & 15);
	}
	settings_apply();
}
static int settings_save(void)
{
	int ok = eeprom_write(1, (uint16_t)(dsw[0] | dsw[1] << 8));
	ok &= eeprom_write(2, (uint16_t)(dsw[2] | dsw_check() << 8));
	ok &= eeprom_write(3, (uint16_t)('P' << 8 | popt[0] | popt[1] << 4));
	ok &= eeprom_write(0, 0x4633);
	return ok;
}
#define TABLE_WORD 8
static uint16_t table_word(int i)                      /* the table as words: row r at 4 r */
{
	const uint8_t *b = &sc.table.row[i >> 2].score[0];
	return (uint16_t)(b[(i & 3) * 2] << 8 | b[(i & 3) * 2 + 1]);
}
static void table_load(void)
{
#ifndef SCORES_NO_EEPROM
	if (eeprom_read(TABLE_WORD) == 0x5333) {
		uint16_t w[4 * SCORE_ROWS], sum = 0x5333;
		for (int i = 0; i < 4 * SCORE_ROWS; i++) { w[i] = eeprom_read(TABLE_WORD + 1 + i); sum = (uint16_t)(sum + w[i]); }
		if (eeprom_read(TABLE_WORD + 1 + 4 * SCORE_ROWS) == sum) {
			for (int i = 0; i < 4 * SCORE_ROWS; i++) {
				uint8_t *b = &sc.table.row[i >> 2].score[0];
				b[(i & 3) * 2] = (uint8_t)(w[i] >> 8); b[(i & 3) * 2 + 1] = (uint8_t)w[i];
			}
			return;
		}
	}
#endif
	scores_default(&sc.table);
}
static void table_save(void)
{
#ifndef SCORES_NO_EEPROM
	uint16_t sum = 0x5333;
	eeprom_write(TABLE_WORD, 0);                          /* (invalid while it is written) */
	for (int i = 0; i < 4 * SCORE_ROWS; i++) { uint16_t w = table_word(i); sum = (uint16_t)(sum + w); eeprom_write(TABLE_WORD + 1 + i, w); }
	eeprom_write(TABLE_WORD + 1 + 4 * SCORE_ROWS, sum);
	eeprom_write(TABLE_WORD, 0x5333);
#endif
}

/* ---------------------------------------------------------------- inputs (once a frame) */
/* pads active high, R L D U B1 B2 B3 (bits 0-6); sys: IN2 inverted (bit 1 test, 2 service coin, 8-10 starts, 12-14
 * coins) with a 2-player cabinet's player 3 (coin 3, Start 3, its pad) left out, as FF2AE's */
static uint8_t pad[3], ppad[3];
static uint16_t sys, psys;
static uint16_t ctr_out = 0xffff;
static uint8_t tm_out;                                 /* the output test's counters (bits 0-1) and locks (4-6), else 0 */
static void counters_out(void)                         /* the coin counters ($804040 bits 0-1; bit 3 the Z80 runs) */
{
	/* (MAME cps2.cpp: bits 4-7 the lockouts, 1 open: closed only by the output test's COIN LOCK) */
	uint16_t v = (uint16_t)((0x00F8 | coin.counter_pulse | (tm_out & 3)) & ~(tm_out & 0x70));
	if (v != ctr_out) { ctr_out = v; CPS2_REG16(0x804040) = v; }
}
static void inputs_take(unsigned in0, unsigned in1, unsigned in2)
{
	for (int k = 0; k < 3; k++) ppad[k] = pad[k];
	psys = sys;
	pad[0] = (uint8_t)(~in0 & 0x7f); pad[1] = (uint8_t)(~in0 >> 8 & 0x7f); pad[2] = (uint8_t)(~in1 & 0x7f);
	sys = (uint16_t)~in2;
	if (cab_players < 3) { pad[2] = 0; sys &= (uint16_t)~0x4400u; }
	coins_frame(&coin, &dip, (uint8_t)(sys >> 12 & 7), (uint8_t)(sys >> 2 & 1));
	counters_out();
	CREDITS_SHOWN = coin.credits;
}
static void poll(void) { unsigned a = in_word(0), b = in_word(1), c = in_word(2); inputs_take(a, b, c); }
#define PRESSED(k, m) ((pad[k] & ~ppad[k]) & (m))
#define SYS_NEW(m) ((sys & ~psys) & (m))
#define START_NEW(k) SYS_NEW(0x100u << (k))
#define TEST_NEW() SYS_NEW(0x0002)

/* ---------------------------------------------------------------- drawing */
static void put(int col, int row, unsigned code, unsigned pal)
{
	cps2_tile(CPS2_SCROLL1, cps2_s1_off(col, row), (uint16_t)code, (uint16_t)pal);
}
/* FF3's HUD font (BG3 tiles $20-$5F: ASCII), 1:1 on scroll1, BG3 palette p (scroll1 palette 8 + p) */
static void t3(int col, int row, const char *s, int p)
{
	for (; *s; s++, col++) put(col, row, S1_BG3 + (*s & 0x7f), (unsigned)(8 + p));
}
static void t3c(int row, const char *s, int p)          /* centred on the 48 columns */
{
	int n = 0;
	while (s[n]) n++;
	t3((48 - n) >> 1, row, s, p);
}
/* the select's big letters (FF3's PLAYER SELECT font: 2 x 2 tiles, tile $80 + 4 n for letter n, $80 the space),
 * 1:1 on scroll1, scroll1 palette 21 */
#define PAL_BIG 21
static void tbig(int col, int row, const char *s)
{
#ifdef ARC_S1_BIG
	for (; *s; s++, col += 2) {
		unsigned c = (unsigned)*s, t = c >= 'A' && c <= 'Z' ? 4 * (c - 'A' + 1) : c == '?' ? 4 * 27 : c == '!' ? 4 * 28 : 0;
		put(col, row, ARC_S1_BIG + t, PAL_BIG); put(col + 1, row, ARC_S1_BIG + t + 1, PAL_BIG);
		put(col, row + 1, ARC_S1_BIG + t + 2, PAL_BIG); put(col + 1, row + 1, ARC_S1_BIG + t + 3, PAL_BIG);
	}
#else
	for (; *s; s++, col += 2) put(col, row, S1_BG3 + (*s & 0x7f), 11);
#endif
}
static void tbigc(int row, const char *s) { int n = 0; while (s[n]) n++; tbig(24 - n, row, s); }
static void blank_row(int row, int c0, int n) { for (; n > 0; n--, c0++) put(c0, row, S1_BG3 + ' ', 8); }
#define PAL_SFONT 20                                    /* scroll1 palette: the scenes' font in white (unused) */
static void bcd_text(char *b, uint32_t v, int digits, int lead)   /* BCD to text, leading zeros as spaces */
{
	for (int i = digits - 1; i >= 0; i--, v >>= 4) b[i] = (char)('0' + (v & 15));
	b[digits] = 0;
	for (int i = 0; i < digits - 1 && !lead && b[i] == '0'; i++) b[i] = ' ';
}
static void dec2(char *b, unsigned v) { b[0] = (char)(v >= 10 ? '0' + v / 10 : ' '); b[1] = (char)('0' + v % 10); b[2] = 0; }
/* the HUD font's big digits (2 x 2 tiles: 0-7 from $80, 8-9 from $A0) */

static uint16_t cps_colour(unsigned w)                  /* SNES BGR555 -> CPS-2 (brightness F, 4 bits a channel) */
{
	return (uint16_t)(0xF000 | ((w & 31) >> 1) << 8 | ((w >> 5 & 31) >> 1) << 4 | ((w >> 10 & 31) >> 1));
}
static void text_palettes(void)                         /* BG3's palettes ($C3:5CC2) on scroll1 8-15; the font */
{
	uint16_t words[16];                                 /* (on the stack: the work RAM is nearly full) */
	for (unsigned p = 0; p < 8; p++) {
		for (unsigned k = 0; k < 16; k++) words[k] = k && k < 4 ? cps_colour(cart16(0xc35cc2 + 2 * (p * 4 + k))) : 0;
		cps2_palette(1, (int)(8 + p) * 16, words, 16);
	}
	for (unsigned k = 0; k < 16; k++) words[k] = 0;
	words[1] = 0xFFFF; words[2] = 0xFCCD; words[3] = 0xF448;
	cps2_palette(1, PAL_SFONT * 16, words, 16);
#ifdef ARC_S1_BIG
	cps2_palette(1, PAL_BIG * 16, arc_big_pal, 16);
#endif
}
static uint8_t art_pal_loaded = 0xff;
static void screen_black(void)                          /* the stage's layers dark (their palettes), scroll1 blank */
{
	art_pal_loaded = 0xff;                              /* (the game has had the sprite palettes) */
	static const uint16_t black[512];
	cps2_palette(2, 0, black, 512);
	cps2_palette(3, 0, black, 512);
	text_clear();
	text_palettes();
}

/* ---------------------------------------------------------------- FF3's art (tools/cps2/arcade_assets.py) */
static void art_palettes(unsigned set)                  /* an image set's palettes into sprite palettes from 0 */
{
#ifdef ARC_IMGS
	if (art_pal_loaded == set) return;
	art_pal_loaded = (uint8_t)set;
	cps2_palette(0, 0, arc_pal[arc_pal_set[set]], 16 * (arc_pal_set[set + 1] - arc_pal_set[set]));
#else
	(void)set;
#endif
}
/* an image with its top left at screen (x, y) */
static void art(unsigned img, int x, int y)
{
#ifdef ARC_IMGS
	const uint16_t *p = &arc_piece[arc_img[img] * 4], *e = &arc_piece[arc_img[img + 1] * 4];
	for (; p < e; p += 4) cps2_sprite(x + (int16_t)p[0], y + (int16_t)p[1], p[2] + (uint32_t)ARC_SP, p[3], 2);
#else
	(void)img; (void)x; (void)y;
#endif
}

/* ---------------------------------------------------------------- frames */
static void frame_begin(void) { scene_frame_wait(); cps2_sprites_begin(); }
static void frame_end(void) { cps2_sprites_end(); poll(); }

/* the coin message: INSERT COIN, PUSH START with credits, FREE PLAY; 25 frames of every 37 (FF2AE's, arcade Final
 * Fight's blink) */
static const char *coin_msg(void)
{
	return dip.free_play ? "FREE PLAY" : coins_can_start(&coin, &dip) ? "PUSH START" : "INSERT COIN";
}
static uint16_t blink_t;
#define BLINK_ON() (blink_t % 37 < 25)
static void credit_at(int row, int col)                 /* CREDIT n at a column, col < 0: centred */
{
	if (dip.free_play) { blank_row(row, col < 0 ? 16 : col, col < 0 ? 16 : 8); return; }
	char b[12] = "CREDIT  ";
	b[7] = (char)('0' + coin.credits);
	b[8] = 0;
	if (col < 0) t3c(row, b, 0); else t3(col, row, b, 0);
}
static void credit_line(int row) { credit_at(row, -1); }

/* ---------------------------------------------------------------- the power-on notice (FF2AE's DISCLAIMER) */
#if !defined(BOT) && !defined(NO_NOTICE)
static void notice(void)
{
	static const struct { uint8_t row; const char *s; } lines[] = {
		{ 5, "DISCLAIMER" },
		{ 8, "THIS WORK IS NEITHER OFFICIAL" }, { 10, "NOR LICENSED BY CAPCOM." },
		{ 13, "THIS IS A FREE FAN GAME." },
		{ 16, "AMMO DOES NOT HOLD ANY COPYRIGHT" }, { 18, "OVER THE ASSETS AND THE FINAL FIGHT" },
		{ 20, "TRADEMARK, AS THESE ARE ALL" }, { 22, "PROPERTIES OF CAPCOM." },
	};
	screen_black();
	SCREEN_ID = SCR_NOTICE;
	for (unsigned i = 0; i < sizeof lines / sizeof lines[0]; i++) {
		int n = 0;
		while (lines[i].s[n]) n++;
		t3((48 - n) >> 1, lines[i].row, lines[i].s, i ? 0 : 2);   /* (FF3's HUD font: upper case) */
	}
	poll();
	for (int t = 0; t < 480; t++) {
		frame_begin();
		frame_end();
		if (t > 2 && (PRESSED(0, 0x30) || PRESSED(1, 0x30) || SYS_NEW(0x0700) || coin.credits)) break;
	}
	text_clear();
}
#endif

void arcade_boot(void)
{
	settings_load();
	text_palettes();
	poll();
	psys = sys;                                         /* (what is held at power-on is not a press) */
#if !defined(BOT) && !defined(NO_NOTICE)
	notice();
#endif
}

/* ---------------------------------------------------------------- the title */
#define TITLE_HOLD 600                                  /* frames the title stays before the demo */
#define ROW_AE 17                                        /* ARCADE EDITION under the logo */
#define ROW_MSG 19                                       /* line 152: the coin message (the SNES's PRESS START) */
#define ROW_CREDIT 21
#define ROW_BOTTOM 27
enum { ATT_TITLE, ATT_DEMO, ATT_SCORES, ATT_SELECT, ATT_TEST, ATT_INTRO, ATT_MENU };
/* FF2AE's loop: the intro (CAPCOM and the story), the title, the demo, the table, the title again, the intro; the
 * boot and a game's end start it at the intro (a -DBOT build at the title: its frame-keyed game as before) */
#if defined(BOT) || defined(NO_INTRO)
static uint8_t att = ATT_TITLE;
#else
static uint8_t att = ATT_INTRO;
#endif
static uint8_t after_table;                             /* the title after the table: the intro next */
static void title_draw_static(void)
{
	t3c(ROW_AE, "ARCADE EDITION", 2);                   /* (FF2AE's, under the logo) */
	t3c(ROW_BOTTOM, "CPS2 PORT BY AMMO 2026", 0);       /* (FF2AE's line; FF3's CAPCOM logo above it) */
}
static void title_sprites(void)
{
#ifdef ARC_IMGS
	art(ARC_LOGO, ARC_LOGO_X, ARC_LOGO_Y);
	art(ARC_CAPCOM, ARC_CAPCOM_X, ARC_CAPCOM_Y);
#endif
}
/* The CPU partners' menu (the ruling of 2026-12-24: "the player chooses CPU partners on the title after
 * coin-in"): player 1's Start alone, with CPU PARTNERS (test menu item 8: the most COMs the operator allows) not OFF,
 * opens it on the title (the logo, the coin message and the credits stay): 1 PLAYER / 1P + CPU / 1P + 2 CPU, as many
 * as the setting allows, in a row under the credits (the stick, Left / Right or Up / Down, moves the choice; Start or
 * button 1 takes it; the clock top right, as the select's, takes the one shown at 0: MENU_TIME). A Start on P2 / P3
 * with credits for both is a 2- or 3-player start: the select at once, as without the menu. The select pays the
 * Starts (sel_start_also: player 1's, its Start no longer held). */
#define MENU_TIME 10                                    /* seconds: FF2AE's SELECT_PANEL_TIME (its in-game join's) */
#define ROW_MENU 23                                     /* (line 184: above FF3's CAPCOM logo, y 198) */
static uint8_t sel_ncom;                                /* the select's COM cards: the menu's choice (else popt[0]) */
static uint8_t sel_start_also;                          /* bit k: player k starts though its Start is not held */
/* a paid Start (k: whose, a press this frame; any held Start counts too): ATT_MENU for player 1 alone with COMs
 * allowed, else ATT_SELECT (the COMs as the setting has them: a 2- or 3-player start, or CPU PARTNERS OFF) */
static int start_to(unsigned k)
{
	sel_ncom = popt[0]; sel_start_also = 0;
	return k == 0 && popt[0] && !(sys & 0x0600) ? ATT_MENU : ATT_SELECT;
}
static const char *const menu_item[3] = { "1 PLAYER", "1P + CPU", "1P + 2 CPU" };
/* each item's first column, centred on the 48: "> 1 PLAYER   > 1P + CPU   > 1P + 2 CPU" (38 columns from 5), the two
 * first alone (23 from 12) */
static const uint8_t menu_col[2][3] = { { 14, 27, 0 }, { 7, 20, 33 } };
static void menu_draw(unsigned n, unsigned cur)
{
	blank_row(ROW_MENU, 0, 48);
	for (unsigned i = 0; i <= n; i++) {
		int col = menu_col[n - 1][i];
		t3(col - 2, ROW_MENU, i == cur ? ">" : " ", 2);
		t3(col, ROW_MENU, menu_item[i], i == cur ? 2 : 0);
	}
}
static int title_menu(int *key)                         /* ATT_SELECT (sel_ncom set), ATT_TEST */
{
	unsigned n = popt[0] < 2 ? popt[0] : 2, cur = 0, secs = MENU_TIME, tick = 60;
	SCREEN_ID = SCR_MENU;
	sel_start_also = 1;
	*key = -1;
	for (unsigned t = 0;; t++) {
		frame_begin();
		int m = (dip.free_play ? 2 : coins_can_start(&coin, &dip)) | BLINK_ON() << 2 | coin.credits << 3;
		if (m != *key || !t) {
			*key = m;
			blank_row(ROW_MSG, 0, 48);
			if (BLINK_ON()) t3c(ROW_MSG, coin_msg(), 0);
			credit_line(ROW_CREDIT);
		}
		if (!t) menu_draw(n, cur);
		if (tick == 60) { char b[3]; dec2(b, secs); t3(44, 1, b, 0); }
		title_sprites();
		frame_end();
		blink_t++;
		if (TEST_NEW()) { blank_row(1, 44, 2); blank_row(ROW_MENU, 0, 48); return ATT_TEST; }
		/* another player's Start with credits for both: a 2- or 3-player start (the select pays each) */
		unsigned cost = coins_start_cost(&dip);
		for (unsigned k = 1; k < cab_players; k++)
			if (START_NEW(k) && (dip.free_play || coin.credits >= 2 * cost)) { sel_ncom = popt[0]; return ATT_SELECT; }
		unsigned was = cur;
		if (PRESSED(0, 0x05) && cur < n) cur++;          /* (Right, Down) */
		else if (PRESSED(0, 0x0a) && cur) cur--;         /* (Left, Up) */
		if (cur != was) menu_draw(n, cur);
		if (START_NEW(0) || PRESSED(0, 0x10) || (!--tick && !secs)) { sel_ncom = (uint8_t)cur; return ATT_SELECT; }
		if (!tick) { tick = 60; secs--; }
	}
}
static int title_screen(int menu)                       /* ATT_SELECT (a paid Start), ATT_DEMO, ATT_TEST; menu: the
                                                         * CPU partners' menu at once (a Start elsewhere: start_to) */
{
	screen_black();
	art_palettes(ARC_SET_TITLE);
	SCREEN_ID = SCR_TITLE;
	snd_command(0x04, 0);                               /* the music off */
	int key = -1;
	for (int t = 0, n = 0;; t++, n++) {                 /* (n: the frames shown; t: since the last credit) */
		frame_begin();
		/* the texts (scroll1: shown as written) from the vertical blank that latches the logo's first list (n = 0's
		 * frame_end; sprites show a frame after their list is made), and each change in a blank: written with the
		 * logo's list they came two frames before it */
		if (n == 1) title_draw_static();
		int m = (dip.free_play ? 2 : coins_can_start(&coin, &dip)) | BLINK_ON() << 2 | coin.credits << 3;
		if (n && m != key) {
			key = m;
			blank_row(ROW_MSG, 0, 48);
			if (BLINK_ON()) t3c(ROW_MSG, coin_msg(), 0);
			credit_line(ROW_CREDIT);
		}
		title_sprites();
		frame_end();
		blink_t++;
		if (TEST_NEW()) return ATT_TEST;
		if (menu && n) return title_menu(&key);
		for (unsigned k = 0; k < cab_players; k++)
			if (START_NEW(k) && coins_can_start(&coin, &dip)) return start_to(k) == ATT_MENU ? title_menu(&key) : ATT_SELECT;
		if (coin.credits) t = 0;                        /* (credits: the title until Start) */
		if (t >= TITLE_HOLD) {
#if !defined(BOT) && !defined(NO_INTRO)
			if (after_table) { after_table = 0; return ATT_INTRO; }
#endif
			return ATT_DEMO;
		}
	}
}

/* ---------------------------------------------------------------- the score table */
static const char *const chr_name[5] = { "", "GUY", "HAGGAR", "LUCIA", "DEAN" };
static void table_draw(int entry_row_mark)
{
	static const char rank[SCORE_ROWS][4] = { "1ST", "2ND", "3RD", "4TH", "5TH" };
	if (entry_row_mark < -1) tbigc(3, "ENTER YOUR NAME"); else tbigc(3, "BEST FIGHTERS");
	t3(10, 7, "RANK   SCORE    NAME  FIGHTER", 3);
	for (int i = 0; i < SCORE_ROWS; i++) {
		char b[12], n[4];
		int row = 10 + 3 * i, pal = i == entry_row_mark ? 2 : 0;
		bcd_text(b, scores_row(&sc.table, i), 8, 0);
		for (int j = 0; j < 3; j++) n[j] = score_letter(sc.table.row[i].name[j]);
		n[3] = 0;
		t3(10, row, rank[i], pal);
		t3(15, row, b, pal);
		t3(26, row, n, pal);
		blank_row(row, 32, 8);
		t3(32, row, chr_name[sc.table.row[i].look <= 4 ? sc.table.row[i].look : 0], pal);
	}
}
static int scores_screen(void)                          /* ATT_TITLE (a coin, or 8 s), ATT_SELECT, ATT_TEST */
{
	screen_black();
	SCREEN_ID = SCR_SCORES;
	table_load();
	table_draw(-1);
	for (int t = 0; t < 480; t++) {
		frame_begin();
		frame_end();
		blink_t++;
		if (TEST_NEW()) return ATT_TEST;
		for (unsigned k = 0; k < cab_players; k++) if (START_NEW(k) && coins_can_start(&coin, &dip)) return start_to(k);
		if (coin.credits) break;
	}
	after_table = 1;
	return ATT_TITLE;
}

/* ---------------------------------------------------------------- the intro (FF2AE's CAPCOM and story) */
int scene_intro(int (*leave)(void));                    /* scene.c: the SNES's CAPCOM, crawl and story */
static uint8_t intro_to;                                /* where a leave goes (ATT_TITLE, ATT_SELECT, ATT_TEST) */
static int intro_leave(void)                            /* each vertical blank: a coin, a paid Start, the test */
{
	poll();
	blink_t++;
	if (TEST_NEW()) { intro_to = ATT_TEST; return 1; }
	if (dip.free_play && SYS_NEW(0x0700)) { intro_to = (uint8_t)start_to(SYS_NEW(0x0100) ? 0 : 1); return 1; }
	if (SYS_NEW(0x7000) || coin.credits) { intro_to = ATT_TITLE; return 1; }   /* (a coin: the title until Start) */
	return 0;
}
static int intro_screen(void)                           /* ATT_TITLE (its end, a coin), ATT_SELECT, ATT_TEST */
{
	screen_black();
	SCREEN_ID = SCR_INTRO;
	snd_mute = !dip.demo_sounds;                        /* (its music as the demo's: DEMO SOUNDS) */
	intro_to = ATT_TITLE;
	scene_intro(intro_leave);
	snd_mute = 0;
	snd_command(0x00, 0);                               /* (the sound stopped, as the scenes' end) */
	frame_wait(); frame_wait();
	screen_after();
	after_table = 0;
	return intro_to;
}

/* ---------------------------------------------------------------- the character select (FF2AE's full screen) */
/* the SNES's order on its cards (Guy, Dean, Lucia, Haggar: ids 1, 4, 3, 2); players 1-3 start on Guy, Haggar,
 * Lucia (the SNES's 1P and 2P cards start on Guy and Haggar) */
static const uint8_t sel_order[4] = { 1, 4, 3, 2 };
static const uint8_t sel_start[3] = { 0, 3, 2 };
#define SELECT_TIME 15                                  /* FF2AE's clock */
struct pick { uint8_t in, done, cur, chr, com, var; };  /* a player's card: joined, picked, cursor, the id; com: a CPU
                                                         * partner's card (the SNES's COM card), picked by player 1;
                                                         * var: its colours (main.c dup_seed: 0 the SNES's, 1 and 2 a
                                                         * second and third copy's: pick_variant) */
/* a card's column: 2 players at the SNES's two places (centred in 384), 3 at thirds */
static int card_x(unsigned k, unsigned np)
{
	return np == 3 ? 10 + 128 * (int)k : 74 + 120 * (int)k;
}
#define CARD_Y 32
/* the colours of card k on id, shown while choosing and kept by the pick: the lowest set no picked copy of id has
 * (FF2AE's select_variant) nor a lower seat's card on id still choosing, so no two cards ever look alike and a pick
 * is what its card showed */
static unsigned pick_variant(const struct pick *p, unsigned np, unsigned k, unsigned id)
{
	unsigned used = 0;
	for (unsigned j = 0; j < np; j++) {
		if (j == k || !p[j].in) continue;
		if (p[j].done) { if (p[j].chr == id) used |= 1u << p[j].var; }
		else if (j < k && sel_order[p[j].cur] == id) used |= 1u << pick_variant(p, np, j, id);
	}
	unsigned v = 0;
	while (v < 2 && (used >> v & 1)) v++;
	return v;
}
/* a card: the frame (yellow, blue when picked), the label, the portrait, the name, the arrows while choosing
 * (blinking). (FF3's SELECTED! over a character another player has is not drawn: duplicates are allowed) */
static void card(unsigned k, unsigned np, const struct pick *p, int arrows)
{
	int x = card_x(k, np);
#ifdef ARC_IMGS
	unsigned id = sel_order[p[k].cur];
	/* (the list's last entry on top: the portrait, the stamp and arrows, the frame). The portrait in the colours the
	 * pick has, or gets if taken now (player_cloth.py: a copy's clothes) */
	unsigned v = p[k].done ? p[k].var : pick_variant(p, np, k, id);
	art(v ? ARC_PORTRAIT_COPY + 2 * (id - 1) + v - 1 : ARC_PORTRAIT + id - 1, x + ARC_PORTRAIT_DX, CARD_Y + ARC_PORTRAIT_DY);
	if (arrows && !p[k].done) art(ARC_ARROWS, x + ARC_ARROWS_DX, CARD_Y + ARC_ARROWS_DY);
#ifdef ARC_SIDES
	else art(p[k].done ? ARC_SIDES_PICKED : ARC_SIDES, x + ARC_ARROWS_DX, CARD_Y + ARC_ARROWS_DY);   /* (the arrows' tiles hold the frame's sides:
	                                                     * without them the frame had two black gaps) */
#endif
#ifdef ARC_FRAME_COM
	art((p[k].done ? ARC_FRAME_PICKED : ARC_FRAME) + (p[k].com ? ARC_FRAME_COM : k < 2 ? k : 2), x, CARD_Y);   /* (the
	                                                     * SNES's COM card: a CPU partner's) */
#else
	art((p[k].done ? ARC_FRAME_PICKED : ARC_FRAME) + (k < 2 ? k : 2), x, CARD_Y);
#endif
#else
	(void)x; (void)p; (void)arrows;
#endif
}
/* the card's text: the name in the HUD font under it (no art) and the stats rows */
static void card_text(unsigned k, unsigned np, const struct pick *p)
{
	int col = card_x(k, np) / 8;
#ifndef ARC_IMGS
	blank_row(12, col, 13);
	t3(col + 2, 12, chr_name[sel_order[p[k].cur]], p[k].done ? 3 : 0);
	t3(col + 2, 10, k == 0 ? "1PLAYER" : k == 1 ? "2PLAYER" : "3PLAYER", 2);
#else
	if (k == 2 && !p[k].com) t3(col + ARC_DIGIT_DX / 8, (CARD_Y + ARC_DIGIT_DY) / 8, "3", 2);   /* (the sheet has 1 and 2) */
	(void)p;
#endif
}
static void card_stats(unsigned k, unsigned np, const struct pick *p)
{
	/* the SNES's lines under its card: HEIGHT, its value, WEIGHT, its value and lbs (the HUD font's $5E $5F) */
	int col = card_x(k, np) / 8;
	unsigned id = sel_order[p[k].cur];
	for (int r = 23; r <= 26; r++) blank_row(r, col, 14);
	t3(col + 1, 23, "HEIGHT", 3); t3(col + 1, 25, "WEIGHT", 3);
#ifdef ARC_IMGS
	t3(col + 8, 24, arc_height[id - 1], 0);
	t3(col + 8, 26, arc_weight[id - 1], 0);
	t3(col + 11, 26, "LBS", 0);
#else
	(void)id;
#endif
}
static void column_msg(unsigned k, unsigned np, int on)  /* an idle player's column: its coin message */
{
	int col = card_x(k, np) / 8 + 1;
	blank_row(13, col, 12);
	if (on) { const char *m = coin_msg(); int n = 0; while (m[n]) n++; t3(col + ((12 - n) >> 1), 13, m, 0); }
}
static void pick_move(struct pick *p, unsigned np, unsigned k, int d)   /* the cursor to the next card */
{
	(void)np;
	p[k].cur = (uint8_t)((p[k].cur + (unsigned)d) & 3);
}
static int pick_take(struct pick *p, unsigned np, unsigned k)           /* 1: taken (any character) */
{
	unsigned id = sel_order[p[k].cur];
	p[k].var = (uint8_t)pick_variant(p, np, k, id);
	p[k].done = 1; p[k].chr = (uint8_t)id;
	return 1;
}
static void pick_force(struct pick *p, unsigned np, unsigned k)         /* time out: the shown one */
{
	pick_take(p, np, k);
}
#define sel ((struct pick *)&ram[0x2000])               /* (screen time: the engine's RAM is free) */
static uint8_t sel_join[3];                             /* who joined the game (for arcade_players) */
static uint8_t sel_var[3];                              /* their colours (pick_variant) */
void dup_seed(const uint8_t chr[3], const uint8_t var[3]);   /* main.c: the seats' colours at a game's start */
static void select_screen(void)
{
	unsigned np = cab_players;
	unsigned ncom = sel_ncom <= popt[0] ? sel_ncom : popt[0];   /* the CPU partners' seats: P2 (1), P2 and P3 (2):
	                                                    * the title's menu's choice, at most the setting */
	if (ncom == 2 && np < 3) np = 3;                    /* (a CPU P3 on a 2-player cabinet: its card the third) */
	/* the title's logo off (an empty list, latched at this blank) before the select's palettes and texts: else a
	 * frame of the logo in the cards' colours over PLAYER SELECT */
	cps2_sprites_begin();
	cps2_sprites_end();
	scene_frame_wait();
	screen_black();
	art_palettes(ARC_SET_SELECT);
	SCREEN_ID = SCR_SELECT;
	snd_command(0x04, 0);
	for (unsigned k = 0; k < 3; k++) { sel[k].in = sel[k].done = sel[k].com = sel[k].var = 0; sel[k].cur = sel_start[k]; sel[k].chr = 0; }
	for (unsigned k = 0; k < np; k++)                   /* who pressed Start on the title (paid here) */
		if (((sys >> (8 + k) & 1) || (sel_start_also >> k & 1)) && coins_pay(&coin, &dip, coins_start_cost(&dip))) sel[k].in = 1;
	sel_start_also = 0;
	if (!(sel[0].in | sel[1].in | sel[2].in)) {        /* (the press was on the frame before: player 1's) */
		for (unsigned k = 0; k < np; k++) if (START_NEW(k) || (psys >> (8 + k) & 1)) { coins_pay(&coin, &dip, coins_start_cost(&dip)); sel[k].in = 1; break; }
		if (!(sel[0].in | sel[1].in | sel[2].in)) { coins_pay(&coin, &dip, coins_start_cost(&dip)); sel[0].in = 1; }
	}
	int secs = SELECT_TIME, tick = 60, key = -1;
	struct pick shown[3];                               /* the cards in the list made last frame */
	for (unsigned n = 0;; n++) {
		frame_begin();
		/* the texts in the blank that latches the list made with them (a list shows a frame after it is made, scroll1
		 * as written): PLAYER SELECT and the stats with their cards, not one or two frames before them */
		if (n == 1) tbigc(1, "PLAYER SELECT");
		if (n) for (unsigned k = 0; k < np; k++) if (shown[k].in) card_stats(k, np, shown);
		for (unsigned k = 0; k < np; k++) if (sel[k].in) card(k, np, sel, (blink_t & 16) != 0);
		for (unsigned k = 0; k < 3; k++) shown[k] = sel[k];
		frame_end();
		blink_t++;
		int all = 1, p1_took = 0;
		if (sel[0].in)                                  /* the CPU partners' cards (the SNES's COM) once player 1 is in */
			for (unsigned k = 1; k <= ncom; k++) if (!sel[k].in) { sel[k].in = sel[k].com = 1; key = -1; column_msg(k, np, 0); }
		for (unsigned k = 0; k < np; k++) {
			if (!sel[k].in || sel[k].com) {             /* a player joins (a COM card becomes theirs) */
				if (k < cab_players && START_NEW(k) && coins_pay(&coin, &dip, coins_start_cost(&dip))) {
					sel[k].in = 1; sel[k].com = 0; sel[k].done = 0; sel[k].cur = sel_start[k]; key = -1; column_msg(k, np, 0);
				}
				if (sel[k].com && !sel[k].done) all = 0;
				continue;
			}
			if (sel[k].done) continue;
			if (PRESSED(k, 0x01)) pick_move(sel, np, k, 1);
			else if (PRESSED(k, 0x02)) pick_move(sel, np, k, 3);
			if ((START_NEW(k) || PRESSED(k, 0x10)) && pick_take(sel, np, k) && k == 0) p1_took = 1;
			if (!sel[k].done) all = 0;
		}
		if (sel[0].done && !p1_took)                    /* player 1 picks the COM cards in turn, as the SNES's AUTO
		                                                 * 2P select ($EC:91A9: the COM card by 1P's pad, not 1P's own) */
			for (unsigned k = 1; k < np; k++) {
				if (!sel[k].com || sel[k].done) continue;
				if (PRESSED(0, 0x01)) pick_move(sel, np, k, 1);
				else if (PRESSED(0, 0x02)) pick_move(sel, np, k, 3);
				if (START_NEW(0) || PRESSED(0, 0x10)) pick_take(sel, np, k);
				break;
			}
		if (!all && --tick == 0) { tick = 60; if (secs) secs--; else all = 1; }
		int kk = secs << 4 | (int)BLINK_ON() << 3 | coin.credits;
		if (n && kk != key) {
			key = kk;
			char b[3];
			dec2(b, (unsigned)secs);
			t3(44, 1, b, 0);
			for (unsigned k = 0; k < np; k++) if (!sel[k].in) column_msg(k, np, BLINK_ON());
			credit_at(1, 2);                     /* (top left, as the clock top right: the bottom
			                                     * rows are the cards' HEIGHT / WEIGHT, 23-26) */
		}
		if (n) for (unsigned k = 0; k < np; k++) if (sel[k].in) card_text(k, np, sel);
		if (all) {
			for (unsigned k = 0; k < np; k++) if (sel[k].in && !sel[k].done) pick_force(sel, np, k);
			break;
		}
	}
	for (int t = 0; t < 30; t++) {                     /* the picks shown a moment */
		frame_begin();
		for (unsigned k = 0; k < np; k++) if (shown[k].in) card_stats(k, np, shown);
		for (unsigned k = 0; k < np; k++) if (sel[k].in) card(k, np, sel, 0);
		for (unsigned k = 0; k < 3; k++) shown[k] = sel[k];
		frame_end();
	}
	for (unsigned k = 0; k < 3; k++) {
		sel_join[k] = (uint8_t)(sel[k].in ? sel[k].chr | (sel[k].com ? 0x80 : 0) : 0);
		sel_var[k] = sel[k].in ? sel[k].var : 0;
	}
	frame_begin();                                      /* the cards off (an empty list) and the texts with them */
	frame_end();
	scene_frame_wait();
	text_clear();
}

/* ---------------------------------------------------------------- the players into the engine's options */
static uint8_t demo_n;                                  /* demos played (their characters turn) */
static void cont_reset(void);
void arcade_players(void)
{
	/* as the SNES's shell leaves them: $1F15 / $1F16 the characters (0: not in), $1F10 who plays (0 P1, 5 P2, 1
	 * both: the table at $C0:01DC); P3 (p3.h) on a 3-player cabinet */
	unsigned np = cab_players;
	unsigned c1 = sel_join[0] & 0x3f, c2 = sel_join[1] & 0x3f, c3 = sel_join[2] & 0x3f;
	unsigned com2 = c1 && (sel_join[1] & 0x80), com3 = c1 && (sel_join[2] & 0x80);
	w8(0x1f15, c1);
	w8(0x1f16, c2 ? c2 : 4);
	/* $1F10: 2 is the SNES's AUTO 2P PLAY (P2 a CPU partner, $C0:1A89's mode 2) */
	w8(0x1f10, c1 && com2 ? 2 : c1 && c2 ? 1 : c1 ? 0 : c2 ? 5 : 4);
	/* the PARTNER LEVEL as the SNES's game start $C0:04DE sets it: $1F13, the CPU's AI level (+9D) to start ($1F39 /
	 * $1F3A) and the bounds its steps stay inside ($1F3B / $1F3C: $C0:6554), from the table $C0:05A1 */
	unsigned lv = popt[1] < 3 ? popt[1] : 1;
	w8(0x1f13, lv);
	w8(0x1f39, cart8(0xc005a1 + 4 * lv)); w8(0x1f3a, cart8(0xc005a1 + 4 * lv));
	w8(0x1f3b, cart8(0xc005a2 + 4 * lv)); w8(0x1f3c, cart8(0xc005a3 + 4 * lv));
#if ARCADE_3P
	w8(P3_GAME, np == 3 || com3);                         /* (a 3-player cabinet: 3P HUD, P3 may join any time; or a
	                                                     * CPU P3) */
	w8(P3_CHAR, c3);
	w8(P3_IN, c3 != 0);
	w8(P3_LIVES, 5); w16(P3_HEALTH, 0x47); w16(P3_SUPER, 0); w16(P3_1C, 0);
	w16(P3_SCORE, 0); w16(P3_SCORE + 2, 0); w8(P3_9D, com3 ? r8(0x1f3a) : 0); w8(P3_AF, 0);
	w8(P3_CPU, com3 != 0);
	w8(P3_EV, 0);
	w8(CPU_SEATS, (com2 ? 2 : 0) | (com3 ? 4 : 0));
	w8(CPU_HUMAN, 0);
	w8(CPU_TAKE, 0);
#endif
	w8(0x1f58, dip.free_play ? 9 : coin.credits ? coin.credits : 1);
	/* (a new game: $C0:048B also clears the route $1F74 and the ending's character $1F75) */
	w8(CONTINUES, 0);
	w8(0x1f74, 0); w8(0x1f75, 0);
	modes_seen = 0;
	for (int k = 0; k < 3; k++) { best[k] = 0; best_look[k] = sel_join[k] & 0x80 ? 0 : sel_join[k]; }
	for (unsigned i = 0; i < 5; i++) w8(P2_JOIN + i, 0);
	w8(JOIN_APART, 1);                                  /* (P1 and P2 may count or pick at once: their counters apart) */
	w8(DUP_OK, 1);                                      /* (the HUD's select: any character, one in play too) */
	uint8_t chr[3] = { (uint8_t)c1, (uint8_t)(c2 ? c2 : 0), (uint8_t)c3 };
	dup_seed(chr, sel_var);                             /* (the copies' colours as their cards showed) */
	cont_reset();
}
static void demo_players(void)                          /* the demo: 2 players (3 on a 3-player cabinet), in turns */
{
	static const uint8_t pairs[4][3] = { { 1, 2, 3 }, { 3, 4, 1 }, { 4, 1, 2 }, { 2, 3, 4 } };
	const uint8_t *c = pairs[demo_n++ & 3];
	sel_join[0] = c[0]; sel_join[1] = c[1]; sel_join[2] = cab_players == 3 ? c[2] : 0;
	sel_var[0] = sel_var[1] = sel_var[2] = 0;
}

/* ---------------------------------------------------------------- the test menu (FF2AE's) */
static void test_menu(void);

int arcade_attract(void)
{
	for (;;) {
		switch (att) {
		case ATT_TITLE: att = (uint8_t)title_screen(0); break;
		case ATT_MENU: att = (uint8_t)title_screen(1); break;
		case ATT_INTRO: att = (uint8_t)intro_screen(); break;
		case ATT_SCORES: att = scores_screen(); break;
		case ATT_TEST: test_menu(); att = ATT_TITLE; break;
		case ATT_DEMO:
			demo_players();
			arcade_demo = 1;
			snd_mute = !dip.demo_sounds;
			SCREEN_ID = SCR_DEMO;
			text_clear();
			frame_wait(); frame_wait();                 /* (both sprite banks empty while the stage loads) */
			screen_after();
			return 1;
		case ATT_SELECT:
			select_screen();
#if defined(BOT) || defined(NO_INTRO)
			att = ATT_TITLE;
#else
			att = ATT_INTRO;                            /* (the game's end: the intro, as FF2AE's) */
#endif
			arcade_demo = 0;
			snd_mute = 0;
			SCREEN_ID = SCR_GAME;
			frame_wait(); frame_wait();
			screen_after();
			return 0;
		}
	}
}

/* ---------------------------------------------------------------- in play */
static const uint16_t slot_of[3] = { 0x0500, 0x0600, P3 };
static uint8_t f58_wrote, f58_skip;                     /* $1F58 as the shell left it; 1: a drop-in's spending */
/* the continue's drop-ins: each player's pick waiting to enter (its character), 0 none; drop_cont 1 a continue, 2 a
 * CPU partner's return (partners_frame) */
static uint16_t drop_t[3];
static uint8_t drop_wait;
static int slot_live(unsigned k) { return k < 2 || p3_game() ? r8(slot_of[k]) & 1 : 0; }
/* the slot's character task (its logic: $C0:4E7E's or the join's $C0:6993 resume points): the task table entry */
static int logic_task(unsigned o)
{
	for (unsigned i = 0; i < 36; i++) {
		unsigned b = 0x22 + i * 6;
		uint32_t pc = r16(b) | (uint32_t)r8(b + 2) << 16;
		if (r16(b + 3) != o) continue;
		if ((pc >= 0xc04e7e && pc <= 0xc050cc) || (pc >= 0xc06993 && pc <= 0xc06d48)) return (int)b;
	}
	return -1;
}
static void snes_over(void);
/* ---------------------------------------------------------------- the CPU partners (docs/partner.md)
 * The SNES's AUTO 2P PLAY ($1F10 = 2): P2's slot is played by the enemies' AI (+00 bit 2, its level +9D); the arcade
 * option puts P2 (and P3, the same AI: p3.h's P3_CPU) there for a human P1, picked on the select (the COM cards). The
 * rules (2026-12-23), not the SNES's:
 *  - a COM takes no credit, and continues by itself (the ruling of 2026-12-24): its last life lost, op $25 ends its
 *    slot as any player's, and it comes back through the engine's join as a drop-in does (drop_frame: the select's
 *    confirm at once, at the camera, 5 lives, full health, the same character, its score kept), no credit, no count,
 *    no CONTINUE? box (main.c keeps its HUD box as it was until it is back: bg3_cpu_mark);
 *  - a human takes a COM's seat with a credit and that seat's Start: at the COM's first free moment (on its feet, not
 *    held, holding or hit, no event) the slot goes to the engine's own in-game select in its HUD box (Left / Right
 *    through $0459, the count that picks by itself, any character: DUP_OK), starting on the COM's character; the
 *    credit (a join's) is taken at the Start, so nothing else can spend it, and the engine's confirm puts the human in
 *    with 5 lives and full health, their score from 0, where the COM stood; a select broken off (an event) gives the
 *    credit and the seat back (to the COM);
 *  - a human, whatever seat, gets CONTINUE? in the HUD at their last life (the engine's own); one who does not continue
 *    leaves the seat empty (PRESS START, a human may join with a credit; never the COM again);
 *  - no human in play or counting: the game is over (GAME OVER, the initials, the attract), the COMs stop with it. */
static uint8_t drop_chr[3], drop_cont[3];
static void cpu_in(unsigned k)                          /* the slot just joined (a drop-in): the CPU partner's AI on */
{
	unsigned o = slot_of[k];
	w8(o, r8(o) | 0x04);
	w8(o + 0x9d, k == 1 ? r8(0x1f3a) : r8(P3_9D));     /* (its level as the last area's end left it) */
	w8(o + 0x9f, 0);
	if (k == 2) w8(P3_CPU, 1);
	w8(CPU_HUMAN, r8(CPU_HUMAN) & ~(1u << k));
}
/* the seat's player is its CPU partner (not a human who took it) */
static int cpu_seat(unsigned k) { return (r8(CPU_SEATS) >> k & 1) && !(r8(CPU_HUMAN) >> k & 1); }
/* a COM free to leave its place to a human: on its feet, no animation queued, not held, holding, hit or down, no
 * stage script or event (the in-game select waits on those: join.c's input code 6) */
static int cpu_free(unsigned o)
{
	if (r8(o + 0x03) != 0xff || (r8(o + 0x0c) & 0x03) || (r8(o + 0x07) & 0x31) || r8(o + 0x05) || (r8(o) & 0x08)) return 0;
	if ((r8(0x0424) | r8(0x0426)) || (r8(0x0500) & 0x08)) return 0;
	for (unsigned s = 0x0700; s <= 0x0a00; s += 0x100)
		if ((r8(s) & 1) && (r8(s + 0x0c) & 0x01) && r16(s + 0x82) == o) return 0;
	return 1;
}
/* 1 when the game is over: no human in play, counting or picking (the COMs alone do not play on) */
static int partners_frame(uint16_t pads[3])
{
	unsigned seats = r8(CPU_SEATS), humans = 0;
	for (unsigned k = 0; k < 3; k++) {
		unsigned o = slot_of[k], bit = 1u << k, m = r8(o + 0x92) & 0x0f;
		int live = slot_live(k);
		if (!(seats & bit) || (r8(CPU_HUMAN) & bit)) {  /* a human's seat (P1's, or one a human took) */
			if (live || m == 1 || m == 2 || drop_chr[k]) humans++;
			continue;
		}
		if (r8(CPU_TAKE) & bit) {                       /* a take-over under way */
			if (live && (r8(o) & 0x04)) {               /* waiting for the COM's free moment */
				pads[k] &= ~0x1000;
				if (!cpu_free(o)) continue;
				w16(CPU_POS + 4 * (k - 1), r16(o + 0x34)); w16(CPU_POS + 4 * (k - 1) + 2, r16(o + 0x36));
				w8(CPU_POS + 8 + (k - 1), r8(0x1f03));
				unsigned c = r8(o + 0x01) & 0x3f;       /* (the select steps on from the one before the COM's) */
				w8(k == 2 ? P3_JOIN + 4 : k == 1 && r8(JOIN_APART) ? P2_JOIN + 4 : 0x0459, ((c - 2) & 3) + 1);
				w8(o, 0); w8(o + 0x92, 2);
				w8(o + 0x18, 0); w8(o + 0x19, 0); w8(o + 0x1a, 0); w8(o + 0x1b, 0);
				humans++;
				continue;
			}
			if (live) {                                 /* the human's pick confirmed: in, where the COM stood (the
				                                         * same area; across, within the screen: the camera's x) */
				if (r8(CPU_POS + 8 + (k - 1)) == r8(0x1f03)) {
					unsigned x = r16(CPU_POS + 4 * (k - 1)), c = r16(0x0d84);
					if ((int16_t)(x - (c + 0x0200)) < 0) x = c + 0x0200;
					if ((int16_t)(x - (c + 0x0e00)) > 0) x = c + 0x0e00;
					w16(o + 0x34, x & 0xffff); w16(o + 0x36, r16(CPU_POS + 4 * (k - 1) + 2));
				}
				w8(CPU_TAKE, r8(CPU_TAKE) & ~bit);
				w8(CPU_HUMAN, r8(CPU_HUMAN) | bit);
				if (k == 2) w8(P3_CPU, 0);
				best[k] = 0;
				/* (the credit was taken at the Start: the engine's confirm ($C0:6C69) spent one of $1F58 last frame;
				 * given back there so the shell's count of the engine's spending does not take a second) */
				if (!dip.free_play) w8(0x1f58, r8(0x1f58) + 1);
				humans++;
				continue;
			}
			if (m == 2 || m == 3) { humans++; continue; }   /* the select (3: held by an event, back to 0 after) */
			/* the select broken off (back at PRESS START): the credit back, the COM again, through the engine's join */
			w8(CPU_TAKE, r8(CPU_TAKE) & ~bit);
			if (!dip.free_play && coin.credits < COIN_CREDITS_MAX) coin.credits++;
			if (!drop_chr[k]) { drop_chr[k] = (uint8_t)(sel_join[k] & 0x3f); drop_cont[k] = 2; drop_t[k] = 0; }
			continue;
		}
		if (!live) {                                    /* a COM out (its last life lost: op $25; an area's end or the
		                                                 * clock on its last life): back in through the engine's join,
		                                                 * at no credit (its automatic continue) */
			if (!drop_chr[k]) { drop_chr[k] = (uint8_t)(sel_join[k] & 0x3f); drop_cont[k] = 2; drop_t[k] = 0; }
			continue;
		}
		if (r8(o) & 0x04) {
			/* a human's Start with a credit: the take-over, the credit taken now (nothing else can spend it before the
			 * select's confirm; given back if the select is broken off) */
			if (k < cab_players && START_NEW(k) && coins_pay(&coin, &dip, 1)) w8(CPU_TAKE, r8(CPU_TAKE) | bit);
			pads[k] &= ~0x1000;
		}
	}
	return humans == 0;
}
/* 1 when slot j's join task (an absent player's) leaves the BG3 queue alone this frame: its resume point, its
 * counters ($0455 / $0457, P3's copies) and the input $C0:6D51 will read (6 a partner scripted or an event, 0 paused,
 * else the new presses: Start 1, Left 2, Right 3, Up 4, Down 5). Only the waits that draw nothing are known quiet:
 * PRESS START's blink between its changes, the continue count between its digits, the wait through an event. */
static int join_quiet(unsigned j, const uint16_t pads[3])
{
	unsigned o = slot_of[j];
	int b = logic_task(o);
	if (b < 0) return 1;
	uint32_t pc = r16((unsigned)b) | (uint32_t)r8((unsigned)b + 2) << 16;
	unsigned jb = j == 2 ? P3_JOIN : j == 1 && r8(JOIN_APART) ? P2_JOIN : 0x0455;
	unsigned p = pads[j] & ~(j == 0 ? r16(0x1e5a) : j == 1 ? r16(0x1e5c) : r16(P3_PADS)), c;
	if ((r8(r16(o + 0x9b)) & 0x08) || r8(0x0424) || r8(0x0426)) c = 6;
	else if (r8(0x0400) & 1) c = 0;
	else c = p & 0x1000 ? 1 : p & 0x0200 ? 2 : p & 0x0100 ? 3 : p & 0x0800 ? 4 : p & 0x0400 ? 5 : 0;
	if (pc == 0xc069ff) return c != 6 && c != 1 && ((r8(jb) + 1) & 0x1f);   /* ($69FF: the blink's next step) */
	if (pc == 0xc06aa3) return c != 1 && r8(jb) != 1;                       /* ($6AA3: the count's next tick) */
	if (pc == 0xc06d12) return c == 6;                                      /* ($6D12: the event's wait) */
	return 0;
}
/* A drop-in through the engine's own join (join.c): the slot's task resumes at $C0:6B8D (the select's input) with
 * the character in $0459 (P3: its own copy) and Start pressed: its confirm ($C0:6C69) spends a credit, sets the
 * player up (5 lives, full health) and drops it in at the camera. A continue counts in the score's last digit as the
 * SNES's continue does ($C0:6B0C). */
static void drop_frame(uint16_t pads[3])
{
	if (drop_wait) { drop_wait--; return; }
	for (unsigned k = 0; k < 3; k++) {
		if (!drop_chr[k]) continue;
		unsigned o = slot_of[k];
		if (slot_live(k)) {
			if (drop_cont[k] == 2) cpu_in(k);            /* a CPU partner back in its seat (partners_frame) */
			w8(o + 0x8e, 0);                            /* (its name and portrait drawn again, at once by
			                                             * arcade_game_frame's hud_name_now) */
			drop_chr[k] = 0; drop_wait = 2; continue;
		}
		int b = logic_task(o);
		if (b < 0) { drop_chr[k] = 0; continue; }
		/* (the confirm takes the BG3 queue unchecked: another absent player's join before it in the task table must
		 * leave the queue alone this frame, else wait a frame) */
		for (unsigned j = 0; j < 3; j++) {
			if (j == k || (j == 2 && !p3_game()) || slot_live(j)) continue;
			int bj = logic_task(slot_of[j]);
			if (bj >= 0 && bj < b && !join_quiet(j, pads)) return;
		}
		/* (not in after 10 s: the credit back, the count again; a CPU partner's drop-in has no such end: it waits
		 * through an event at the select's input, never the PRESS START that would clear its score) */
		if (++drop_t[k] > 600 && drop_cont[k] != 2) {
			drop_chr[k] = 0;
			if (!dip.free_play && coin.credits < COIN_CREDITS_MAX) coin.credits++;
			w8(o + 0x92, 1);
			continue;
		}
		if (drop_t[k] > 600) drop_t[k] = 2;
		if (drop_t[k] == 1) {
			if (drop_cont[k] == 1) {
				w8(o + 0x18, r8(o + 0x18) + 1);
				if (r8(CONTINUES) < 255) w8(CONTINUES, r8(CONTINUES) + 1);   /* (counted here: the last player's
				                                                    * count began in the frame that ended play) */
			}
			w8(o + 0x92, 2);
			modes_seen = (uint16_t)((modes_seen & ~(15u << (4 * k))) | 2u << (4 * k));
		}
		w16(b, 0x6b8d); w8(b + 2, 0xc0);
		w8(k == 2 ? P3_JOIN + 4 : k == 1 && r8(JOIN_APART) ? P2_JOIN + 4 : 0x0459, drop_chr[k]);
		w8(0x1f58, 9);                                  /* (paid on the screen: the engine's spending not counted) */
		f58_wrote = 9;
		f58_skip = 1;
		if (k == 0) w16(0x1e5a, 0); else if (k == 1) w16(0x1e5c, 0); else w16(P3_PADS, 0);
		pads[k] |= 0x1000;                              /* Start, a new press */
		return;                                         /* (one a frame: the HUD's queue) */
	}
}
int arcade_game_frame(unsigned in0, unsigned in1, unsigned in2, uint16_t pads[3])
{
	inputs_take(in0, in1, in2);
	unsigned np = p3_game() ? 3 : 2;
	if (arcade_demo) {
		/* the demo: the bot plays whoever is in (its lives kept), no Start; a coin or a paid Start ends it */
		unsigned keys[3] = { bot_demo_pad(0x0500), bot_demo_pad(0x0600), p3_game() ? bot_demo_pad(P3) : 0 };
		for (unsigned k = 0; k < 3; k++) {
			pads[k] = 0;
			static const uint16_t bits[7] = { 0x0100, 0x0200, 0x0400, 0x0800, 0x4000, 0x8000, 0x0080 };
			for (unsigned b = 0; b < 7; b++) if (keys[k] >> b & 1) pads[k] |= bits[b];
			if (k < np && slot_live(k) && r8(slot_of[k] + 0x15) < 2) w8(slot_of[k] + 0x15, 2);
		}
		blink_t++;
		if (SYS_NEW(0x7000) || coin.credits || (!dip.free_play ? 0 : SYS_NEW(0x0700)) || TEST_NEW()) {
			att = TEST_NEW() ? ATT_TEST : (dip.free_play && SYS_NEW(0x0700)) ? (uint8_t)start_to(SYS_NEW(0x0100) ? 0 : 1) : ATT_TITLE;
			return 1;
		}
		static uint16_t demo_t;
		if (++demo_t >= DEMO_TIME) { demo_t = 0; att = ATT_SCORES; return 1; }
		return 0;
	}
	SCREEN_ID = SCR_GAME;
	if (cab_players < 3) pads[2] = 0;                   /* (a CPU P3 on a 2-player cabinet: no P3 controls) */
	if (r8(CPU_SEATS) && partners_frame(pads)) {        /* no human left: the COMs stop with the game (the ruling) */
		snes_over();
		return 1;
	}
	/* credits: the engine spent some ($1F58 down: a join or a continue in the HUD) */
	if (f58_skip) f58_skip = 0;                         /* (paid on the continue screen) */
	else if (!dip.free_play) {
		unsigned have = r8(0x1f58);
		if (have < f58_wrote) { unsigned d = f58_wrote - have; coin.credits = (uint8_t)(coin.credits > d ? coin.credits - d : 0); }
		/* a Start for a player not in play only while the credits cover every pick under way: the engine spends one
		 * at its confirm ($C0:6C69), unchecked (two picks on one credit would take $1F58 below 0) */
		if ((pads[0] | pads[1] | pads[2]) & 0x1000) {   /* (only when a Start is held: the frame's time) */
			/* (a take-over's select is paid already: its Start always passes, and it is no pick to cover) */
			unsigned picking = 0, paid = r8(CPU_TAKE) & 7;
			for (unsigned k = 0; k < np; k++)
				if (!slot_live(k) && (r8(slot_of[k] + 0x92) & 0x0f) == 2 && !(paid >> k & 1)) picking++;
			for (unsigned k = 0; k < 3; k++)
				if (!(paid >> k & 1) && (!coin.credits || (k < np && !slot_live(k) && (r8(slot_of[k] + 0x92) & 0x0f) != 2 && coin.credits <= picking)))
					pads[k] &= ~0x1000;
		}
	}
	f58_wrote = (uint8_t)(dip.free_play ? 9 : coin.credits ? coin.credits : 1);
#ifdef TEST_NO_CREDIT
	{ static uint16_t n; if (n < TEST_NO_CREDIT) n++; else f58_wrote = 0; }   /* (a test build: the engine's no-credit
	                                                    * path, GAME OVER in the HUD, after n game frames) */
#endif
	w8(0x1f58, f58_wrote);
	drop_frame(pads);
	for (unsigned k = 0; k < 3; k++) {                  /* (a new character's name in its box: hud.c hud_name_now) */
		unsigned o = slot_of[k];
		if (slot_live(k) && (r8(o + 0x01) & 0x3f) && r8(o + 0x8e) != r8(o + 0x01)) { hud_name_now(o); break; }
	}
	/* every 4th frame (the frame's time; a pick lasts longer, a score only grows while its player plays): */
	static uint8_t tick;
	if (++tick & 3) { CREDITS_SHOWN = coin.credits; return 0; }
	/* the continues (the ending's length): a player out of lives whose count (+92 = 1) turns to the pick (2), in
	 * the HUD (the engine's $C0:6B0C) or on the continue screen (its drop-in) */
	for (unsigned k = 0; k < np; k++) {
		unsigned m = slot_live(k) ? 0 : r8(slot_of[k] + 0x92) & 0x0f;
		if ((modes_seen >> (4 * k) & 15) == 1 && m == 2 && r8(CONTINUES) < 255 && !cpu_seat(k)) w8(CONTINUES, r8(CONTINUES) + 1);
		modes_seen = (uint16_t)((modes_seen & ~(15u << (4 * k))) | m << (4 * k));
	}
	for (unsigned k = 0; k < np; k++) {                  /* the best scores (BCD: +1A high, +18 low) */
		unsigned o = slot_of[k];
		if (!slot_live(k) || (r8(o) & 0x04)) continue;    /* (a CPU partner's score is no player's) */
		uint32_t s = (uint32_t)r16(o + 0x1a) << 16 | r16(o + 0x18);
		if (s > best[k]) best[k] = s;
		best_look[k] = (uint8_t)(r8(o + 0x01) & 0x3f);
	}
	CREDITS_SHOWN = coin.credits;
	return 0;
}

/* ---------------------------------------------------------------- the continue (docs/m4.md "The continue")
 * The SNES's own continue screen (its shell's, $1F00 = $10: game/shell/shell_cont.c, shown by scene.c as the
 * cutscenes are) for a game with one human in it (alone or with CPU partners): when that human's last life goes
 * (the engine's count begins, +92 = 1) the screen comes at once, over the play (work RAM kept across it in GFX RAM
 * and put back: who continues drops back in where they fell, drop_frame); at an area's end (flow_next's continue) it
 * comes before the next area, which whoever continued starts. Two or three humans in the game when a last life goes:
 * no screen, the engine's CONTINUE? count in that player's HUD box (latched then: cont_scr). The arcade's parts:
 *  - the credits are the coins: the screen's CREDIT nn ($1F58) is the cabinet's, written back each frame (a coin
 *    on the screen too); the shell's Start pays one ($1F58 down: one coin's credit taken), so a continue costs 1
 *    credit whatever 2 CREDITS TO START says; with no credit the seat's PRESS START reads INSERT COIN (steady, as
 *    the SNES's PRESS START) and its Start is held back (the SNES's step $25 would go on to PLAYER SELECT unpaid);
 *    FREE PLAY: FREE PLAY where CREDIT nn is, Start always;
 *  - the seat: the SNES's seat 1 for P1 or P3, seat 2 for P2 (its pad the player's);
 *  - an idle player may join on the screen with a credit (its start cost): in after the screen at the camera, the
 *    character its select would start on; then nobody's count running out ends the screen there, no GAME OVER;
 *  - GAME OVER is the SNES's (the crush, the white, GAME OVER on grey to black; or, with no continue to offer:
 *    ALLOW CONTINUE OFF, a game over with nobody counting, the shell's own no-credit GAME OVER, $EC:AAB1), then
 *    FF2AE's initials entry and table;
 *  - ALLOW CONTINUE OFF: no continue of any kind for a human (no screen, no HUD count: the seat to PRESS START at
 *    once); the CPU partners keep their own. */
#define CONT_SAVE ((volatile uint32_t *)0x920000)   /* (GFX RAM past what the game and the scenes use: 32 KB) */
void scene_continue(unsigned (*joy)(int pad), int (*vblank)(void), void (*after)(void));   /* scene.c */
void scene_bg3_text(unsigned v, const char *t, unsigned p);
unsigned cont_variant(unsigned chr);
void screen_after_inplace(void);                         /* main.c: the play's screen again, as it was */
static uint8_t cont_m[3], cont_scr[3];                  /* per player: its +92 last frame; its count's screen latch */
static uint8_t cont_hud_next, cont_chr_next[3];         /* (two or three humans out as an area ended: who counts in
                                                         * the next area's HUD, their characters) */
static uint8_t ct_k, ct_seat, ct_cr, ct_w, ct_first, ct_line, ct_left, ct_join[3];   /* (ct_cr: the credits shown;
                                                         * ct_w: $1F58 as written last; ct_first: the real count
                                                         * not yet written) */
static uint8_t cont_keep[3];                            /* per player: its character as its count began (a stage's
                                                         * end clears the slot's +01 with its join's task) */
static uint16_t ct_pads[3];
static int human_seat(unsigned k) { return (k < 2 || p3_game()) && !cpu_seat(k); }
/* the humans in the game now: in play, counting (+92 1), picking (2, 3: the select or its wait) or dropping in */
static unsigned humans_now(void)
{
	unsigned n = 0;
	for (unsigned k = 0; k < 3; k++) {
		if (!human_seat(k) || (r8(CPU_TAKE) >> k & 1)) { if (r8(CPU_TAKE) >> k & 1) n++; continue; }
		unsigned m = r8(slot_of[k] + 0x92) & 0x0f;
		if (slot_live(k) || drop_chr[k] || ((m == 1 || m == 2 || m == 3) && logic_task(slot_of[k]) >= 0)) n++;
	}
	return n;
}
static void cont_after(void);
unsigned dup_show(unsigned k, unsigned chr);             /* main.c */
unsigned cont_variant(unsigned chr) { return dup_show(ct_k, chr); }   /* (scene.c: the colours of the screen's player
                                                         * as chr: their figure, PLAYER SELECT's face) */
static int human_dropping(void)                         /* a human's (or a join's) drop-in under way: not a COM's */
{
	for (unsigned k = 0; k < 3; k++) if (drop_chr[k] && drop_cont[k] != 2) return 1;
	return 0;
}
static unsigned snes_word(unsigned k)                   /* player k's pad as the SNES's (Start $1000) */
{
	static const uint16_t bits[7] = { 0x0100, 0x0200, 0x0400, 0x0800, 0x4000, 0x8000, 0x0080 };
	unsigned w = 0;
	for (unsigned b = 0; b < 7; b++) if (pad[k] >> b & 1) w |= bits[b];
	return w | (sys >> (8 + k) & 1 ? 0x1000 : 0);
}
static unsigned cont_joy(int p)                         /* the SNES's pad p: the seat's player's, Start if paid */
{
	if ((unsigned)p != ct_seat) return 0;
	unsigned w = ct_pads[ct_k];
	if (!dip.free_play && !coin.credits) w &= ~0x1000u;
	return w;
}
static void cont_credit(void)                           /* CREDIT nn as the cabinet's (FREE PLAY in its place) */
{
	unsigned c = coin.credits > 99 ? 99 : coin.credits;
	char b[3] = { (char)('0' + c / 10), (char)('0' + c % 10), 0 };
	if (dip.free_play) scene_bg3_text(0x5b55, "FREE PLAY", 1);
	else scene_bg3_text(0x5b5c, b, 1);
	ct_cr = (uint8_t)coin.credits;
	ct_w = (uint8_t)(dip.free_play ? 9 : c);
	w8(0x1f58, ct_w);
	ct_first = 0;
}
static int cont_vblank(void)                            /* each vertical blank: the coins, the pads, the joins */
{
	poll();
	blink_t++;
	for (unsigned k = 0; k < 3; k++) ct_pads[k] = (uint16_t)snes_word(k);
	unsigned np = p3_game() && cab_players == 3 ? 3 : 2;
	for (unsigned j = 0; j < np; j++) {                 /* (an idle player's paid Start: a join) */
		if (j == ct_k || ct_join[j] || slot_live(j) || drop_chr[j] || (cpu_seat(j) && j != ct_k)) continue;
		if (j == 2 && !p3_game()) continue;
		unsigned m = r8(slot_of[j] + 0x92) & 0x0f;
		if (m != 0 && m != 4) continue;
		if (START_NEW(j) && coins_pay(&coin, &dip, coins_start_cost(&dip))) ct_join[j] = 1;
	}
	cont_after();
	unsigned st = r16(0x0429);
	if ((ct_join[0] | ct_join[1] | ct_join[2]) && st >= 0x29 && st <= 0x2c) { ct_left = 1; return 1; }
	return 0;
}
static void cont_after(void)                            /* (each vertical blank) the credits and the seat's line */
{
	unsigned st = r16(0x0429);
	if (st >= 0x29 && st <= 0x2c) SCREEN_ID = SCR_OVER; /* (the crush, GAME OVER) */
	if (st < 0x25 || st > 0x27) return;                 /* (the count, PLAYER SELECT) */
	if (!dip.free_play && r8(0x1f58) < ct_w && coin.credits) coin.credits--;   /* (the shell's Start paid one) */
	if (ct_first || coin.credits != ct_cr || dip.free_play) cont_credit();
	unsigned seat = ct_seat ? 0x0787 : 0x0785, cnt = ct_seat ? 0x0783 : 0x0781;
	if ((r16(seat) & 0xc000) || !r16(cnt)) return;      /* (paid, or its count over: the shell's lines) */
	unsigned want = dip.free_play || coin.credits ? 1 : 2;   /* PRESS START / INSERT COIN */
	if (want != ct_line) {
		ct_line = (uint8_t)want;
		scene_bg3_text(ct_seat ? 0x5833 : 0x5823, want == 1 ? "PRESS START" : "INSERT COIN", 1);
	}
}
/* the screen for player k (its character chr); 1: continued ($1F15 / $1F16: the character taken), 0: GAME OVER
 * shown. over: the GAME OVER alone (no continue offered) */
static int cont_screen(unsigned k, unsigned chr, int over)
{
	ct_k = (uint8_t)k; ct_seat = k == 1; ct_line = 1; ct_left = 0;
	ct_join[0] = ct_join[1] = ct_join[2] = 0;
	for (unsigned j = 0; j < 3; j++) ct_pads[j] = 0;
	w8(0x1f15, over || ct_seat ? 0 : chr); w8(0x1f16, !over && ct_seat ? chr : 0);
	unsigned c = coin.credits > 99 ? 99 : coin.credits;
	w8(0x1f58, over ? 0 : dip.free_play ? 9 : c ? c : 1);   /* (0: the shell's GAME OVER at once; a screen with no
	                                                         * credit enters with 1, written back after its set-up) */
	ct_w = (uint8_t)r8(0x1f58);
	ct_cr = (uint8_t)coin.credits;
	ct_first = !over;                                   /* (cont_after writes the real count, INSERT COIN at once) */
	SCREEN_ID = over ? SCR_OVER : SCR_CONTINUE;
	scene_continue(cont_joy, cont_vblank, 0);
	unsigned got = ct_seat ? r8(0x1f16) : r8(0x1f15);
	if (r16(0x0429) >= 0x29) { SCREEN_ID = SCR_OVER; got = 0; }
	w8(0x1f58, f58_wrote);                              /* (the credits paid here: the game's count of the engine's
	                                                     * spending not to take them again) */
	return !over && !ct_left && got ? (int)got : 0;
}
/* the joins made on the screen: their drop-ins (the character their select starts on; not a continue) */
static void cont_joins(void)
{
	for (unsigned j = 0; j < 3; j++) {
		if (!ct_join[j]) continue;
		unsigned c = sel_join[j] & 0x3f;
		drop_chr[j] = (uint8_t)(c ? c : sel_order[sel_start[j]]); drop_cont[j] = 0; drop_t[j] = 0;
		if (!(sel_join[j] & 0x3f)) sel_join[j] = drop_chr[j];
		ct_join[j] = 0;
	}
	drop_wait = 0;
}
/* the GAME OVER (the SNES's, its shell's no-credit path) */
static void snes_over(void) { snd_command(0x04, 0); cont_screen(0, 0, 1); }
/* in play, each frame after the engine's (main.c): 0 nothing; 1 the play goes on (nobody left / an area's end held:
 * $0406 = $FF cleared, the area's end not taken this frame); 2 the continue screen was shown, the play goes on; -1
 * the game is over (GAME OVER shown) */
int arcade_play_check(int area_over)
{
	unsigned nob = area_over && r8(0x0406) == 0xff;
	int r = 0;
	for (unsigned k = 0; k < 3; k++) {                   /* (a human's count beginning: the screen or the HUD's) */
		if (k == 2 && !p3_game()) continue;
		unsigned o = slot_of[k], m = slot_live(k) ? 0 : r8(o + 0x92) & 0x0f;
		if (m == 1 && cont_m[k] != 1 && human_seat(k)) {
			cont_scr[k] = humans_now() == 1;
			cont_keep[k] = (uint8_t)(r8(o + 0x01) & 0x3f ? r8(o + 0x01) & 0x3f : sel_join[k] & 0x3f);
		}
		if (m == 1 && human_seat(k) && !dip.allow_continue) {   /* (ALLOW CONTINUE OFF: the count over at its next
			                                                     * tick, held each frame: the join's own set-up of
			                                                     * the count comes after the frame it began) */
			unsigned jb = k == 2 ? P3_JOIN : k == 1 && r8(JOIN_APART) ? P2_JOIN : 0x0455;
			w8(jb, 1); w8(jb + 2, 0);
			cont_scr[k] = 0;
		}
		cont_m[k] = (uint8_t)m;
		if (m == 1 && cont_scr[k] && human_seat(k) && !drop_chr[k] && dip.allow_continue && !(r8(0x041b) & 0x40)) {
			/* (not while the stage ends, $041B bit 6: the join's task ends there, the count with it; the area's end
			 * offers the screen: arcade_continue_restart, the character kept) */
			cont_scr[k] = 0;
			unsigned set = CPS2_QRAM(0x17) & 0xff;
			for (unsigned i = 0; i < RAM_SIZE / 4; i++) CONT_SAVE[i] = ((const uint32_t *)ram)[i];
			int got = cont_screen(k, r8(o + 0x01) & 0x3f ? r8(o + 0x01) & 0x3f : sel_join[k] & 0x3f, 0);
			for (unsigned i = 0; i < RAM_SIZE / 4; i++) ((uint32_t *)ram)[i] = CONT_SAVE[i];
			cont_m[k] = 1;
			if (got) { drop_chr[k] = (uint8_t)got; drop_cont[k] = 1; drop_t[k] = 0; drop_wait = 0; }
			else {                                      /* (not taken: its count over, PRESS START) */
				unsigned jb = k == 2 ? P3_JOIN : k == 1 && r8(JOIN_APART) ? P2_JOIN : 0x0455;
				w8(jb, 1); w8(jb + 2, 0);
			}
			cont_joins();
			if (!got && !human_dropping() && humans_now() <= 1) return -1;   /* (the GAME OVER shown: the COMs
			                                                     * stop with the game) */
			SCREEN_ID = SCR_GAME;
			screen_after_inplace();
			snd_command(0x01, set);                     /* (the stage's music again: the screen played its own) */
			r = 2;
		}
	}
	if (nob) {                                          /* nobody in play ($C0:12F7): the HUD's counts and picks
		                                                 * go on; none left: the game is over */
		if (humans_now()) return r | 1;
		if (r8(0x041b) & 0x40)                          /* (out as the stage ends: the join's task gone, its count
			                                         * with it; the area's end offers the screen, the character
			                                         * kept: arcade_continue_restart) */
			for (unsigned k = 0; k < 3; k++)
				if (human_seat(k) && cont_m[k] >= 1 && cont_m[k] <= 3 && cont_keep[k]) return r;
		snes_over();
		return -1;
	}
	if (area_over && !r8(CPU_SEATS)) {                  /* an area's end with no human in play but counting ones:
		                                                 * held until one is in or none is left */
		unsigned live = 0;
		for (unsigned k = 0; k < 3; k++) if (human_seat(k) && slot_live(k)) live++;
		if (!live && humans_now()) return r | 1;
	}
	return r;
}
int arcade_dropping(void) { return drop_chr[0] | drop_chr[1] | drop_chr[2]; }
/* an area's end with nobody playing on (flow_next's continue: the last lives lost as the area ends). One human (and
 * the CPU partners): the screen, whoever continued in with 5 lives (continue_apply: the score's last digit + 1)
 * into the next area with the COMs; two or three humans: the next area with each of them counting in their HUD
 * box. Returns the next step (flow_next again), FLOW_CONTINUE when the game is over */
int continue_apply(void);
int arcade_continue_restart(void)
{
	unsigned who[3], n = 0, next = r8(0x0406);         /* (the next area: the shell's own variables take $0406, its
	                                                     * BG2 x scroll; put back for flow_next after the screen) */
	unsigned paid[3];                                   /* (a human's paid drop-in under way: into the next area) */
	for (unsigned k = 0; k < 3; k++) {
		unsigned c = k == 0 ? r8(0x1f15) : k == 1 ? r8(0x1f16) : p3_game() ? r8(P3_CHAR) : 0;
		if (!c && cont_m[k] >= 1 && cont_m[k] <= 3) c = cont_keep[k];   /* (out at a stage's end: kept) */
		paid[k] = human_seat(k) && drop_chr[k] && drop_cont[k] != 2 ? drop_chr[k] : 0;
		who[k] = human_seat(k) && c && !paid[k] ? c : 0;
		if (who[k] || paid[k]) n++;
	}
	if (n >= 2) {                                       /* two or three humans: the HUD's counts in the next area */
		cont_hud_next = (uint8_t)((who[0] ? 1 : 0) | (who[1] ? 2 : 0) | (who[2] ? 4 : 0));
		for (unsigned j = 0; j < 3; j++) cont_chr_next[j] = (uint8_t)who[j];
		w8(0x1f15, paid[0]); w8(0x1f16, paid[1]);       /* (a paid drop-in under way: in, as a continue) */
#if ARCADE_3P
		if (p3_game()) { w8(P3_IN, paid[2] != 0); if (paid[2]) w8(P3_CHAR, paid[2]); }
#endif
		for (unsigned j = 0; j < 3; j++) drop_chr[j] = 0;
		if (!(paid[0] | paid[1] | paid[2]) || !continue_apply())
			w8(0x1f10, 0x04);                           /* (nobody in: the mode "absent, absent") */
		w8(0x0406, next);
		unsigned f = flow_next();
		SCREEN_ID = SCR_GAME;
		return (int)f == FLOW_CONTINUE ? FLOW_NEXT_AREA : (int)f;
	}
	unsigned k = who[0] ? 0 : who[1] ? 1 : 2, any_paid = paid[0] | paid[1] | paid[2];
	int got = n && !any_paid && dip.allow_continue ? cont_screen(k, who[k], 0) : 0;
	if (!n || (!any_paid && !dip.allow_continue)) snes_over();
	for (unsigned j = 0; j < 3; j++) drop_chr[j] = 0;
	if (got || any_paid || ct_join[0] | ct_join[1] | ct_join[2]) {
		unsigned c[3] = { paid[0], paid[1], paid[2] };
		if (got) c[k] = (unsigned)got;
		for (unsigned j = 0; j < 3; j++) if (ct_join[j]) c[j] = sel_join[j] & 0x3f ? sel_join[j] & 0x3f : sel_order[sel_start[j]];
		w8(0x1f15, c[0]); w8(0x1f16, c[1]);
#if ARCADE_3P
		if (p3_game()) { w8(P3_IN, c[2] != 0); if (c[2]) w8(P3_CHAR, c[2]); }
		/* a human who answered on a COM's seat holds it now; the COMs go on with the human (the ruling: they
		 * continue by themselves; a COM P2 needs P1 in, AUTO 2P's mode 2) */
		for (unsigned j = 1; j < 3; j++)
			if (c[j] && cpu_seat(j)) { w8(CPU_HUMAN, r8(CPU_HUMAN) | 1u << j); if (j == 2) w8(P3_CPU, 0); }
		if (cpu_seat(1) && c[0]) w8(0x1f16, sel_join[1] & 0x3f);
		if (cpu_seat(2) && p3_game()) { w8(P3_IN, 1); w8(P3_CHAR, sel_join[2] & 0x3f); w8(P3_CPU, 1); }
#endif
		if (got && r8(CONTINUES) < 255) w8(CONTINUES, r8(CONTINUES) + 1);
		for (unsigned j = 0; j < 3; j++) ct_join[j] = 0;
		if (continue_apply()) {
#if ARCADE_3P
			if (cpu_seat(1) && c[0]) w8(0x1f10, 2);     /* (P1 and P2's COM: AUTO 2P's mode again) */
#endif
			if (!got) {                                 /* (a join, not a continue: no + 1 in its score) */
				for (unsigned j = 0; j < 2; j++) if (c[j] && !cpu_seat(j)) w8(j ? 0x1f54 : 0x1f50, r8(j ? 0x1f54 : 0x1f50) - 1);
			}
			SCREEN_ID = SCR_GAME;
			text_clear();
			screen_after();
			w8(0x0406, next);
			unsigned f = flow_next();                   /* (the next area: the area's end left $0406 so) */
			return (int)f == FLOW_CONTINUE ? FLOW_NEXT_AREA : (int)f;
		}
	}
	return FLOW_CONTINUE;                               /* (GAME OVER shown: the entry and the table next) */
}
static void cont_reset(void)
{
	for (unsigned k = 0; k < 3; k++) { cont_m[k] = 0; cont_scr[k] = 0; cont_chr_next[k] = 0; ct_join[k] = 0; cont_keep[k] = 0; }
	cont_hud_next = 0;
}
/* after a new area's start (main.c): the humans who were out as the last area ended, counting in their HUD boxes */
void arcade_area_started(void)
{
	for (unsigned k = 0; k < 3; k++) {
		if (!(cont_hud_next >> k & 1)) continue;
		unsigned o = slot_of[k];
		if (k == 2 && !p3_game()) continue;
		if (slot_live(k)) continue;
		w8(o + 0x01, cont_chr_next[k]);
		if (k < 2) { w16(o + 0x18, r16(k ? 0x1f54 : 0x1f50)); w16(o + 0x1a, r16(k ? 0x1f56 : 0x1f52)); }   /* (their
		                                                     * scores as the last area's end kept them) */
#if ARCADE_3P
		else { w16(o + 0x18, r16(P3_SCORE)); w16(o + 0x1a, r16(P3_SCORE + 2)); }
#endif
		w8(o + 0x92, 1);
		cont_m[k] = 0;
		cont_scr[k] = 0;
	}
	cont_hud_next = 0;
}

/* ---------------------------------------------------------------- after a game: the initials entry */
void arcade_play_over(int demo)
{
	snd_mute = 0;
	arcade_demo = 0;
	for (unsigned k = 0; k < 3; k++) drop_chr[k] = 0;
	if (demo) { screen_black(); return; }
	snd_command(0x04, 0);
	att = ATT_SCORES;
	table_load();
	if (!scores_place(&sc, best, best_look)) { screen_black(); return; }
	screen_black();
	SCREEN_ID = SCR_ENTRY;
	/* (the title: table_draw(-2)) */
	uint8_t pp[3], pv[3];
	for (;;) {
		frame_begin();
		frame_end();
		blink_t++;
		for (unsigned k = 0; k < 3; k++) { pp[k] = (uint8_t)pad[k]; pv[k] = (uint8_t)ppad[k]; }
		int left = scores_entry_frame(&sc, pp, pv);
		{                                               /* (drawn each frame: the letters, the cursor's blink) */
			table_draw(-2);
			char b[3];
			dec2(b, sc.count);
			t3(44, 1, b, 0);
			for (unsigned k = 0; k < 3; k++)
				if (sc.entry[k].active && sc.entry[k].pos < 3) {
					int r = 10 + 3 * sc.entry[k].row;
					t3(10, r, k == 0 ? "1P " : k == 1 ? "2P " : "3P ", 2);
					if (!BLINK_ON()) put(26 + sc.entry[k].pos, r, S1_BG3 + '_', 10);
				}
		}
		if (!left) break;
	}
	table_save();
	for (int t = 0; t < 120; t++) { frame_begin(); frame_end(); }
	screen_black();
}

/* ---------------------------------------------------------------- the test menu (FF2AE's test_menu, CPS-2 side) */
static const char *const tm_items[TM_ITEMS] = { "INPUT", "OUTPUT", "SOUND & VOICE", "COLOR BAR", "DOT CROSS HATCH",
	"DIP SWITCH", "MEMORY CHECK", "CPU PARTNERS", "EXIT" };
static void tm_draw_menu(const TestMenu *t, int whole)
{
	if (whole) {
		text_clear();
		t3c(3, "TEST MENU", 3);
		for (int i = 0; i < TM_ITEMS; i++) {
			char b[3] = { (char)('1' + i), '.', 0 };
			t3(14, 7 + 2 * i, b, 0);
			t3(17, 7 + 2 * i, tm_items[i], 0);
		}
		t3c(25, "1P UP DOWN SELECT  1P SHOT1 ENTER", 0);
	}
	for (int i = 0; i < TM_ITEMS; i++) t3(12, 7 + 2 * i, i == t->cursor ? ">" : " ", 2);
}
static void tm_bits(int col, int row, unsigned v, int n)   /* n bits of v as 0 / 1, the first bit leftmost */
{
	char b[9];
	for (int i = 0; i < n; i++) b[i] = (char)('0' + (v >> i & 1));
	b[n] = 0;
	t3(col, row, b, v ? 2 : 0);
}
static void tm_input(int whole)
{
	if (whole) {
		text_clear();
		t3c(2, "INPUT", 3);
		t3(6, 5, "         RLDUBBB", 0);
		t3(6, 6, "         IEPP123", 0);
		t3(6, 8, "1P", 0); t3(6, 10, "2P", 0); t3(6, 12, "3P", 0);
		t3(6, 15, "COIN", 0); t3(6, 17, "START", 0); t3(6, 19, "SERVICE", 0); t3(6, 21, "TEST", 0);
		t3c(25, "1P 2P START EXIT", 0);
	}
	for (int k = 0; k < 3; k++) tm_bits(15, 8 + 2 * k, pad[k], 7);
	tm_bits(15, 15, sys >> 12 & 7, 3);
	tm_bits(15, 17, sys >> 8 & 7, 3);
	tm_bits(15, 19, sys >> 2 & 1, 1);
	tm_bits(15, 21, sys >> 1 & 1, 1);
}
static void tm_dip(const TestMenu *t, int whole)
{
	if (whole) { text_clear(); t3c(1, "DIP SWITCH", 3); t3c(25, "1P SHOT1 SHOT2 CHANGE  1P 2P START EXIT", 0); }
	for (int k = 0; k < DIP_ITEMS; k++) {
		int pal = k == t->dip_cur ? 2 : 0;
		t3(2, 4 + k, k == t->dip_cur ? ">" : " ", 2);
		t3(4, 4 + k, dip_name(k), pal);
		blank_row(4 + k, 27, 20);
		t3(27, 4 + k, dip_text(k, dip_live(k, dsw)), pal);
	}
}
/* 8 CPU PARTNERS (FF3AE's: docs/partner.md): the SNES's AUTO 2P PLAY as a setting, its PARTNER LEVEL as its option
 * menu has it (WEAK / NORMAL / STRONG). CPU PARTNERS is the most COMs a player may choose on the title's menu (the
 * ruling of 2026-12-24): OFF no menu, P2 up to one, P2+P3 up to two */
static void tm_partner(const TestMenu *t, int whole)
{
	static const char *const name[TM_OPT_ROWS] = { "CPU PARTNERS", "PARTNER LEVEL" };
	static const char *const text[TM_OPT_ROWS][TM_OPT_VALUES] = { { "OFF", "P2", "P2+P3" }, { "WEAK", "NORMAL", "STRONG" } };
	if (whole) {
		text_clear(); t3c(1, "CPU PARTNERS", 3); t3c(25, "1P SHOT1 SHOT2 CHANGE  1P 2P START EXIT", 0);
		t3(4, 8, "CPU PARTNERS: THE MOST CPUS A PLAYER", 0);
		t3(4, 9, "MAY CHOOSE ON THE TITLE AFTER 1P START", 0);
	}
	for (int k = 0; k < TM_OPT_ROWS; k++) {
		int pal = k == t->dip_cur ? 2 : 0;
		t3(2, 4 + k, k == t->dip_cur ? ">" : " ", 2);
		t3(4, 4 + k, name[k], pal);
		blank_row(4 + k, 27, 20);
		t3(27, 4 + k, text[k][popt[k] < TM_OPT_VALUES ? popt[k] : 0], pal);
	}
}
static void tm_colour_bars(void)                        /* 4 COLOR BAR: red, green, blue, white ramps (16 steps) */
{
	uint16_t words[16];                                 /* (on the stack: the work RAM is nearly full) */
	text_clear();
	for (int c = 0; c < 4; c++) {
		for (int i = 0; i < 16; i++) {
			unsigned v = (unsigned)i;
			words[i] = (uint16_t)(0xF000 | (c == 0 || c == 3 ? v << 8 : 0) | (c == 1 || c == 3 ? v << 4 : 0) | (c == 2 || c == 3 ? v : 0));
		}
		cps2_palette(1, (24 + c) * 16, words, 16);
#ifdef ARC_S1_SOLID
		for (int i = 0; i < 15; i++)                    /* (pen 15 is transparent: 15 steps and black) */
			for (int r = 0; r < 4; r++)
				for (int x = 0; x < 2; x++) put(8 + 2 * i + x, 4 + 5 * c + r, ARC_S1_SOLID + (unsigned)i, (unsigned)(24 + c));
#endif
	}
	t3c(25, "1P 2P START EXIT", 0);
}
static void tm_dots(void)                               /* 5 DOT CROSS HATCH: a grid of dots and lines */
{
	text_clear();
	for (int r = 0; r < 28; r++)
		for (int c = 0; c < 48; c++)
			put(c, r, S1_BG3 + ((r & 1) && (c & 1) ? '+' : (r & 1) ? '-' : (c & 1) ? '!' : '.'), 8);
}
static void tm_memory(TestMenu *t)                      /* 7 MEMORY CHECK: the GFX RAM's tilemaps and the object RAM */
{
	static const struct { const char *name; uint32_t a, n; } part[] = {
		{ "OBJ RAM", 0x700000, 0x2000 }, { "OBJ RAM 2", 0x708000, 0x2000 }, { "ROW RAM", 0x90C000, 0x4000 },
	};
	text_clear();
	t3c(2, "MEMORY CHECK", 3);
	for (unsigned i = 0; i < sizeof part / sizeof part[0]; i++) {
		volatile uint16_t *m = (volatile uint16_t *)part[i].a;
		int ok = 1;
		for (uint32_t w = 0; w < part[i].n / 2; w++) {
			uint16_t keep = m[w];
			m[w] = 0x5555; if (m[w] != 0x5555) ok = 0;
			m[w] = 0xAAAA; if (m[w] != 0xAAAA) ok = 0;
			m[w] = keep;
			if (!(w & 1023)) scene_frame_wait();
		}
		t3(12, 6 + 2 * i, part[i].name, 0);
		t3(26, 6 + 2 * i, ok ? "OK" : "NG", ok ? 0 : 1);
	}
	for (int k = 0; k < 120; k++) { frame_begin(); frame_end(); }
	tm_back(t);
}
/* 3 SOUND & VOICE: the SNES's option menu's sound test lists, read from the cart (its MUSIC $EC:86A7 -> $EC:88EC,
 * its SOUND $EC:86E4 -> $EC:8919): codes 1-$15 its music 1-$15 (the set from $EC:8903, command 1: the set loaded,
 * its item 1 played), $21-$65 its sounds 1-$45 (the set and the item from $EC:894B; command 4, the set loaded
 * (2), the item on slot 2 ($0B)); 0 (STOP) everything off. The other codes play nothing. */
#define TM_MUSIC_LAST 0x15
#define TM_SOUND_LAST 0x45
static void tm_sound(unsigned code)
{
	if (code == 0) { snd_command(0x00, 0); return; }
	if (code <= TM_MUSIC_LAST) {
		unsigned set = cart8(0xec8903 + code);
		if (set) snd_command(0x01, set);
		return;
	}
	if (code < 0x21 || code > 0x20 + TM_SOUND_LAST) return;
	unsigned n = code - 0x20, set = cart8(0xec894b + 2 * n), item = cart8(0xec894c + 2 * n);
	snd_command(0x04, 0);
	if (!set) return;
	snd_command(0x02, set);
	if (item) snd_command(0x0b, item);
}
static void test_menu(void)
{
	TestMenu t;
	uint8_t was[3] = { dsw[0], dsw[1], dsw[2] }, popt_was[TM_OPT_ROWS] = { popt[0], popt[1] };
	snd_command(0x04, 0);
	screen_black();
	SCREEN_ID = SCR_TEST;
	tm_init(&t);
	for (;;) {
		frame_begin();
		frame_end();
		TestInput in;
		in.sys = (uint16_t)((sys >> 12 & 7) | (sys >> 8 & 7) << 4 | (sys >> 2 & 1) << 7 | (sys >> 1 & 1) << 8);
		for (int k = 0; k < 3; k++) in.pad[k] = (uint8_t)pad[k];
		unsigned scr = t.screen;
		tm_frame(&t, &in, dsw, popt);
		if (t.sound >= 0) tm_sound((unsigned)t.sound);
		if (t.exit) break;
		int whole = t.redraw & 1 || scr != t.screen;
		if (t.screen != TM_OUTPUT && tm_out) { tm_out = 0; counters_out(); }   /* (left: the locks open again) */
		switch (t.screen) {
		case TM_MENU: if (t.redraw) tm_draw_menu(&t, whole); break;
		case TM_INPUT: tm_input(whole); break;
		case TM_OUTPUT:
			if (whole) { text_clear(); t3c(2, "OUTPUT", 3); t3(8, 6, "COIN LOCK 1P", 0); t3(8, 8, "COIN LOCK 2P", 0);
				t3(8, 10, "COIN LOCK 3P", 0); t3(8, 13, "COIN COUNTER 1  1P SHOT2", 0); t3(8, 15, "COIN COUNTER 2  2P SHOT2", 0);
				t3c(25, "1P 2P START EXIT", 0); }
			for (int k = 0; k < 3; k++) t3(22, 6 + 2 * k, t.lock >> k & 1 ? "ON   (SHOT1)" : "OFF  (SHOT1)", t.lock >> k & 1 ? 2 : 0);
			tm_out = (uint8_t)((t.ctr[0] ? 1 : 0) | (t.ctr[1] ? 2 : 0) | t.lock << 4);
			counters_out();
			break;
		case TM_SOUND:
			if (whole) { text_clear(); t3c(2, "SOUND & VOICE", 3); t3(10, 10, "CODE", 0);
				t3c(25, "SHOT1 REQUEST SHOT2 STOP  1P 2P START EXIT", 0); }
			{ char b[3]; b[0] = "0123456789ABCDEF"[t.code >> 4]; b[1] = "0123456789ABCDEF"[t.code & 15]; b[2] = 0; t3(16, 10, b, 2);
				t3(20, 10, t.code && t.code <= TM_MUSIC_LAST ? "MUSIC" : t.code > 0x20 && t.code <= 0x20 + TM_SOUND_LAST ? "SOUND" : "     ", 0); }
			break;
		case TM_COLOR: if (whole) tm_colour_bars(); break;
		case TM_DOT: if (whole) tm_dots(); break;
		case TM_DIP: if (t.redraw || whole) tm_dip(&t, whole); break;
		case TM_MEMORY: tm_memory(&t); break;
		case TM_PARTNER: if (t.redraw || whole) tm_partner(&t, whole); break;
		}
		t.redraw = 0;
	}
	if (dsw[0] != was[0] || dsw[1] != was[1] || dsw[2] != was[2] || popt[0] != popt_was[0] || popt[1] != popt_was[1])
		settings_save();
	settings_apply();
	tm_out = 0;
	counters_out();
	text_palettes();
	screen_black();
}
