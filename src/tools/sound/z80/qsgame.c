/*
 * FF3 Arcade Edition: the game's QSound player for the CPS-2 Z80 (our own code), from the Milestone 0 player
 * (qsplay.c: hardware notes, timing and the track byte code are as there).
 *
 * Three sound slots as FF3's SNES driver has them: slot 0 the music on channels 0-7, slots 1 and 2 the sound
 * effects on channels 8-11 and 12-15; each slot runs one item (a song or an effect) with its own tempo.
 *
 * Commands: a ring of 16 entries in shared RAM, written by the 68000 (game/cps2/main.c snd_command): entry k at
 * $C020 + 4k (command, argument low, argument high), then the head index at $C001. The commands are FF3's own
 * (the 65816's $C0:E09C, read with the SNES driver's port handler at ARAM $0779 / $18BB):
 *   0        the driver reloaded ($CC:0003): everything stops
 *   1 a      sound set a loaded ($CC:0009: everything stops, the driver restarts) and its item 1 on slot 0
 *   2 a      sound set a loaded, nothing played (the SNES sends $FC, which its driver ignores)
 *   3 a      item a & $1F on slot 0          4        slot 0 stops
 *   7 / 8    the master volume fades up / down ($F2 $FF $3C $7F / $00: over $3C * 6 driver increments, 7.2 s)
 *   9 a      stereo (a != 0) or mono (a = 0) ($F3; the driver's start-up sets stereo)
 *   $0A / $0B a  item a & $3F of the current set on slot 1 / 2, the argument's high byte a signed slot transpose
 *            in semitones ($F0: port 3 -> $03DC + slot, the driver's $DE; an item with its own $DE keeps it)
 *   Others (5 / 6: pause / resume, unused by the game) are ignored.
 * A set load and the driver reload put the master volume back to full and stereo, as the SNES driver's
 * start-up ($0C6D) does.
 * Status: $C010 frame counter, $C011 music playing, $C012/$C013 the music's tick, $C014 the last command,
 * $C015 init done ($A5), $C016 heartbeat ($5A), $C017 the current set, $C018 commands taken, $C019 the last
 * command's argument, $C01A slot 0's item bank ($FF = fixed ROM), $C01B the master volume, $C01C the effects'
 * key-ons (channels 8-15, counting), $C01D the last frame's idle loops / 4 (0: no time left; about 200 idle);
 * $C01F = $5A from the
 * 68000 once it has emptied the ring (the player waits for it).
 *
 * Data (tools/sound/qs_game.py), its directory's address at $0070: "QG", set count, item count; per item 3
 * bytes: its address (0 = none), its bank ($FF = the fixed ROM $0000-$7FFF, else a $8000-$BFFF bank: $D003
 * bits 0-3); per set a word: its list (0 = none): item count, then an item number per sound number ($FF = none).
 * Items as qsplay.c's song data; header byte 3 = 1 when the item sets its own slot transpose. Each item, with
 * its instruments, envelopes and rates, lies in one bank, so a slot's bank is selected before the player reads
 * that slot's data (its start, its ticks, its voices' envelopes). The word at $0072: the LFO's half-sine (128
 * bytes, round(128 sin(pi i / 128)) as the SNES driver's, computed into the fixed ROM by qs_game.py).
 *
 * The SNES driver's effects (tools/sound/qs_song.py, ff3_seq.py), ops beyond qsplay.c's:
 *   $E8 m dl dh rl rh pl ph d  LFO set-up (m $40 vibrato, $80 tremolo; delay steps, depth step 8.8, phase
 *            step, depth: the driver's own values): it runs from the next key-on (each key-on restarts it, a
 *            slurred note does not) in 10 ms steps (2 of every 5 frames) as the driver's $1483 does, the
 *            vibrato's rate written at those steps only. The output o = half-sine[phase bits 8-14]
 *            * depth >> 8, negative when phase bit 15 is set: vibrato moves the pitch by 2 o / 256 semitone (the
 *            rate times 1 + o * 2 ln 2 / 3072, written only when it changes); tremolo moves the volume by o
 *            attenuation steps (about 11 / 256 of it a step)
 *   $E9      LFO off (the pitch back at once)
 *   $EA e    echo send of the channel: register $BA + c = e * 64 (written at once)
 *   $EB fl fh el eh  echo feedback ($93) and the delay line's end ($D9, $554 + length, at most $7FF: longer lines run
 *            past the DSP's RAM, which jtcps2 played as noise; capped here too)
 * Fades within a note need no op: the converter cuts the note's wait and steps the volume ($E5, $E1).
 * The master fade (commands 7 / 8) runs in the driver's attenuation steps (the driver: $7F steps over $3C * 6
 * increments, every other 10 ms step, 7.2 s), the volume 2^(-attenuation / 16) as its table.
 */
