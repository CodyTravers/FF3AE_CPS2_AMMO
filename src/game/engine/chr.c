/* The character logic task (FF3 $C0:4E7E): one per character slot, players and enemies alike (+04 bits 0-1: a
 * player). Players act on the joypad bits in +24 (kept in an input history at [+D5]); enemies' AI writes the same
 * bits ($C0:51FC, step 7). Each frame the task turns input into a move: the animation in the character's move
 * table [+C3] (by direction, buttons, commands). Read from the 65816 code (captures/re/player.txt), matched slice
 * by slice against Mesen2 recordings (tools/harness/ff3_check.c). */
#include "chr.h"
#include "ai.h"
#include "join.h"
#include "obj.h"

static inline int cmp_minus(unsigned a, unsigned m) { return ((a - m) & 0x8000) != 0; }
static inline int cmp_minus8(unsigned a, unsigned m) { return ((a - m) & 0x80) != 0; }

/* the move table entry (+C3, 24-bit) byte i (a call of its own: the table is cart data, mt_ptr's, but in a few
 * frames; its long8 inline kept the registers table_move saved at each call, the speed pass 5) */
static unsigned __attribute__((noinline)) mt(unsigned o, unsigned i) { return long8((o24(o, 0xc3) + i) & 0xFFFFFF); }
/* the move table as one pointer when it is cart data and the entries read (below $100) stay in its bank, else 0
 * (then mt): the table is read up to a dozen times a frame per character, each a pointer decode through long8 */
static inline const uint8_t *mt_ptr(unsigned o)
{
	uint32_t a = o24(o, 0xc3);
	return (a >> 16) >= 0xc0 && (a & 0xffff) < 0xff00 ? cart_ptr(a) : 0;
}
#define MT(p, o, i) ((p) ? (unsigned)(p)[i] : mt(o, i))
/* the input history ([+D5], work RAM): word i (0 = now; +$40: the buttons newly pressed) */
static inline unsigned hist_at(unsigned o) { return o16(o, 0xd5); }

/* $C0:661B: the input history: 32 words of joypad bits and 32 of new presses, shifted by one; the newest from
 * +24 */
