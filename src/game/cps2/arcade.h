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
int arcade_continue(void);                  /* nobody left in play ($0406 = $FF): the continue screen over the area;
                                             * 1: players drop back in there, 0: GAME OVER shown, the game ends */
int arcade_dropping(void);                  /* a continue's drop-in is under way (main.c: not a new "nobody left") */
int arcade_continue_restart(void);          /* the SNES's continue at an area's end ($C0:01A7 after it): 1 go on */
void arcade_play_over(int demo);            /* after a game (the initials entry) or a demo */
extern uint8_t arcade_demo;                     /* 1 while the demo plays (main.c: the sound muted by DEMO SOUNDS) */
extern uint8_t snd_mute;                        /* main.c snd_command: nothing sent */

/* arcade.c -> main.c */
void frame_wait(void);                      /* a frame with no sprites */
void text_clear(void);                      /* scroll1 blank (the font's space) */
void screen_after(void);                    /* the game's screen again after a shell screen (layers, palettes, HUD) */
unsigned in_word(int k);                    /* input word k (0 IN0, 1 IN1, 2 IN2; a -DBOT build: the bot's) */
void snd_command(unsigned cmd, unsigned arg);