#include <stdint.h>
#include <stddef.h>

#define QS_HI    (*(volatile uint8_t *)0xD000)
#define QS_LO    (*(volatile uint8_t *)0xD001)
#define QS_REG   (*(volatile uint8_t *)0xD002)
#define QS_READY (*(volatile uint8_t *)0xD007)
#define QS_BANK  (*(volatile uint8_t *)0xD003)   /* bits 0-3 Z80 ROM bank; bit 7 = 1 lets the DSP run (the board
                                                     holds the DSP16 in reset until then: jtcps15_sound.v dsp_rst,
                                                     as Capcom's drivers set it; MAME's HLE ignores the bit): every
                                                     write keeps bit 7 set */
#define SH       ((volatile uint8_t *)0xC000)
#define DIR      ((const uint8_t *)*(const uint16_t *)0x0070)   /* the data's address (qs_game.py) */
#define MAXTR    16
#define REL_FRAMES 2
#define FIXED    0xFF
#define SINE     ((const uint8_t *)*(const uint16_t *)0x0072)   /* the LFO's half-sine (qs_game.py) */
#define ECHO_END 0x7FF                            /* the echo line's end at most: the DSP16A's RAM ends there */
#define FADE_FRAMES 1800                          /* $3C * 6 increments, one every 20 ms, at 250 Hz */

volatile uint8_t frames;

struct voice {
	const uint8_t *instab;
	const uint16_t *rates;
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
	int8_t xp;                                    /* the slot transpose (semitones) */
	uint16_t outrate;                             /* the rate last written (the slide's or vibrato's) */
	uint8_t lfo_mode, lfo_d, lfo_st;              /* LFO: $40 vibrato / $80 tremolo, depth, state 0 off,
	                                                 2 delay, 3 depth rising, 4 running */
	uint16_t lfo_dly, lfo_ramp, lfo_rate;         /* its set-up (10 ms steps, 8.8 a step, a step) */
	uint16_t lfo_cnt, lfo_dep, lfo_ph;
	int16_t lfo_out;
	uint8_t rdirty;                               /* the rate to write again (slide, LFO, slur) */
	uint16_t vk, vk_rate;                         /* vib(): the rate's scale, and the rate it is for */
	uint8_t esend, esend_w;                       /* echo send byte, and the one written */
};

static struct voice tr[MAXTR];
static uint8_t busy[MAXTR];      /* the voice has work in frame_update (sounding, releasing, gliding, its rate or
                                    volume to write): the others are passed over at the cost of a byte test */
/* struct voice's offsets for frame_voices' assembly (checked below) */
#define V_SIZE    63
#define V_ENV     8
#define V_ENV1    9
#define V_LASTVOL 16
#define V_LASTVOL1 17
#define V_ON      19
#define V_VOL     24
#define V_ENVLEN  28
#define V_ENVPOS  29
#define V_REL     30
#define V_SLIDE   31
#define V_LFOMODE 39
#define V_LFOST   41
#define V_RDIRTY  56
typedef char v_check[(sizeof(struct voice) == V_SIZE && offsetof(struct voice, env) == V_ENV &&
	offsetof(struct voice, lastvol) == V_LASTVOL && offsetof(struct voice, on) == V_ON &&
	offsetof(struct voice, vol) == V_VOL && offsetof(struct voice, envlen) == V_ENVLEN &&
	offsetof(struct voice, envpos) == V_ENVPOS && offsetof(struct voice, rel) == V_REL &&
	offsetof(struct voice, slide) == V_SLIDE && offsetof(struct voice, lfo_mode) == V_LFOMODE &&
	offsetof(struct voice, lfo_st) == V_LFOST && offsetof(struct voice, rdirty) == V_RDIRTY) ? 1 : -1];