static void input_history(unsigned o)
{
	if (o8(o, 0xd7) != 0x7e) not_ported(0xc0661b);
	unsigned base = hist_at(o);                       /* even ($7E:6000 / $6080) */
#if NATIVE_WORDS
	/* the 68000: the same shift by long moves (words 1-30 to 2-31 in pairs, from the top: each pair is read
	 * before it is written over), then word 0 to 1 */
	typedef uint16_t __attribute__((may_alias)) u16a;
	for (int k = 0; k < 2; k++) {
		u16a *w = (u16a *)&ram[base + k * 0x40];
#if defined(__mc68000__) && !defined(HIST_C)
		/* words 0-30 up one place: word 30 into 31, then words 0-29 (60 bytes) into 1-30 by two block moves,
		 * the top half first (each block read whole before it is written) */
#ifdef HIST_CHECK
		uint16_t ref[32];                              /* (a test build: the C shift on a copy, compared) */
		for (int j = 0; j < 32; j++) ref[j] = w[j];
		for (int j = 30; j >= 0; j--) ref[j + 1] = ref[j];
#endif
		w[31] = w[30];
		__asm__ volatile(
			"movem.l 32(%0),%%d0-%%d6\n"
			"	movem.l %%d0-%%d6,34(%0)\n"
			"	movem.l (%0),%%d0-%%d7\n"
			"	movem.l %%d0-%%d7,2(%0)\n"
			: : "a"(w) : "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "memory");
#ifdef HIST_CHECK
		for (int j = 1; j < 32; j++) if (w[j] != ref[j]) { (*(volatile uint16_t *)0xFFF818)++; break; }
#endif
#else
		typedef uint32_t __attribute__((may_alias)) u32a;
		for (int j = 29; j >= 1; j -= 2) *(u32a *)&w[j + 1] = *(const u32a *)&w[j];
		w[1] = w[0];
#endif
	}
#else
	for (unsigned x = base + 0x3c;; x -= 2) {
		w16e(x + 2, r16e(x));
		w16e(x + 0x42, r16e(x + 0x40));
		if (x == base) break;
	}
#endif
	unsigned pad = o16(o, 0x24);
	w16e(base, pad);
	w16e(base + 0x40, (pad ^ r16e(base + 2)) & pad);
}

#if NATIVE_WORDS && defined(__mc68000__) && !defined(MATCH_C)
/* the 68000: the history words by a DBEQ loop (each word read, masked and compared: 26 cycles), the next step's
 * mask and value read after a hit (the first step's too, in here: the speed pass 5); the same result as match_c (m is
 * only tested where it changes; MATCH_TEST builds compare the two on random histories at the boot). Only words 0-14
 * are read (the speed pass 5): match_c's 16th word can end a pattern only where the end is not seen, so the pattern
 * is seen exactly when its last step meets one of the first 15 */
static inline int match_hist(const uint16_t *hw, const uint8_t *p)
{
	unsigned r, m, v, cnt = 14;
	__asm__ volatile __inline__(
		"	move.b 1(%[p]),%[m]\n"
		"	lsl.w #8,%[m]\n"
		"	move.b (%[p]),%[m]\n"
		"	move.b 3(%[p]),%[v]\n"
		"	lsl.w #8,%[v]\n"
		"	move.b 2(%[p]),%[v]\n"
		"	tst.w %[m]\n"
		"	beq.s 3f\n"
		"2:	move.w (%[hw])+,%[r]\n"
		"	and.w %[m],%[r]\n"
		"	cmp.w %[v],%[r]\n"
		"	dbeq %[n],2b\n"
		"	bne.s 4f\n"                          /* (15 words, no hit) */
		"	addq.l #4,%[p]\n"
		"	move.b 1(%[p]),%[m]\n"
		"	lsl.w #8,%[m]\n"
		"	move.b (%[p]),%[m]\n"
		"	move.b 3(%[p]),%[v]\n"
		"	lsl.w #8,%[v]\n"
		"	move.b 2(%[p]),%[v]\n"
		"	tst.w %[m]\n"
		"	dbeq %[n],2b\n"                     /* (the next word, unless the pattern ended) */
		"	bne.s 4f\n"                          /* (a hit on the 15th word, the pattern not ended) */
		"3:	moveq #1,%[r]\n"
		"	bra.s 5f\n"
		"4:	moveq #0,%[r]\n"
		"5:\n"
		: [r] "=&d"(r), [hw] "+a"(hw), [p] "+a"(p), [m] "=&d"(m), [v] "=&d"(v), [n] "+d"(cnt)
		: : "cc", "memory");
	return (int)r;
}
/* a command table's entry (3 bytes at q: the pattern's 24-bit cart address) to the pattern, as cart_ptr (the speed
 * pass 5: the C's 32-bit shifts of the decode cost ~150 cycles a call; MATCH_TEST builds check it on random entries) */
static inline const uint8_t *cm_pat(const uint8_t *q)
{
	const uint8_t *p;
	unsigned t;
	__asm__ __inline__(
		"	moveq #0x3f,%[t]\n"
		"	and.b 2(%[q]),%[t]\n"
		"	add.w %[t],%[t]\n"
		"	add.w %[t],%[t]\n"
		"	move.l (%[bb],%[t].w),%[p]\n"
		"	moveq #0,%[t]\n"
		"	move.b 1(%[q]),%[t]\n"
		"	lsl.w #8,%[t]\n"
		"	move.b (%[q]),%[t]\n"
		"	add.l %[t],%[p]\n"
		: [p] "=&a"(p), [t] "=&d"(t)
		: [q] "a"(q), [bb] "a"(bank_base), "m"(*(const struct { uint8_t b[3]; } *)q) : "cc");   /* (the entry's bytes: an input) */
	return p;
}
#define MATCH_ASM 1
#endif
/* the pattern at p (mask, value word pairs, little-endian; mask 0 ends) against the 16 history words at h */
static inline int match_c(unsigned h, const uint8_t *p)
{
	unsigned m = p16(p), v = p16(p + 2);              /* the pattern's step: mask, value */
	for (unsigned y = 0; y < 0x20; y += 2) {
		if (!m) return 1;
		if ((r16e(h + y) & m) == v) { p += 4; m = p16(p); v = p16(p + 2); }
	}
	return 0;   /* a pattern finished on the 16th word is not seen: the end is only tested at the loop's top */
}

/* $C0:6878: does the input history match command pattern n of the character ([+D8] + n: a pointer to (mask,
 * value) word pairs, 0 ends)? Each pair must match one history word, in order, newest first, within 15 words. */
static int command_match(unsigned o, unsigned n)
{
	uint32_t t = (o24(o, 0xd8) + n) & 0xFFFFFF;
	uint32_t pa;
	if ((t >> 16) >= 0xc0) {                          /* (the table is cart data: read through one pointer) */
		const uint8_t *q = cart_ptr(t);
		pa = q[0] | q[1] << 8 | (uint32_t)q[2] << 16;
	} else
		pa = long16(t) | (uint32_t)long8(t + 2) << 16;
	const uint8_t *p = cart_ptr(pa);                  /* the patterns are cart data */
#ifdef MATCH_ASM
	return match_hist((const uint16_t *)&ram[hist_at(o)], p);
#else
	return match_c(hist_at(o), p);
#endif
}
#if defined(MATCH_TEST) && defined(MATCH_ASM)
/* a test build: random histories (a few values, so steps hit often) and patterns of 0-5 steps at a scratch page of
 * the work RAM ($7000), the asm against the C; the trials at $FFF8F4, the misses at $FFF8F6 (main.c puts them in the meter's np fields) */
void match_test(void)
{
	static uint8_t pat[24];
	uint32_t x = 12345;
	for (unsigned k = 0; k < 4000; k++) {
		for (unsigned y = 0; y < 0x20; y += 2) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; w16e(0x7000 + y, (x >> 16) & 0x0703); }
		x ^= x << 13; x ^= x >> 17; x ^= x << 5;
		unsigned steps = (x >> 16) & 7;
		if (steps > 5) steps = 5;                     /* (the sixth: the end) */
		for (unsigned s = 0; s < 6; s++) {
			x ^= x << 13; x ^= x >> 17; x ^= x << 5;
			unsigned m = s < steps ? (((x >> 16) & 0x0703) | 1) : 0, v = (x >> 8) & m;
			pat[s * 4] = (uint8_t)m; pat[s * 4 + 1] = (uint8_t)(m >> 8);
			pat[s * 4 + 2] = (uint8_t)v; pat[s * 4 + 3] = (uint8_t)(v >> 8);
		}
		if (match_hist((const uint16_t *)&ram[0x7000], pat) != match_c(0x7000, pat))
			(*(volatile uint16_t *)0xFFF8F6)++;
		(*(volatile uint16_t *)0xFFF8F4)++;           /* (the trials run) */
		/* (and a table entry: cm_pat against cart_ptr, every bank and offset alike) */
		x ^= x << 13; x ^= x >> 17; x ^= x << 5;
		uint32_t pa = 0xc00000u | (x & 0x3fffff);
		pat[0] = (uint8_t)pa; pat[1] = (uint8_t)(pa >> 8); pat[2] = (uint8_t)(pa >> 16);
		if (cm_pat(pat) != cart_ptr(pa)) (*(volatile uint16_t *)0xFFF8F6)++;
		(*(volatile uint16_t *)0xFFF8F4)++;
		/* (mem.h's 68000: cart_ptr against its C, any 32-bit address; p16 against the bytes) */
		x ^= x << 13; x ^= x >> 17; x ^= x << 5;
		uint32_t a32 = x;
		if (cart_ptr(a32) != bank_base[a32 >> 16 & 0x3F] + (uint16_t)a32) (*(volatile uint16_t *)0xFFF8F6)++;
		(*(volatile uint16_t *)0xFFF8F4)++;
		const uint8_t *q = (const uint8_t *)&ram[0x7000 + (x >> 8 & 0x1f)];
		if (p16(q) != ((unsigned)q[0] | (unsigned)q[1] << 8)) (*(volatile uint16_t *)0xFFF8F6)++;
		(*(volatile uint16_t *)0xFFF8F4)++;
	}
	for (unsigned y = 0; y < 0x20; y += 2) w16e(0x7000 + y, 0);
}
#endif

