/* FF3 Arcade Edition, Milestone 0 test ROM for CPS-2 (MAME set ddsom layout; docs/cps2_hw.md).
 *
 * Phases (vblank frames):
 *   0-59      calibrate: the idle loop's iterations per frame with no work (IDLE_MAX)
 *   60-899    stage 1's first area on scroll2 (BG1) and scroll3 (BG2) at 384 wide, the camera panning; Guy walking;
 *             the frame meter on scroll1
 *   900-      stress: STRESS_OBJECTS walking Guys (3 players + 10 enemies) with each object's logic cost stood in by
 *             burn(): a player PLAYER_COST, an enemy ENEMY_COST per mille of the frame (FF2AE's measured costs)
 * SOUND_TEST (tools/sound/build_qs.sh): the Z80 is let out of reset ($804040 bit 3) and, at frame 2, the
 *             play command (1) goes to the QSound player's command byte (shared RAM $618001 = Z80 $C000).
 * Results for MAME Lua (tools/cps2/m0_meter.lua) at $FFF800: frame load per mille (word), the frame's object
 * count (word), the vblank count (long), the worst load since the stress began (word), dropped vblanks (word).
 */
#include <stdint.h>
#include "assets.h"

#include "cps2.h"         /* game/hw: the CPS-2 layer (M1 step 1) */
#define REG16 CPS2_REG16

#define STRESS_FRAME 900
#define STRESS_OBJECTS 13
#define PLAYERS 3
#define PLAYER_COST 30      /* per mille of a frame, FF2AE 3P: about 30 a player */
#define ENEMY_COST 10       /* FF2AE: about 1% a thug */

extern void watchdog(void);
static volatile uint32_t vbl;
static uint32_t idle_max, burn_max;

struct meter { uint16_t load, objects; uint32_t frame; uint16_t worst, dropped; };
#define METER (*(volatile struct meter *)0xFFF800)

void vblank(void)
{
	vbl++;
	cps2_vblank();
}

static void text(int col, int row, const char *s)
{
	for (; *s; s++, col++) {
		int g = 0;
		while (font_chars[g] && font_chars[g] != *s) g++;
		cps2_tile(CPS2_SCROLL1, cps2_s1_off(col, row), (uint16_t)(S1_BASE + g), 0);
	}
}

static void number(int col, int row, unsigned v, int digits)
{
	char b[8];
	b[digits] = 0;
	for (int i = digits - 1; i >= 0; i--) { b[i] = '0' + v % 10; v /= 10; }
	text(col, row, b);
}

static void setup(void)
{
	static const uint16_t white = 0xFFFF;
	cps2_video_init();
	cps2_scroll(1, 0, 0);
	cps2_palette(0, 0, pal_guy, 16);
	cps2_palette(1, 0, &white, 1);                       /* scroll1 palette 0: the font's pen 0 white */
	cps2_palette(2, 0, pal_s2, PAL_S2_N * 16);
	cps2_palette(3, 0, pal_s3, PAL_S3_N * 16);
	for (int r = 0; r < S2_ROWS; r++)
		for (int c = 0; c < S2_COLS; c++) {
			const uint16_t *e = &map_s2[2 * (r * S2_COLS + c)];
			if (e[0] == 0xFFFF) continue;
			cps2_tile(CPS2_SCROLL2, cps2_s2_off(c, r), e[0], e[1]);
		}
	for (int r = 0; r < S3_ROWS; r++)
		for (int c = 0; c < 64; c++) {            /* the 384 px of BG2 repeated across the tilemap */
			const uint16_t *e = &map_s3[2 * (r * S3_COLS + c % S3_COLS)];
			if (e[0] == 0xFFFF) continue;
			cps2_tile(CPS2_SCROLL3, cps2_s3_off(c, r), e[0], e[1]);
		}
}

static void draw_guy(int x, int y, int frame)
{
	for (int i = guy_frame_start[frame]; i < guy_frame_start[frame + 1]; i++)
		cps2_sprite(x + guy_pieces[3 * i], y + guy_pieces[3 * i + 1], (uint16_t)guy_pieces[3 * i + 2], 0, 2);
}

