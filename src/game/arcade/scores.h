/* The score table and the initials entry, reused from FF2AE (ff2-arcade-cps1 game/arcade/shell.c: shell_init's
 * power-on table, shell_game_end, entry_frame; shell.h ShellTable / ShellEntry): five rows (score, three letters,
 * the character), best first; after a game, the players whose best score of the game beats the last row enter
 * their initials all at once (up / down the letter, held: again after 16 frames then every 6; button 1 takes it,
 * button 2 goes back a letter; 30 seconds). FF3's characters: 1 Guy, 2 Haggar, 3 Lucia, 4 Dean (slot +01).
 * On CPS-2 the table is kept in the board's EEPROM (game/cps2/arcade.c), where FF2AE's CPS-1 had none.
 * Freestanding C. */
#pragma once
#include <stdint.h>

#define SCORE_ROWS 5
#define SCORE_ENTRY_TIME 30           /* seconds of the initials entry */
#define SCORE_LETTERS 28              /* A-Z, '.', ' ' */
#define SCORE_TICK 60                 /* frames a second */
typedef struct {
	struct {
		uint8_t score[4];             /* BCD, big-endian */
		uint8_t name[3];              /* letters 0-27 (score_letter) */
		uint8_t look;                 /* the character (1-4) */
	} row[SCORE_ROWS];                /* best first */
} ScoreTable;
typedef struct {
	uint8_t active;                   /* the player is entering */
	uint8_t pos;                      /* the letter being chosen (0-2); 3: done */
	uint8_t held;                     /* frames up / down has been held (the repeat) */
	int8_t row;                       /* the table row it fills */
} ScoreEntry;
typedef struct {
	ScoreTable table;
	ScoreEntry entry[3];
	uint8_t count, tick;              /* the entry's clock: seconds, frames to the next */
} Scores;

#define score_letter(v) ((char)((v) < 26 ? 'A' + (v) : (v) == 26 ? '.' : ' '))
void scores_default(ScoreTable *t);                  /* the power-on table */
uint32_t scores_row(const ScoreTable *t, int row);   /* a row's score (BCD) */
/* the game's best scores (BCD, 0: did not play) and the characters: rows made for those that place; 1 when any
 * player enters initials (scores_entry_frame until it returns 0) */
int scores_place(Scores *s, const uint32_t best[3], const uint8_t look[3]);
/* one frame of the entry: pads active high, bit 0 Right 1 Left 2 Down 3 Up 4 button 1 5 button 2 (CPS-2 order);
 * 0 when every entry is done or the clock ran out */
int scores_entry_frame(Scores *s, const uint8_t pad[3], const uint8_t prev[3]);