/* $C0:68B2: start the move in the move table at y (animation byte, then a condition: low nibble 0 always,
 * 1-3 the +05 bits 1-3, 4 +09 bit 1, 5 once (+00 bit 5); high nibble the animation command +12) */
static void table_move(unsigned o, unsigned y)
{
	const uint8_t *m = mt_ptr(o);
	unsigned b = MT(m, o, y);
	if (b == 0xff) return;
	w8(0x0000, b);
	w8(0x0002, MT(m, o, y + 1));
	int ok;
	switch (b & 0x0f) {
	case 0: ok = 1; break;
	case 1: ok = (o8(o, O_HEIGHT) & 0x02) != 0; break;
	case 2: ok = (o8(o, O_HEIGHT) & 0x04) != 0; break;
	case 3: ok = (o8(o, O_HEIGHT) & 0x08) != 0; break;
	case 4: ok = (o8(o, 0x09) & 0x02) != 0; break;
	case 5:
		ok = !(o8(o, O_FLAGS) & 0x20);
		if (ok) set8(o + O_FLAGS, 0x20);
		break;
	default: ok = 0;
	}
	if (!ok) return;
	so8(o, O_ANIM_CMD, (r8(0x0000) & 0xf0) >> 4);
	so8(o, O_ANIM_REQ, r8(0x0002));
}

