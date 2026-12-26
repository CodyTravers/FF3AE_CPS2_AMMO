/*
 * FF3 Arcade Edition, Milestone 0: a QSound song player for the CPS-2 Z80 (our own code).
 *
 * Hardware (docs/cps2_hw.md section 4; MAME qsound.cpp, qsoundhle.cpp): QSound command = data word
 * to $D000 (high) / $D001 (low), then the register number to $D002; $D007 bit 7 = ready for the next
 * command. Per channel c: register 8c+1 start / current address, 8c+2 rate (4.12, 1.0 = one sample
 * per 24,038 Hz output sample), 8c+3 phase, 8c+4 loop length, 8c+5 end, 8c+6 volume ($4000 = 1.0),
 * $80+c pan ($110 left, $120 centre, $130 right); the bank of channel c is register 8(c-1) (the bank
 * applies to the next channel), value $8000 | bank (sample address bits 16-23).
 * Timing: IRQ0 at 250 Hz counts frames (crt0.s); the main loop runs one frame per count.
 *
 * Command: the 68000 writes a byte to shared RAM $C000 (68000 $618001): 1 = play the song, $FF = stop.
 * Status for the test scripts at $C010-$C01F: $C010 frame counter, $C011 playing, $C012/$C013 the
 * song tick (low, high), $C014 the last command taken, $C015 init done ($A5).
 *
 * Song data at $1000 (tools/sound/qs_song.py): "QS", track count, 0, tempo (16-bit), instrument
 * table, rate table, then per track the stream start, then per track the loop address (0 = none).
 * Instrument (10 bytes): bank word, start, loop length, end, envelope table (count, then one level
 * 0-255 per 4 ms frame; the last one holds).
 * Tempo: each frame adds the tempo to an accumulator; every 625 is one sequence tick (the SNES
 * driver's tempo / 250 ticks per 10 ms).
 * Track byte code:
 *   $00-$DF  note: rate table entry; it lasts the default wait, keys off after the default gate
 *   $E0 i    instrument            $E1 n    hold n ticks (no key-off)
 *   $E2 p    pan 0-32              $E3      the next note slurs (pitch only, no new key-on)
 *   $E4 lo hi f   the next note glides from rate hi:lo over f frames
 *   $E5 v    volume 0-255          $E6 w g  default wait and gate (g 0 = no key-off)
 *   $E7 lo hi     note with the rate given
 *   $FE      jump to the track's loop address      $FF  end of the track
 */
#include <stdint.h>

#define QS_HI    (*(volatile uint8_t *)0xD000)
#define QS_LO    (*(volatile uint8_t *)0xD001)
#define QS_REG   (*(volatile uint8_t *)0xD002)
#define QS_READY (*(volatile uint8_t *)0xD007)
#define QS_BANK  (*(volatile uint8_t *)0xD003)   /* bits 0-3 Z80 ROM bank; bit 7 = 1 lets the DSP run (the board
                                                     holds the DSP16 in reset until then: jtcps15_sound.v dsp_rst,
                                                     as Capcom's drivers set it; MAME's HLE ignores the bit) */
#define SH       ((volatile uint8_t *)0xC000)
#define SONG     ((const uint8_t *)0x1000)
#define MAXTR    16
#define REL_FRAMES 2

volatile uint8_t frames;

struct voice {
	const uint8_t *pc;
	const uint8_t *loop;
	const uint8_t *env;
	uint16_t rate, rate_to;
	int16_t rate_step;
	uint16_t lastvol;
	uint8_t active, on, wait, gate, dw, dg;
	uint8_t vol, ins, pan, slur;
	uint8_t envlen, envpos, rel;
	uint8_t slide, pnext;
	uint16_t pfrom;
	uint8_t pframes;
};

static struct voice tr[MAXTR];
static uint8_t ntr;
static uint16_t tempo, acc, tick;
static const uint8_t *instab;
static const uint16_t *rates;

static void qs_w(uint8_t reg, uint16_t v)
{
	while (!(QS_READY & 0x80))
		;
	QS_HI = v >> 8;
	QS_LO = v & 0xFF;
	QS_REG = reg;
}

static uint16_t rd16(const uint8_t *p)
{
	return p[0] | ((uint16_t)p[1] << 8);
}

static void set_vol(uint8_t c, uint16_t v)
{
	struct voice *t = &tr[c];
	if (v != t->lastvol) {
		qs_w((c << 3) | 6, v);
		t->lastvol = v;
	}
}

static void key_on(uint8_t c)
{
	struct voice *t = &tr[c];
	const uint8_t *in = instab + 10 * t->ins;
	qs_w(((c - 1) & 15) << 3, rd16(in));          /* bank (register of the channel before) */
	qs_w((c << 3) | 6, 0);
	t->lastvol = 0;
	qs_w((c << 3) | 1, rd16(in + 2));             /* start */
	qs_w((c << 3) | 3, 0);                        /* phase */
	qs_w((c << 3) | 4, rd16(in + 4));             /* loop length */
	qs_w((c << 3) | 5, rd16(in + 6));             /* end */
	qs_w((c << 3) | 2, t->rate);
	t->env = (const uint8_t *)rd16(in + 8);
	t->envlen = t->env[0];
	t->envpos = 0;
	t->rel = 0;
	t->on = 1;
}