struct slot {
	uint16_t tempo, acc;
	uint8_t first, count, ntr, playing, bank;
};
static struct slot sl[3];
static uint16_t tick;
static const uint8_t *cur_set;   /* the current set's list: item count, item numbers */
static uint8_t cur_bank = FIXED;
static uint8_t mono;
static uint8_t lfo_acc, lfo_tick;                 /* the LFO's 10 ms steps: 2 of every 5 frames */
#define MSILENT  0x7F00                          /* the master attenuation (8.8): 0 full, $7F silent */
static int16_t master, master_to, master_step;
static uint8_t master_v = 255;                    /* the volume it gives (255 full) */
/* 2^(-n/16) for n = 0-15, 0.8 fixed point (the master fade's volume curve, as the driver's table) */
static const uint8_t att16[16] = { 255, 244, 234, 224, 215, 206, 197, 189, 181, 173, 166, 159, 152, 146, 140, 134 };

/* 2^(n/12) for n = 0-11, 1.15 fixed point */
static const uint16_t semi[12] = { 32768, 34716, 36781, 38968, 41285, 43740, 46341, 49097, 52016, 55109, 58386,
	61858 };

static void bank_sel(uint8_t b)
{
	if (b != FIXED && b != cur_bank) {
		QS_BANK = 0x80 | b;
		cur_bank = b;
	}
}

static void qs_w(uint8_t reg, uint16_t v)
{
	while (!(QS_READY & 0x80))
		;
	QS_HI = v >> 8;
	QS_LO = v & 0xFF;
	QS_REG = reg;
}

/* a * b, 8 x 8 bits (SDCC's own multiply is 16 x 16) */
static uint16_t mul8(uint8_t a, uint8_t b) __naked __sdcccall(0)
{
	(void)a;
	(void)b;
	__asm
	ld	hl, #2
	add	hl, sp
	ld	e, (hl)
	inc	hl
	ld	h, (hl)
	ld	l, #0
	ld	d, l
	add	hl, hl
	jr	nc, 09001$
	add	hl, de
09001$:
	add	hl, hl
	jr	nc, 09002$
	add	hl, de
09002$:
	add	hl, hl
	jr	nc, 09003$
	add	hl, de
09003$:
	add	hl, hl
	jr	nc, 09004$
	add	hl, de
09004$:
	add	hl, hl
	jr	nc, 09005$
	add	hl, de
09005$:
	add	hl, hl
	jr	nc, 09006$
	add	hl, de
09006$:
	add	hl, hl
	jr	nc, 09007$
	add	hl, de
09007$:
	add	hl, hl
	ret	nc
	add	hl, de
	ret
	__endasm;
}

static uint16_t rd16(const uint8_t *p)
{
	return p[0] | ((uint16_t)p[1] << 8);
}

/* a rate moved by n semitones (clamped) */
static uint16_t xpose(uint16_t r, int8_t n)
{
	int8_t oct = 0;
	uint32_t v;
	while (n < 0) {
		n += 12;
		oct--;
	}
	while (n >= 12) {
		n -= 12;
		oct++;
	}
	v = ((uint32_t)r * semi[n]) >> 15;
	for (; oct > 0; oct--)
		v <<= 1;
	for (; oct < 0; oct++)
		v >>= 1;
	if (v > 0xFFFF)
		v = 0xFFFF;
	if (!v)
		v = 1;
	return (uint16_t)v;
}

static void key_on(uint8_t c)
{
	struct voice *t = &tr[c];
	const uint8_t *in = t->instab + 10 * t->ins;
	/* The chip plays output samples between these writes (the ready bit: about one write per sample) and, at every
	 * sample, moves an address at or past the end back by the loop length (a signed compare; the bank is not in it).
	 * So the volume goes to 0 first (the old sample may still sound), and the start goes in only after the new loop
	 * length and end: a start at or past the old end would be wrapped back by the old loop length, and the voice
	 * would play the data below its sample (heard as static on stage 1's effects $07 and $08). */
	qs_w((c << 3) | 6, 0);
	t->lastvol = 0;
	qs_w((c << 3) | 4, rd16(in + 4));             /* loop length */
	qs_w((c << 3) | 5, rd16(in + 6));             /* end */
	qs_w(((c - 1) & 15) << 3, rd16(in));          /* bank (register of the channel before) */
	qs_w((c << 3) | 1, rd16(in + 2));             /* start */
	qs_w((c << 3) | 3, 0);                        /* phase */
	qs_w((c << 3) | 2, t->rate);
	t->outrate = t->rate;
	if (t->lfo_mode) {                            /* the LFO restarts ($1541) */
		t->lfo_st = 2;
		t->lfo_cnt = t->lfo_dly;
		t->lfo_dep = 0;
		t->lfo_ph = 0;
		t->lfo_out = 0;
	}
	t->env = (const uint8_t *)rd16(in + 8);
	t->envlen = t->env[0];
	t->envpos = 0;
	t->rel = 0;
	t->on = 1;
	busy[c] = 1;
	if (c >= 8)
		SH[0x1C]++;                           /* the effects' key-ons (status) */
}