/* $C0:6920: can o grab x? (x free, standing, not held or immune; within $0002 / 2 above to $0002 / 2 below in
 * depth, in front of o up to $0000 and no more than $100 behind its point) */
int grab_reach(unsigned o, unsigned x)
{
	/* (a pure test: the checks in the order that rejects soonest, the distances first: same result as the
	 * 65816's order) */
	if (!(r8(x) & 0x01)) return 0;
	unsigned t = ((r16e(0x0002) >> 1) + r16e(o + O_Y) - r16e(x + O_Y)) & 0xFFFF;
	if ((t & 0x8000) || !cmp_minus(t, r16e(0x0002))) return 0;
	unsigned d = (o8(o, O_FLAGS) & 0x80) ? r16e(o + O_X) - r16e(x + O_X) : r16e(x + O_X) - r16e(o + O_X);
	d &= 0xFFFF;
	if (!cmp_minus(d, r16e(0x0000))) return 0;
	if (((d + 0x100) & 0x8000)) return 0;
	if (r8(x + 0x20) | r8(x + 0x21)) return 0;
	if ((r8(x + 0x07) & 0x01) || r8(x + O_HELD) || (r8(x + 0x06) & 0x40) ||
	    (r8(x + 0x08) & 0x10) || r8(x + 0x1d) || r16e(x + 0x38))
		return 0;
	return 1;
}