/* burn(n): n units of the stand-in for an object's logic; burn_max units fill one frame (measured in calibrate_burn,
   so the stress figure does not depend on how the compiler shapes this loop or the idle loop) */
static void __attribute__((noinline)) burn(uint32_t n)
{
	volatile uint32_t c = 0;
	while (n--) c++;
}

int main(void)
{
	setup();
	__asm__ volatile("move.w #0x2000, %sr");
	uint32_t last = vbl, f = 0;
	int cam = 0, dir = 1, gx = -40;
	METER.worst = 0; METER.dropped = 0;
	text(1, 1, "FF3 AE M0 CPS2");
#ifdef SOUND_TEST
	REG16(0x804040) = 0x0008;            /* Z80 out of reset */
	text(1, 2, "QSOUND STAGE 1 SONG");
#endif
	for (;;) {
		/* idle: count until the next vblank */
		volatile uint32_t idle = 0;
		while (vbl == last) idle++;
		uint32_t now = vbl;
		if (now - last > 1 && f > 60) METER.dropped += (uint16_t)(now - last - 1);
		last = now;
		f++;
		watchdog();
#ifdef SOUND_TEST
		if (f == 2) REG16(0x618000) = 1;    /* play (Z80 $C000) */
#endif
		if (f <= 30) { if (idle > idle_max) idle_max = idle; continue; }
		if (f == 31) {                  /* burn units in one frame: chunks of 64 until the next vblank */
			uint32_t start = vbl, n = 0;
			while (vbl == start) ;
			start = vbl;
			while (vbl == start) { burn(64); n += 64; }
			burn_max = n;
			last = vbl;
			continue;
		}
		if (f <= 60) continue;
		uint16_t load = idle >= idle_max ? 0 : (uint16_t)(1000 - idle * 1000 / idle_max);
		METER.load = load; METER.frame = now;
		if (f > STRESS_FRAME + 60 && load > METER.worst) METER.worst = load;
		/* camera: pan the 768 px of scroll2 back and forth, scroll3 at half speed */
		cam += dir; if (cam >= 768 - 384 || cam <= 0) dir = -dir;
		cps2_scroll(2, cam, 16);
		cps2_scroll(3, cam / 2, 16);
		cps2_sprites_begin();
		int anim = (f / 6) % 8;
		if (f < STRESS_FRAME) {
			gx += 1; if (gx > 384 + 40) gx = -40;
			draw_guy(gx, 190, anim);
			METER.objects = 1;
		} else {
			for (int k = 0; k < STRESS_OBJECTS; k++) {
				int x = 30 + (k % 5) * 75 + (int)((f + 17 * k) % 40), y = 120 + (k / 5) * 40;
				draw_guy(x, y, (anim + k) % 8);
				burn(burn_max * (k < PLAYERS ? PLAYER_COST : ENEMY_COST) / 1000);
			}
			METER.objects = STRESS_OBJECTS;
		}
		cps2_sprites_end();
		if (f & 15) continue;           /* the meter's own text every 16 frames, so it hardly weighs */
#ifdef SOUND_TEST
		{   /* the QSound player's status bytes (shared RAM, low bytes): $16 reached init, $15 ready ($A5),
		       $10 its frame counter, $14 the last command, $11 playing */
			const volatile uint16_t *sh = (const volatile uint16_t *)0x618000;
			number(1, 26, sh[0x16] & 0xFF, 3); number(5, 26, sh[0x15] & 0xFF, 3);
			number(9, 26, sh[0x10] & 0xFF, 3); number(13, 26, sh[0x14] & 0xFF, 3);
			number(17, 26, sh[0x11] & 0xFF, 3);
		}
#endif
		text(1, 3, "LOAD"); number(6, 3, load, 4); text(11, 3, "/1000");
		text(1, 4, "OBJ"); number(6, 4, METER.objects, 4);
		text(1, 5, "MAX"); number(6, 5, METER.worst, 4);
		text(1, 6, "DROP"); number(6, 6, METER.dropped, 4);
	}
}