static void key_off(uint8_t c)
{
	struct voice *t = &tr[c];
	if (t->on) {
		t->on = 0;
		t->rel = REL_FRAMES;
		busy[c] = 1;
	}
}

static void note(uint8_t c, uint16_t rate)
{
	struct voice *t = &tr[c];
	t->wait = t->dw;
	t->gate = t->dg;
	if (t->xp)
		rate = xpose(rate, t->xp);
	if (t->pnext) {
		t->pnext = 0;
		t->rate = t->xp ? xpose(t->pfrom, t->xp) : t->pfrom;
		t->rate_to = rate;
		t->rate_step = (int16_t)((int16_t)(rate - t->rate) / (int16_t)t->pframes);
		t->slide = t->pframes;
	} else {
		t->rate = rate;
		t->slide = 0;
	}
	if (t->slur && t->on) {
		qs_w((c << 3) | 2, t->rate);
		t->outrate = t->rate;
		t->rdirty = 1;                        /* the vibrato's offset back on */
		busy[c] = 1;
	} else {
		key_on(c);
	}
	t->slur = 0;
}

static void pan_w(uint8_t c)
{
	qs_w(0x80 + c, mono ? 0x120 : 0x110 + tr[c].pan);
}

static void esend_w(uint8_t c)
{
	struct voice *t = &tr[c];
	if (t->esend != t->esend_w) {
		qs_w(0xBA + c, (uint16_t)t->esend << 6);
		t->esend_w = t->esend;
	}
}

/* one 10 ms step of the driver's LFO ($1483): the delay, the depth rising to its top, the phase */
static void lfo_step(struct voice *t)
{
	uint8_t i, s, d;
	int16_t o;
	if (t->lfo_st == 2) {
		if (--t->lfo_cnt)
			return;
		t->lfo_st = 3;
		return;
	}
	if (t->lfo_st == 3) {
		uint16_t n = t->lfo_dep + t->lfo_ramp;
		if (n < t->lfo_dep || (uint8_t)(n >> 8) >= t->lfo_d) {
			n = (uint16_t)t->lfo_d << 8;
			t->lfo_st = 4;
		}
		t->lfo_dep = n;
	}
	t->lfo_ph += t->lfo_rate;
	i = t->lfo_ph >> 8;
	s = SINE[i & 0x7F];
	d = t->lfo_dep >> 8;
	o = (int16_t)(mul8(s, d) >> 8);
	if (i & 0x80)
		o = -o;
	t->lfo_out = (t->lfo_mode & 0x40) ? o << 1 : o;
}

/* the rate moved by o / 256 semitone (|o| < 256): rate * (1 + o ln 2 / 3072), from 8-bit products */
static uint16_t vib(struct voice *t, uint16_t r, int16_t o)
{
	uint16_t k, d;
	uint8_t a = o < 0 ? (uint8_t)-o : (uint8_t)o;
	if (r != t->vk_rate) {                        /* r * 0.0576: r * ln 2 / 3072 * 256 */
		t->vk = ((r >> 8) * 59 + (((r & 0xFF) * 59) >> 8)) >> 2;
		t->vk_rate = r;
	}
	k = t->vk;
	d = mul8((uint8_t)(k >> 8), a) + (mul8((uint8_t)k, a) >> 8);
	if (o < 0)
		return r > d ? r - d : 1;
	return (uint16_t)(r + d) < r ? 0xFFFF : r + d;
}

/* the volume moved by o attenuation steps (2^(-o/16) ~ 1 - 11 o / 256) */
static uint16_t trem(uint16_t v, int16_t o)
{
	uint8_t f = o < 0 ? (uint8_t)(-o * 11) : (uint8_t)(o * 11);
	uint16_t d = (v >> 8) * f + (((v & 0xFF) * f) >> 8);
	if (o > 0)
		return v > d ? v - d : 0;
	return v + d;
}