/* $C0:6663: walking into an enemy grabs it (move $46 from the front, $48 from behind): both hold states set */
static void grab_check(unsigned o)
{
	if ((o8(o, O_FLAGS) & 0x08) || o8(o, O_HELD) || o8(o, 0x38)) return;
	w16(0x0000, o16(o, 0xb4));
	w16(0x0002, 0x0120);
	for (unsigned x = 0x0700; x <= 0x0a00; x += 0x100) {
		if (!grab_reach(o, x)) continue;
		unsigned y = ((r8(x) ^ o8(o, O_FLAGS)) & 0x80) ? 0x46 : 0x48;
		unsigned b = mt(o, y);
		if (b == 0xff) return;
		so8(o, O_ANIM_REQ, b);
		so8(o, O_ANIM_CMD, 0);
		so8(o, O_HELD, 1);
		so8(o, 0x80, 0xf0);
		so16(o, O_HOLDER, x);
		w8(x + O_HELD, 2);
		w8(x + 0x07, r8(x + 0x07) | 0x10);
		w16(x + O_HOLDER, o);
		return;
	}
}

/* $C0:66DF: the commands: the desperation move ($38: the button +2E, or +28 and +2A together within three frames;
 * costs health, not below $1F76), the direction + attack moves ($42 / $44, patterns by facing), then with attack
 * pressed (+28): $3A, $3C, the super ($3E, only with the meter full, +16 = $28) and $40 */
static void command_check(unsigned o)
{
	const uint8_t *mp = mt_ptr(o);                    /* (+C3 does not change in here) */
#ifdef MATCH_ASM
	/* (the speed pass 5) the command table [+D8] and the history decoded once here, not at each pattern (+D8 and the
	 * history do not change in here): a table in the cart with its entries in one bank, else command_match */
	uint32_t t0 = o24(o, 0xd8);
	const uint8_t *tab = (t0 >> 16) >= 0xc0 && (t0 & 0xffff) <= 0xffdc ? cart_ptr(t0) : 0;
	const uint16_t *hw = (const uint16_t *)&ram[hist_at(o)];
#define command_match(o, n) (tab ? match_hist(hw, cm_pat(tab + (n))) : command_match(o, n))
#endif
	if (MT(mp, o, 0x38) != 0xff) {
		unsigned t = (o16(o, 0x58) << 1) & 0xFFFF;
		if (!(t == r16(0x1f76) || cmp_minus(t, r16(0x1f76))) && !(o16(o, 0x0a) & 0x0030)) {
			unsigned h = hist_at(o);
			if (r16(h + 0x40) & o16(o, 0x2e)) { table_move(o, 0x38); return; }
			unsigned m = o16(o, 0x2a) | o16(o, 0x28);
			w16(0x0000, m);
			if (((r16(h + 0x40) | r16(h + 0x42) | r16(h + 0x44)) & m) == m) { table_move(o, 0x38); return; }
		}
	}
	int left = (o8(o, O_FLAGS) & 0x80) != 0;
	if (!left) {
		if (MT(mp, o, 0x42) != 0xff && command_match(o, 0x1b)) { table_move(o, 0x42); return; }
		if (MT(mp, o, 0x44) != 0xff) {
			if (command_match(o, 0x21)) { table_move(o, 0x44); return; }
			goto attack;
		}
	}
	if (MT(mp, o, 0x42) != 0xff && command_match(o, 0x18)) { table_move(o, 0x42); return; }
	if (MT(mp, o, 0x44) != 0xff && command_match(o, 0x1e)) { table_move(o, 0x44); return; }
attack:
	if (!(r16(hist_at(o) + 0x40) & o16(o, 0x28))) return;
	{
		static const uint8_t pat[2][4] = { { 0x03, 0x09, 0x0f, 0x15 }, { 0x00, 0x06, 0x0c, 0x12 } };
		const uint8_t *p = pat[left];
		if (MT(mp, o, 0x3a) != 0xff && command_match(o, p[0])) { table_move(o, 0x3a); return; }
		if (MT(mp, o, 0x3c) != 0xff && command_match(o, p[1])) { table_move(o, 0x3c); return; }
		if ((r8(0x1f0b) & 0x02) || !cmp_minus(o16(o, 0x16), 0x0028))
			if (MT(mp, o, 0x3e) != 0xff && command_match(o, p[2])) { table_move(o, 0x3e); return; }
		if (MT(mp, o, 0x40) != 0xff && command_match(o, p[3])) { table_move(o, 0x40); return; }
	}
#undef command_match
}

