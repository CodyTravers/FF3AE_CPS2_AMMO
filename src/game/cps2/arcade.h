/* The arcade shell on CPS-2 (M4; docs/m4.md): FF2AE's coin-op shell around FF3's engine. game/cps2/arcade.c holds
 * the screens (the power-on notice, the title, the demo, the score table, the character select, the continue in
 * place, GAME OVER, the initials entry, the test menu); main.c calls it at these places only. */
#pragma once
#include <stdint.h>

/* main.c -> arcade.c */
void arcade_boot(void);                     /* power-on: the settings and the score table from the EEPROM, the notice */
int arcade_attract(void);                   /* the attract until a game starts (0: its players are in the options) or
                                             * a demo is due (1: its players are in the options) */
void arcade_players(void);                  /* after game_options: the picked players into the engine's options */
/* each game frame before game_frame: in0-in2 the input words as read (active low); pads the SNES pad words main.c
 * made of them, changed here (the demo's bot, Start only with a credit, a continue's drop-in); 1: the demo ends */
int arcade_game_frame(unsigned in0, unsigned in1, unsigned in2, uint16_t pads[3]);
/* each game frame after the engine's: a human's count begun (the continue screen in a one-human game), nobody in
 * play, an area's end with only counting humans; 0 nothing, 1 the play goes on ($0406 = $FF cleared, the area's
 * end held this frame), 2 the screen was shown, -1 the game is over (GAME OVER shown) */
int arcade_play_check(int area_over);
int arcade_dropping(void);                  /* a continue's drop-in is under way */
int arcade_continue_restart(void);          /* an area's end with nobody playing on: the continue screen (one human)
                                             * or the HUD counts (two or three); the next step (flow.h), FLOW_CONTINUE:
                                             * the game is over */
void arcade_area_started(void);             /* a new area started: the humans counting into it (two or three) */
void arcade_play_over(int demo);            /* after a game (the initials entry) or a demo */
extern uint8_t arcade_demo;                     /* 1 while the demo plays (main.c: the sound muted by DEMO SOUNDS) */
extern uint8_t snd_mute;                        /* main.c snd_command: nothing sent */

/* arcade.c -> main.c */
void frame_wait(void);                      /* a frame with no sprites */
void text_clear(void);                      /* scroll1 blank (the font's space) */
void screen_after(void);                    /* the game's screen again after a shell screen (layers, palettes, HUD) */
unsigned in_word(int k);                    /* input word k (0 IN0, 1 IN1, 2 IN2; a -DBOT build: the bot's) */
void snd_command(unsigned cmd, unsigned arg);