static void events(uint8_t c)
{
	struct voice *t = &tr[c];
	const uint8_t *p = t->pc;
	for (;;) {
		uint8_t b = *p++;
		if (b < 0xE0) {
			note(c, t->rates[b]);
			break;
		}
		switch (b) {
		case 0xE0: t->ins = *p++; break;
		case 0xE1: t->wait = *p++; t->pc = p; return;
		case 0xE2:
			t->pan = *p++;
			pan_w(c);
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
		case 0xE8:
			t->lfo_mode = p[0];
			t->lfo_dly = rd16(p + 1);
			t->lfo_ramp = rd16(p + 3);
			t->lfo_rate = rd16(p + 5);
			t->lfo_d = p[7];
			p += 8;
			t->lfo_st = 0;                /* from the next key-on ($11AE) */
			t->rdirty = 1;
			t->lfo_out = 0;
			break;
		case 0xE9:
			t->lfo_mode = 0;
			t->lfo_st = 0;
			t->lfo_out = 0;
			t->rdirty = 1;
			break;
		case 0xEA:
			t->esend = *p++;
			esend_w(c);
			break;
		case 0xEB:
			qs_w(0x93, rd16(p));
			qs_w(0xD9, rd16(p + 2) > ECHO_END ? ECHO_END : rd16(p + 2));
			p += 4;
			break;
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

static void seq_tick(struct slot *p)
{
	uint8_t c, any = 0;
	for (c = p->first; c < p->first + p->ntr; c++) {
		struct voice *t = &tr[c];
		if (!t->active)
			continue;
		any = 1;
		if (t->gate && --t->gate == 0)
			key_off(c);
		if (t->wait && --t->wait)
			continue;
		events(c);
	}
	if (!any)
		p->playing = 0;
}

/* a voice's pitch for the frame: the glide's step, the LFO's 10 ms step, the vibrato on the rate (kept out of
 * frame_update's loop, which most voices pass through idle) */
static void voice_pitch(struct voice *t, uint8_t c)
{
	uint16_t r;
	if (t->slide) {
		t->slide--;
		t->rate = t->slide ? (uint16_t)(t->rate + t->rate_step) : t->rate_to;
		t->rdirty = 1;
	}
	if (lfo_tick && t->lfo_st && (t->on || t->rel)) {
		lfo_step(t);
		t->rdirty = 1;
	}
	if (t->rdirty) {
		t->rdirty = 0;
		r = t->rate;
		if ((t->lfo_mode & 0x40) && t->lfo_out)
			r = vib(t, r, t->lfo_out);
		if (r != t->outrate) {
			qs_w((c << 3) | 2, r);
			t->outrate = r;
		}
	}
}

/* a sounding voice's volume for the frame: its volume (the master's share) times its envelope's step */
static uint16_t voice_vol(struct voice *t)
{
	uint16_t v;
	uint8_t vol = t->vol;
	if (master_v != 0xFF)
		vol = (uint8_t)(mul8(vol, master_v) >> 8);
	v = mul8(vol, t->env[1 + t->envpos]);
	if (t->envpos + 1 < t->envlen)
		t->envpos++;
	v >>= 2;
	if ((t->lfo_mode & 0x80) && t->lfo_out)
		v = trem(v, t->lfo_out);
	return v;
}

/* frame_voices' calls into C (no arguments: the voice in fv_t, its channel in fv_c) */
static struct voice *fv_t;
static uint8_t fv_c, fv_first, fv_n, fv_bank;

void qsg_pitch(void)
{
	voice_pitch(fv_t, fv_c);
}

/* a tremolo voice's volume (the rare case, in C) */
void qsg_vol(void)
{
	struct voice *t = fv_t;
	uint16_t v;
	if (t->on) {
		bank_sel(fv_bank);
		v = voice_vol(t);
	} else if (t->rel) {
		t->rel--;
		v = t->rel ? (t->lastvol >> 1) : 0;
	} else {
		v = 0;
	}
	if (v != t->lastvol) {
		qs_w((fv_c << 3) | 6, v);
		t->lastvol = v;
	}
	busy[fv_c] = t->on | t->rel | t->slide | t->rdirty | (v != 0);
}

/* The frame of channels fv_first .. + fv_n - 1 (one slot: its item's bank fv_bank), in assembly (SDCC's code for
 * this loop took most of the Z80's time): a voice not busy is passed over; else its pitch work (qsg_pitch: the
 * glide, the LFO's step, the vibrato) when it has any, then its volume: the volume (times the master's) times the
 * envelope's step / 4 while it sounds, half the last a frame in the release, 0 after; written (register 8c + 6) when
 * it changes; busy again while it sounds, releases, glides, has a rate to write or a volume above 0. A tremolo
 * voice's volume goes through qsg_vol (C). */
static void frame_voices(void) __naked
{
	__asm
	push	iy
	ld	a, (_fv_n)
	or	a, a
	jp	Z, 09199$
	ld	b, a
	ld	a, (_fv_first)
	ld	c, a
	ld	iy, #_tr
	or	a, a
	jr	Z, 09101$
	ld	de, #V_SIZE
09100$:
	add	iy, de
	dec	a
	jr	NZ, 09100$
09101$:
	ld	hl, #_busy
	ld	e, c
	ld	d, #0
	add	hl, de
	ld	a, (hl)
	or	a, a
	jp	Z, 09190$
	ld	a, V_SLIDE (iy)
	or	a, V_RDIRTY (iy)
	ld	d, a
	ld	a, (_lfo_tick)
	or	a, a
	jr	Z, 09102$
	ld	a, V_LFOST (iy)
	or	a, d
	ld	d, a
09102$:
	ld	a, d
	or	a, a
	jr	Z, 09103$
	ld	(_fv_t), iy
	ld	a, c
	ld	(_fv_c), a
	push	bc
	push	iy
	call	_qsg_pitch
	pop	iy
	pop	bc
09103$:
	bit	7, V_LFOMODE (iy)
	jr	Z, 09104$
	ld	(_fv_t), iy
	ld	a, c
	ld	(_fv_c), a
	push	bc
	push	iy
	call	_qsg_vol
	pop	iy
	pop	bc
	jp	09190$
09104$:
	ld	a, V_ON (iy)
	or	a, a
	jr	Z, 09110$
	ld	a, (_fv_bank)
	cp	a, #0xff
	jr	Z, 09105$
	ld	hl, #_cur_bank
	cp	a, (hl)
	jr	Z, 09105$
	ld	(hl), a
	or	a, #0x80
	ld	(#0xd003), a
09105$:
	ld	e, V_VOL (iy)
	ld	a, (_master_v)
	inc	a
	jr	Z, 09106$
	dec	a
	ld	h, a
	call	09180$
	ld	e, h
09106$:
	ld	l, V_ENV (iy)
	ld	h, V_ENV1 (iy)
	ld	a, V_ENVPOS (iy)
	inc	a
	ld	d, a
	add	a, l
	ld	l, a
	ld	a, #0
	adc	a, h
	ld	h, a
	ld	h, (hl)
	ld	a, d
	cp	a, V_ENVLEN (iy)
	jr	NC, 09107$
	ld	V_ENVPOS (iy), a
09107$:
	call	09180$
	srl	h
	rr	l
	srl	h
	rr	l
	jr	09120$
09110$:
	ld	a, V_REL (iy)
	or	a, a
	jr	Z, 09111$
	dec	a
	ld	V_REL (iy), a
	jr	Z, 09111$
	ld	l, V_LASTVOL (iy)
	ld	h, V_LASTVOL1 (iy)
	srl	h
	rr	l
	jr	09120$
09111$:
	ld	hl, #0
09120$:
	ld	a, l
	cp	a, V_LASTVOL (iy)
	jr	NZ, 09121$
	ld	a, h
	cp	a, V_LASTVOL1 (iy)
	jr	Z, 09123$
09121$:
	ld	V_LASTVOL (iy), l
	ld	V_LASTVOL1 (iy), h
09122$:
	ld	a, (#0xd007)
	rlca
	jr	NC, 09122$
	ld	a, h
	ld	(#0xd000), a
	ld	a, l
	ld	(#0xd001), a
	ld	a, c
	add	a, a
	add	a, a
	add	a, a
	or	a, #0x06
	ld	(#0xd002), a
09123$:
	ld	a, l
	or	a, h
	or	a, V_ON (iy)
	or	a, V_REL (iy)
	or	a, V_SLIDE (iy)
	or	a, V_RDIRTY (iy)
	ld	e, a
	ld	hl, #_busy
	ld	a, c
	add	a, l
	ld	l, a
	ld	a, #0
	adc	a, h
	ld	h, a
	ld	(hl), e
09190$:
	inc	c
	ld	de, #V_SIZE
	add	iy, de
	dec	b
	jp	NZ, 09101$
09199$:
	pop	iy
	ret
	; H * E -> HL (D cleared; B, C kept)
09180$:
	ld	l, #0
	ld	d, l
	add	hl, hl
	jr	NC, 09181$
	add	hl, de
09181$:
	add	hl, hl
	jr	NC, 09182$
	add	hl, de
09182$:
	add	hl, hl
	jr	NC, 09183$
	add	hl, de
09183$:
	add	hl, hl
	jr	NC, 09184$
	add	hl, de
09184$:
	add	hl, hl
	jr	NC, 09185$
	add	hl, de
09185$:
	add	hl, hl
	jr	NC, 09186$
	add	hl, de
09186$:
	add	hl, hl
	jr	NC, 09187$
	add	hl, de
09187$:
	add	hl, hl
	ret	NC
	add	hl, de
	ret
	__endasm;
}

static void frame_update(void)
{
	uint8_t s;
	for (s = 0; s < 3; s++) {
		fv_first = sl[s].first;
		fv_n = sl[s].count;
		fv_bank = sl[s].bank;
		frame_voices();
	}
}

static void stop_slot(struct slot *p)
{
	uint8_t c;
	for (c = p->first; c < p->first + p->count; c++) {
		tr[c].active = 0;
		tr[c].on = 0;
		tr[c].rel = 0;
		tr[c].slide = 0;
		tr[c].lfo_mode = 0;
		tr[c].lfo_st = 0;
		tr[c].lfo_out = 0;
		tr[c].rdirty = 0;
		qs_w((c << 3) | 6, 0);
		tr[c].lastvol = 0;
		tr[c].esend = 0;
		esend_w(c);
	}
	p->playing = 0;
}

/* item k (1-based sound number) of the current set: its address (0 = none) and bank */
static const uint8_t *item_of(uint8_t k, uint8_t *bank)
{
	const uint8_t *e;
	uint8_t n;
	if (!cur_set || k == 0 || k > cur_set[0])
		return 0;
	n = cur_set[k];
	if (n >= DIR[3])
		return 0;
	e = DIR + 4 + 3 * n;
	*bank = e[2];
	return (const uint8_t *)rd16(e);
}

/* item k of the current set on slot p; xp the command's slot transpose */
static void start_item(struct slot *p, uint8_t k, int8_t xp)
{
	uint8_t c, n, b = FIXED;
	const uint8_t *it = item_of(k, &b);
	stop_slot(p);
	if (!it)
		return;
	bank_sel(b);
	if (it[0] != 'Q' || it[1] != 'S')
		return;
	p->bank = b;
	if (it[3])                                    /* the item sets its own slot transpose */
		xp = 0;
	n = it[2];
	p->ntr = n < p->count ? n : p->count;
	p->tempo = rd16(it + 4);
	p->acc = 0;
	for (k = 0; k < p->ntr; k++) {
		struct voice *t = &tr[p->first + k];
		t->instab = (const uint8_t *)rd16(it + 6);
		t->rates = (const uint16_t *)rd16(it + 8);
		t->pc = (const uint8_t *)rd16(it + 10 + 2 * k);
		t->loop = (const uint8_t *)rd16(it + 10 + 2 * n + 2 * k);
		t->active = 1;
		t->wait = 0;
		t->gate = 0;
		t->dw = 24;
		t->dg = 23;
		t->vol = 200;
		t->ins = 0;
		t->slur = 0;
		t->pnext = 0;
		t->pan = 16;
		t->xp = xp;
		t->lfo_mode = 0;
		t->lfo_st = 0;
		t->lfo_out = 0;
		c = p->first + k;
		pan_w(c);
	}
	p->playing = 1;
	if (p == &sl[0]) {
		tick = 0;
		SH[0x1A] = b;
	}
}

static void stop_all(void)
{
	uint8_t s;
	for (s = 0; s < 3; s++)
		stop_slot(&sl[s]);
	master = master_to = 0;
	master_step = 0;
	master_v = 255;
	mono = 0;
	qs_w(0x93, 0);                  /* the echo's feedback off (the driver restarts: its echo is off) */
}

static void select_set(uint8_t n)
{
	const uint8_t *d = DIR;
	cur_set = 0;
	SH[0x17] = 0;
	if (d[0] != 'Q' || d[1] != 'G' || n == 0 || n > d[2])
		return;
	cur_set = (const uint8_t *)rd16(d + 4 + 3 * d[3] + 2 * (n - 1));
	if (cur_set)
		SH[0x17] = n;
}

/* the master's volume: 255 * 2^(-attenuation / 16) */
static void master_vol(void)
{
	uint8_t a = (uint8_t)(master >> 8);
	master_v = a >= 0x7F ? 0 : (uint8_t)((uint16_t)(255 >> (a >> 4)) * att16[a & 15] >> 8);
	if (!a)
		master_v = 255;
}

static void fade_to(int16_t to)
{
	master_to = to;
	master_step = (to - master) / FADE_FRAMES;
	if (!master_step) {
		master = to;
		master_vol();
	}
}

static void command(uint8_t cmd, uint8_t arg, uint8_t hi)
{
	SH[0x14] = cmd;
	SH[0x19] = arg;
	SH[0x18]++;
	switch (cmd) {
	case 0:
		stop_all();
		break;
	case 1:
	case 2:
		stop_all();
		select_set(arg);
		if (cmd == 1)
			start_item(&sl[0], 1, 0);
		break;
	case 3: start_item(&sl[0], arg & 0x1F, 0); break;
	case 4: stop_slot(&sl[0]); break;
	case 7: fade_to(0); break;
	case 8: fade_to(MSILENT); break;
	case 9: {
		uint8_t c;
		mono = !arg;
		for (c = 0; c < MAXTR; c++)
			pan_w(c);
		break;
	}
	case 0x0A: start_item(&sl[1], arg & 0x3F, (int8_t)hi); break;
	case 0x0B: start_item(&sl[2], arg & 0x3F, (int8_t)hi); break;
	default: break;
	}
}

void main(void)
{
	uint8_t last = 0, tail = 0, c, s;
	while (SH[0x1F] != 0x5A)        /* the 68000 has emptied the ring (game/cps2/main.c snd_init) */
		;
	QS_BANK = 0x80;                 /* DSP out of reset, bank 0, before the first register write */
	cur_bank = 0;
	SH[0x16] = 0x5A;                /* heartbeat: the Z80 got this far */
	sl[0].first = 0;  sl[0].count = 8;
	sl[1].first = 8;  sl[1].count = 4;
	sl[2].first = 12; sl[2].count = 4;
	for (s = 0; s < 3; s++)
		sl[s].bank = FIXED;
	stop_all();
	for (c = 0; c < 16; c++)
		qs_w(0x80 + c, 0x120);
	/* the echo's whole line ($554-$7FF) with no feedback and no sends: the DSP writes zeros through it in its first
	 * 683 samples (28 ms), so what the RAM held at power-on never plays (MAME's RAM starts at zero, a board's need
	 * not) */
	qs_w(0xD9, ECHO_END);
	SH[0x1A] = FIXED;
	SH[0x15] = 0xA5;
	__asm__("ei");
	for (;;) {
		uint16_t idle = 0;
		while (frames == last)
			idle++;
		SH[0x1D] = idle > 0x3FF ? 0xFF : (uint8_t)(idle >> 2);   /* the frame's idle time (status) */
		last++;
		SH[0x10] = last;
		lfo_acc += 2;
		lfo_tick = lfo_acc >= 5;
		if (lfo_tick)
			lfo_acc -= 5;
		while (tail != (SH[1] & 15)) {
			const uint8_t *e = SH + 0x20 + 4 * tail;
			command(e[0], e[1], e[2]);
			tail = (tail + 1) & 15;
		}
		for (s = 0; s < 3; s++) {
			struct slot *p = &sl[s];
			if (!p->playing)
				continue;
			bank_sel(p->bank);
			p->acc += p->tempo;
			while (p->acc >= 625) {
				p->acc -= 625;
				seq_tick(p);
				if (s == 0)
					tick++;
			}
		}
		if (master != master_to) {
			int16_t d = master_to - master;
			if (!master_step || (master_step > 0 && d <= master_step) || (master_step < 0 && d >= master_step))
				master = master_to;
			else
				master += master_step;
			master_vol();
		}
		frame_update();
		SH[0x11] = sl[0].playing;
		SH[0x12] = tick & 0xFF;
		SH[0x13] = tick >> 8;
		SH[0x1B] = master_v;
	}
}
