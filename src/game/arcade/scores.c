/* The score table and the initials entry (scores.h): FF2AE's shell.c, its table part, with FF3's characters. */
#include "scores.h"

#define PAD_DOWN 0x04
#define PAD_UP 0x08
#define PAD_B1 0x10
#define PAD_B2 0x20

/* the power-on table: 50,000 down to 10,000 (BCD), as FF2AE's */
static const uint8_t table_score0[SCORE_ROWS] = { 0x05, 0x04, 0x03, 0x02, 0x01 };   /* x 10,000 */
static const char table_name[SCORE_ROWS][3] = { { 'C', 'A', 'P' }, { 'G', 'U', 'Y' }, { 'H', 'A', 'G' },
	{ 'L', 'U', 'C' }, { 'D', 'E', 'A' } };
static const uint8_t table_look[SCORE_ROWS] = { 1, 1, 2, 3, 4 };

static uint8_t letter_of(char c) { return (uint8_t)(c >= 'A' && c <= 'Z' ? c - 'A' : c == '.' ? 26 : 27); }

void scores_default(ScoreTable *t)
{
	for (int i = 0; i < SCORE_ROWS; i++) {
		t->row[i].score[0] = t->row[i].score[2] = t->row[i].score[3] = 0;
		t->row[i].score[1] = table_score0[i];
		for (int j = 0; j < 3; j++) t->row[i].name[j] = letter_of(table_name[i][j]);
		t->row[i].look = table_look[i];
	}
}

uint32_t scores_row(const ScoreTable *t, int row)
{
	const uint8_t *b = t->row[row].score;
	return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
}

int scores_place(Scores *s, const uint32_t best[3], const uint8_t look[3])
{
	ScoreTable *t = &s->table;
	int any = 0, k, i, j;
	uint8_t placed[3] __attribute__((aligned(2))) = { 0, 0, 0 };   /* (aligned: GCC clears it with a word store,
	                                                            * an address error at an odd stack offset) */
	for (k = 0; k < 3; k++) { s->entry[k].active = 0; s->entry[k].pos = 0; s->entry[k].held = 0; s->entry[k].row = -1; }
	for (;;) {                                                    /* the best score not yet placed first */
		int who = -1;
		for (k = 0; k < 3; k++)
			if (!placed[k] && best[k] > scores_row(t, SCORE_ROWS - 1) && (who < 0 || best[k] > best[who])) who = k;
		if (who < 0) break;
		placed[who] = 1;
		for (i = 0; i < SCORE_ROWS - 1 && scores_row(t, i) >= best[who]; i++) ;   /* below equal scores */
		for (j = SCORE_ROWS - 1; j > i; j--) t->row[j] = t->row[j - 1];
		for (k = 0; k < 3; k++)                                   /* rows pushed down */
			if (s->entry[k].active && s->entry[k].row >= i) s->entry[k].row++;
		t->row[i].score[0] = (uint8_t)(best[who] >> 24);
		t->row[i].score[1] = (uint8_t)(best[who] >> 16);
		t->row[i].score[2] = (uint8_t)(best[who] >> 8);
		t->row[i].score[3] = (uint8_t)best[who];
		t->row[i].name[0] = 0;                                    /* 'A', the rest blank */
		t->row[i].name[1] = t->row[i].name[2] = 27;
		t->row[i].look = look[who];
		s->entry[who].active = 1;
		s->entry[who].row = (int8_t)i;
		any = 1;
	}
	for (k = 0; k < 3; k++)                                       /* one pushed off the table enters nothing */
		if (s->entry[k].active && s->entry[k].row >= SCORE_ROWS) { s->entry[k].active = 0; s->entry[k].row = -1; }
	s->count = SCORE_ENTRY_TIME;
	s->tick = SCORE_TICK;
	return any;
}

int scores_entry_frame(Scores *s, const uint8_t pad[3], const uint8_t prev[3])
{
	int k, left = 0;
	for (k = 0; k < 3; k++) {
		ScoreEntry *e = &s->entry[k];
		uint8_t pressed = (uint8_t)(pad[k] & ~prev[k]), dir = (uint8_t)(pad[k] & (PAD_UP | PAD_DOWN));
		if (!e->active || e->pos >= 3) continue;
		uint8_t *name = s->table.row[e->row].name;
		if (dir) {
			uint8_t step = 0;
			e->held++;
			if (e->held == 1) step = 1;
			else if (e->held >= 16) { step = 1; e->held = 10; }     /* again after 16 frames, then every 6 */
			if (step) {
				uint8_t v = name[e->pos];
				name[e->pos] = (uint8_t)(dir & PAD_UP ? (v + 1 == SCORE_LETTERS ? 0 : v + 1) : (v ? v - 1 : SCORE_LETTERS - 1));
			}
		} else e->held = 0;
		if (pressed & PAD_B1) {
			e->pos++;
			if (e->pos < 3 && name[e->pos] == 27) name[e->pos] = name[e->pos - 1];   /* the next letter starts at this one */
		} else if ((pressed & PAD_B2) && e->pos) {
			name[e->pos] = 27;
			e->pos--;
		}
		if (e->pos < 3) left = 1;
	}
	if (left && --s->tick == 0) {
		s->tick = SCORE_TICK;
		if (s->count) s->count--;
		else left = 0;
	}
	if (left) return 1;
	for (k = 0; k < 3; k++) { s->entry[k].active = 0; s->entry[k].row = -1; }
	return 0;
}