static void key_off(uint8_t c)
{
	struct voice *t = &tr[c];
	if (t->on) {
		t->on = 0;
		t->rel = REL_FRAMES;
	}
}

static void note(uint8_t c, uint16_t rate)
{
	struct voice *t = &tr[c];
	t->wait = t->dw;
	t->gate = t->dg;
	if (t->pnext) {
		t->pnext = 0;
		t->rate = t->pfrom;
		t->rate_to = rate;
		t->rate_step = (int16_t)((int16_t)(rate - t->pfrom) / (int16_t)t->pframes);
		t->slide = t->pframes;
	} else {
		t->rate = rate;
		t->slide = 0;
	}
	if (t->slur && t->on) {
		qs_w((c << 3) | 2, t->rate);
	} else {
		key_on(c);
	}
	t->slur = 0;
}

static void events(uint8_t c)
{
	struct voice *t = &tr[c];
	const uint8_t *p = t->pc;
	for (;;) {
		uint8_t b = *p++;
		if (b < 0xE0) {
			note(c, rates[b]);
			break;
		}
		switch (b) {
		case 0xE0: t->ins = *p++; break;
		case 0xE1: t->wait = *p++; t->pc = p; return;
		case 0xE2:
			t->pan = *p++;
			qs_w(0x80 + c, 0x110 + t->pan);
			break;
		case 0xE3: t->slur = 1; break;
		case 0xE4:
			t->pfrom = rd16(p);
			t->pframes = p[2];
			t->pnext = 1;
			p += 3;
			break;
		case 0xE5: t->vol = *p++; break;
		case 0xE6: t->dw = p[0]; t->dg = p[1]; p += 2; break;
		case 0xE7: note(c, rd16(p)); p += 2; t->pc = p; return;
		case 0xFE:
			p = t->loop;
			break;
		default:
			key_off(c);
			t->active = 0;
			t->pc = p;
			return;
		}
	}
	t->pc = p;
}

static void seq_tick(void)
{
	uint8_t c;
	for (c = 0; c < ntr; c++) {
		struct voice *t = &tr[c];
		if (!t->active)
			continue;
		if (t->gate && --t->gate == 0)
			key_off(c);
		if (t->wait && --t->wait)
			continue;
		events(c);
	}
	tick++;
}

static void frame_update(void)
{
	uint8_t c;
	for (c = 0; c < ntr; c++) {
		struct voice *t = &tr[c];
		uint16_t v;
		if (t->slide) {
			t->slide--;
			t->rate = t->slide ? (uint16_t)(t->rate + t->rate_step) : t->rate_to;
			qs_w((c << 3) | 2, t->rate);
		}
		if (t->on) {
			v = (uint16_t)t->vol * t->env[1 + t->envpos];
			if (t->envpos + 1 < t->envlen)
				t->envpos++;
			v >>= 2;
		} else if (t->rel) {
			t->rel--;
			v = t->rel ? (t->lastvol >> 1) : 0;
		} else {
			v = 0;
		}
		set_vol(c, v);
	}
}

static void stop_all(void)
{
	uint8_t c;
	for (c = 0; c < 16; c++) {
		tr[c].active = 0;
		tr[c].on = 0;
		tr[c].rel = 0;
		tr[c].slide = 0;
		qs_w((c << 3) | 6, 0);
		tr[c].lastvol = 0;
	}
	SH[0x11] = 0;
}

static void start_song(void)
{
	uint8_t c;
	stop_all();
	if (SONG[0] != 'Q' || SONG[1] != 'S')
		return;
	ntr = SONG[2];
	if (ntr > MAXTR)
		ntr = MAXTR;
	tempo = rd16(SONG + 4);
	instab = (const uint8_t *)rd16(SONG + 6);
	rates = (const uint16_t *)rd16(SONG + 8);
	for (c = 0; c < ntr; c++) {
		struct voice *t = &tr[c];
		t->pc = (const uint8_t *)rd16(SONG + 10 + 2 * c);
		t->loop = (const uint8_t *)rd16(SONG + 10 + 2 * ntr + 2 * c);
		t->active = 1;
		t->wait = 0;
		t->gate = 0;
		t->dw = 24;
		t->dg = 23;
		t->vol = 200;
		t->ins = 0;
		t->slur = 0;
		t->pnext = 0;
		qs_w(0x80 + c, 0x120);
	}
	acc = 0;
	tick = 0;
	SH[0x11] = 1;
}

void main(void)
{
	uint8_t last = 0, cmd, seen = 0;
	QS_BANK = 0x80;                 /* DSP out of reset, bank 0, before the first register write */
	SH[0x16] = 0x5A;                /* heartbeat: the Z80 got this far */
	stop_all();
	for (cmd = 0; cmd < 16; cmd++)
		qs_w(0x80 + cmd, 0x120);
	SH[0x15] = 0xA5;
	__asm__("ei");
	for (;;) {
		while (frames == last)
			;
		last++;
		SH[0x10] = last;
		cmd = SH[0];
		if (cmd != seen) {
			seen = cmd;
			SH[0x14] = cmd;
			if (cmd == 1)
				start_song();
			else if (cmd == 0xFF)
				stop_all();
		}
		if (SH[0x11]) {
			acc += tempo;
			while (acc >= 625) {
				acc -= 625;
				seq_tick();
			}
			frame_update();
			SH[0x12] = tick & 0xFF;
			SH[0x13] = tick >> 8;
		}
	}
}