/* $C0:50EF: an item to pick up at the character's feet (the item slots listed at $C0:5150): its number + 1, or 0 */
static unsigned pickup_check(unsigned o)
{
	if (o16(o, 0x38)) return 0;
	for (unsigned x = 0;; x += 2) {
		unsigned y = cart16(0xc05150 + x);
		if (y & 0x8000) return 0;
		if (!r8(y) || (r8(y + 2) & 0x82)) continue;
		if (r16(y + 0x0a)) continue;
		unsigned t = (o16(o, O_Y) - 0x0080) & 0xFFFF;
		if (!cmp_minus(t, r16(y + 8))) continue;
		t = (t + 0x0140) & 0xFFFF;
		if (cmp_minus(t, r16(y + 8))) continue;
		unsigned u = (o16(o, O_X) + 0x00c0) & 0xFFFF;
		if (cmp_minus(u, r16(y + 6))) continue;
		u = (u - 0x0180) & 0xFFFF;
		if (cmp_minus(u, r16(y + 6))) return ((x >> 1) + 1) & 0xff;
	}
}

/* $C0:4E7E: one slice of a character's logic task */
uint32_t chr_task(uint32_t resume)
{
	(void)resume;                            /* every yield returns to the loop top */
	unsigned o = task_obj();
	if (!(o8(o, O_FLAGS) & 0x01)) {
		if (o8(o, 0x04) & 0x03) return join_task(0xc06993);   /* an absent player: PRESS START (join.c) */
		return 0xc04e9f;
	}
	so8(o, 0x0f, o8(o, 0x0f) + 1);
	if (o8(o, O_ANIM_REQ) != 0xff) return 0xc04eae;
	if (o8(o, O_STATE07) & 0x20) {           /* health refilling */
		if (!cmp_minus8(o8(o, 0x58), 0x47)) clr8(o + O_STATE07, 0x20);
		else so8(o, 0x58, o8(o, 0x58) + 1);
	}
	if (o16(o, 0x20)) so16(o, 0x20, o16(o, 0x20) - 1);
	if (o8(o, 0xb1)) so8(o, 0xb1, o8(o, 0xb1) - 1);
	if (o8(o, O_ROOT_LEAVE)) so8(o, O_ROOT_LEAVE, o8(o, O_ROOT_LEAVE) - 1);
	if (o8(o, O_HELD) & 0x02) return 0xc04ee8;
	if (r8(0x041f) & o8(o, 0x04)) return 0xc04ef6;
	unsigned x;
	if (r8(0x0424) | r8(0x0426)) {           /* the stage holds the characters */
		so8(o, 0x24, 0);
		so8(o, 0x25, 0);
		goto moves;
	}
	{
		unsigned a = r8(0x0472);
		if (a & o8(o, 0x04)) {               /* thrown in ($0472-$0475) */
			int skip = ((a & 0x80) && (o8(o, 0x0a) & 0x30)) || o16(o, 0x20) || (o8(o, O_STATE07) & 0x11) ||
			           (o8(o, O_HELD) & 0x03) || (o8(o, 0xb2) & 0x20);
			if (!skip) {
				w8(0x0472, r8(0x0472) & ~o8(o, 0x04));
				so8(o, O_ANIM_REQ, 0x25);
				so8(o, O_ANIM_CMD, 0);
				so8(o, 0x67, r8(0x0473));
				so16(o, 0x62, r16(0x0474));
				so8(o, 0x4b, 0);
				return 0xc04f4a;
			}
		}
	}
	{
		unsigned a = (o8(o, 0x11) - 1) & 0xff;
		if (!(a & 0x80)) { so8(o, 0x11, a); return 0xc04f58; }
	}
	if (o8(o, 0x50)) so8(o, 0x50, o8(o, 0x50) - 1);
	if (o8(o, O_FLAGS) & 0x08) scripted_step(o);              /* a stage script moves it (ai.c) */
	else if (o8(o, O_FLAGS) & 0x04) ai_step(o);              /* the enemies' AI writes the pad (ai.c) */
moves:
	if (!(o8(o, 0xc0) | o8(o, 0xc1) | o8(o, 0xc2))) return 0xc04f82;
	{
		unsigned a = o8(o, O_ANIM);
		w16(0x0000, a);
		uint32_t p = (o24(o, 0xc0) + a * 3) & 0xFFFFFF;
		if ((p >> 16) >= 0xc0 && (p & 0xffff) <= 0xfffd) {   /* (cart data within one bank: one decode) */
			const uint8_t *q = cart_ptr(p);
			so8(o, 0xc3, q[0]);
			so8(o, 0xc4, q[1]);
			so8(o, 0xc5, q[2]);
		} else {
			so8(o, 0xc3, long8(p));
			so8(o, 0xc4, long8(p + 1));
			so8(o, 0xc5, long8(p + 2));
		}
	}
	if (!(o8(o, 0x04) & 0x03)) {             /* an enemy: by its pad's direction */
		if (o8(o, O_ANIM_REQ) != 0xff) return 0xc04fb5;
		if ((o8(o, 0x25) & 0xc0) == 0xc0) x = 0x12;
		else {
			unsigned d = o8(o, 0x25) & 0x0f;
			if (o8(o, O_FLAGS) & 0x80) d |= 0x10;
			x = cart8(0xc050cf + d);
		}
		goto move;
	}
	input_history(o);
	if (o8(o, O_ANIM_REQ) != 0xff) { x = 0; goto move; }
	grab_check(o);
	if (o8(o, O_ANIM_REQ) != 0xff) return 0xc04ffa;
	command_check(o);
	if (o8(o, O_ANIM_REQ) != 0xff) return 0xc0500a;
	{
		unsigned h = hist_at(o);
		unsigned pressed = r16(h + 0x40);
		if (pressed & o16(o, 0x28)) {        /* attack */
			x = 0x24;
			if ((o8(o, 0x04) & 0x03) && mt(o, 0x4a) != 0xff) {
				unsigned it = pickup_check(o);
				so8(o, 0x13, it);
				if (it) {
					so8(o, O_ANIM_REQ, mt(o, 0x4a));
					so8(o, O_ANIM_CMD, 0);
					return 0xc0505d;
				}
			}
			if (o8(o, 0x50) && (o8(o, 0x4d) | o8(o, 0x4e) | o8(o, 0x4f))) {   /* a counter move */
				x = 0;
				so8(o, 0xc3, o8(o, 0x4d));
				so8(o, 0xc4, o8(o, 0x4e));
				so8(o, 0xc5, o8(o, 0x4f));
				if (o8(o, 0x09) & 0x80) {
					clr8(o + 0x09, 0x80);
					unsigned b = r8(h);
					if (b & 0x02) set8(o + O_FLAGS, 0x80);
					else if (b & 0x01) clr8(o + O_FLAGS, 0x80);
				}
			}
		} else if (pressed & o16(o, 0x2a)) {   /* jump */
			x = 0x36;
			goto move;
		} else {
			x = (r16(h) & o16(o, 0x2c)) ? 0x12 : 0;
		}
		/* $509C: the direction held picks the entry (by facing) */
		w16(0x0000, x);
		unsigned d = (r16(h) & 0x0f00) >> 8;
		if (o8(o, O_FLAGS) & 0x80) d += 0x10;
		x = (cart8(0xc050cf + d) + r16(0x0000)) & 0xFFFF;
	}
move:
	table_move(o, x);
	return 0xc050cc;
}
