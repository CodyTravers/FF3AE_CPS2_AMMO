#ifndef FF3_GAME_H
#define FF3_GAME_H
#include <stdint.h>

/* the game as FF3 runs it (game.c): the stage start and a frame of the main loop's logic with every task */
typedef uint32_t (*TaskFn)(uint32_t resume);
TaskFn task_of(uint32_t pc);           /* the port of a task's resume point, 0: none (presentation) */
int run_slice(TaskFn fn, uint32_t pc, uint32_t *yield);   /* the host's: 0 when a path is not ported */
void run_tasks(void);                  /* every task's slice, in table order */
void tasks_prewarm(void);              /* the task table's ports looked up ahead (an area's start: a memo) */
void game_options(void);               /* the title / select screens' settings (1P, Guy): the shell's later */
void game_stage_start(void);           /* $C0:11EE: the stage load and its task table */
/* SNES pad bits; one frame of the main loop's logic. Returns GAME_AREA_OVER when the main loop leaves ($0406 set,
 * or no player left: $0406 = $FF), GAME_SLOW on a slow-motion frame ($0470: the SNES waits 5 frames) */
enum { GAME_AREA_OVER = 1, GAME_SLOW = 2 };
int game_frame(uint16_t pad1, uint16_t pad2, uint16_t pad3);   /* pad3: P3 (arcade, p3.h) */
/* the platform's (weak defaults: nothing): the brightness $1E21 each frame ($C0:E3F3), and the colour math the
 * screen flash writes ($C0:2818: CGADSUB, $100 = unchanged; COLDATA) */
void screen_bright(unsigned level);
void screen_math(unsigned cgadsub, unsigned coldata);
/* $C0:E4AA: the brightness down by $1E20 (to 0): a frame of the area's fade-out ($C0:1311) */
void bright_down(void);

#endif
