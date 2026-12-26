/* FF3's work RAM as the engine sees it ($7E:0000 up), and the cart's data. Everything in game/engine reads and
 * writes through these, so the host harness (tools/harness/ff3_check.c) can load a recorded state, run a port and
 * compare every byte with Mesen2.
 *
 * Layout: the cart's byte addresses, each byte stored at address ^ 1 (RAM_XOR = 1, the default): a 16-bit value at
 * an even address (the 65816 code's little-endian word) is then one big-endian word in memory, a single move.w on
 * the 68000 (the M1 cost bench: the plain layout cost ~160 per mille an object). The host harness swaps on load
 * and store, so its byte-for-byte comparison covers these accessors too. RAM_XOR=0 gives the plain layout.
 * Object slots are $100-aligned: o8 / o16 index from the slot with a constant field offset. */
#ifndef FF3_MEM_H
#define FF3_MEM_H
#include <stdint.h>

#ifndef RAM_SIZE
#define RAM_SIZE 0x20000u   /* the host harness: banks $7E and $7F ($7F at $10000); the 68000 builds use less */
#endif
#ifndef RAM_XOR
#define RAM_XOR 1u
#endif
#define RAM_MASK (RAM_SIZE - 1)
extern uint8_t ram[RAM_SIZE] __attribute__((aligned(2)));   /* native words need even addresses */

#if defined(__m68k__)
#define RAM_AT(a) (a)                    /* the 68000 build: no bounds mask */
#define NATIVE_WORDS RAM_XOR             /* an even-address word is a native big-endian word */
#else
#define RAM_AT(a) ((a) & RAM_MASK)
#define NATIVE_WORDS 0
#endif

/* two bytes (low, high) as a word: the 68000 (the speed pass 5) moves the high byte through the stack (a byte pushed
 * on A7 is a word's high byte) and reads it back as a word, ~36 cycles against the C's shift of 8 (~48-60) */
#if defined(__mc68000__) && !defined(PAIR_C)
static inline __attribute__((always_inline)) unsigned pair16(const uint8_t *lo, const uint8_t *hi)
{
	unsigned v;
	__asm__ __inline__("moveq #0,%0\n\tmove.b %2,-(%%sp)\n\tmove.w (%%sp)+,%0\n\tmove.b %1,%0" : "=&d"(v) : "m"(*lo), "m"(*hi));
	return v;
}
#define PAIR16(lo, hi) pair16(&(lo), &(hi))
#else
#define PAIR16(lo, hi) ((unsigned)(lo) | (unsigned)(hi) << 8)
#endif
static inline unsigned r8(unsigned a) { return ram[RAM_AT(a) ^ RAM_XOR]; }
static inline void w8(unsigned a, unsigned v) { ram[RAM_AT(a) ^ RAM_XOR] = (uint8_t)v; }
static inline unsigned r16(unsigned a)
{
#if NATIVE_WORDS
	if (!(a & 1)) return *(const uint16_t *)&ram[a];
#endif
	return r8(a) | r8(a + 1) << 8;
}
static inline void w16(unsigned a, unsigned v)
{
#if NATIVE_WORDS
	if (!(a & 1)) { *(uint16_t *)&ram[a] = (uint16_t)v; return; }
#endif
	w8(a, v);
	w8(a + 1, v >> 8);
}
/* a word at an address known to be even (no run-time check on the 68000) */
static inline unsigned r16e(unsigned a)
{
#if NATIVE_WORDS
	return *(const uint16_t *)&ram[a];
#else
	return r16(a);
#endif
}
static inline void w16e(unsigned a, unsigned v)
{
#if NATIVE_WORDS
	*(uint16_t *)&ram[a] = (uint16_t)v;
#else
	w16(a, v);
#endif
}
static inline uint32_t r24(unsigned a) { return r16(a) | (uint32_t)r8(a + 2) << 16; }
static inline void w24(unsigned a, uint32_t v) { w16(a, v); w8(a + 2, v >> 16); }
static inline void set8(unsigned a, unsigned bits) { w8(a, r8(a) | bits); }   /* TSB */
static inline void clr8(unsigned a, unsigned bits) { w8(a, r8(a) & ~bits); }  /* TRB */

/* a slot's field (o $100-aligned, f a constant): the slot's base plus a constant offset */
static inline uint8_t *slot_at(unsigned o) { return &ram[RAM_AT(o)]; }
static inline unsigned f8(unsigned o, unsigned f) { return slot_at(o)[f ^ RAM_XOR]; }
static inline void sf8(unsigned o, unsigned f, unsigned v) { slot_at(o)[f ^ RAM_XOR] = (uint8_t)v; }
static inline unsigned f16(unsigned o, unsigned f)
{
#if NATIVE_WORDS
	if (!(f & 1)) return *(const uint16_t *)(slot_at(o) + f);
#endif
	return f8(o, f) | f8(o, f + 1) << 8;
}
static inline void sf16(unsigned o, unsigned f, unsigned v)
{
#if NATIVE_WORDS
	if (!(f & 1)) { *(uint16_t *)(slot_at(o) + f) = (uint16_t)v; return; }
#endif
	sf8(o, f, v);
	sf8(o, f + 1, v >> 8);
}

/* cart data, by 24-bit CPU address (HiROM, tools/rom/hirom.py). Host: the cart file; 68000: the packed copy, whole
 * banks. cart_ptr gives a pointer for a stream inside one bank (the hot loops walk lists through it). */
#if defined(__m68k__)
extern const uint8_t *const bank_base[0x40];           /* the platform's: where each bank of the cart lives */
static inline __attribute__((always_inline)) const uint8_t *cart_ptr(uint32_t addr)
{
#if defined(__mc68000__) && !defined(CART_PTR_C)
	/* (the speed pass 5: the C's bank index (addr >> 16 & $3F) * 4 came out as a 14-bit shift, and the offset as a
	 * 32-bit AND, ~100 cycles a pointer; by SWAP, ~54. An address known at the build stays C, folded there) */
	if (!__builtin_constant_p(addr)) {
		const uint8_t *p;
		uint32_t t = addr;
		__asm__ __inline__("swap %[t]\n\tand.w #0x3f,%[t]\n\tadd.w %[t],%[t]\n\tadd.w %[t],%[t]\n\t"
			"move.l (%[bb],%[t].w),%[p]\n\tclr.w %[t]\n\tswap %[t]\n\tadd.l %[t],%[p]"
			: [p] "=&a"(p), [t] "+d"(t) : [bb] "a"(bank_base) : "cc");
		return p;
	}
#endif
	return bank_base[addr >> 16 & 0x3F] + (uint16_t)addr;
}
static inline __attribute__((always_inline)) uint8_t cart8(uint32_t addr) { return *cart_ptr(addr); }
#else
uint8_t cart8(uint32_t addr);
const uint8_t *cart_ptr(uint32_t addr);
#endif
static inline __attribute__((always_inline)) unsigned p16(const uint8_t *p) { return PAIR16(p[0], p[1]); }
static inline __attribute__((always_inline)) unsigned cart16(uint32_t a)
{
#if defined(__mc68000__) && !defined(CART16_C)
	/* (the speed pass 6: both bytes in one bank, one decode: cart_ptr's ~54 cycles once, not twice) */
	if (!__builtin_constant_p(a) && (uint16_t)a != 0xffff) return p16(cart_ptr(a));
#endif
	return cart8(a) | (unsigned)cart8(a + 1) << 8;
}
/* len bytes at the 65816 address a when they are cart data in one bank: a pointer to them (one decode for several
 * reads), else 0 (then long8 / long16, which give the same bytes) */
static inline __attribute__((always_inline)) const uint8_t *cart_run(uint32_t a, unsigned len)
{
	return (a >> 16 & 0xFF) >= 0xC0 && (a & 0xFFFF) <= 0x10000u - len ? cart_ptr(a) : 0;
}
static inline __attribute__((always_inline)) uint32_t cart24(uint32_t a) { return cart16(a) | (uint32_t)cart8(a + 2) << 16; }

/* a byte through a 65816 long pointer: work RAM (banks $7E, or the low 8 KB mirror) or the cart */
static inline __attribute__((always_inline)) unsigned long8(uint32_t a)
{
	unsigned bank = a >> 16 & 0xFF, off = a & 0xFFFF;
	if (bank >= 0xC0) return cart8(a);                 /* the common case: cart data */
	if (bank == 0x7E || ((bank & 0x40) == 0 && off < 0x2000)) return r8(off);
	if (bank == 0x7F) return RAM_SIZE > 0x10000u ? r8(0x10000u | off) : 0;   /* video data only (host check) */
	return cart8(a);
}
static inline __attribute__((always_inline)) unsigned long16(uint32_t a)
{
	unsigned bank = a >> 16 & 0xFF, off = a & 0xFFFF;
	if (off != 0xFFFF) {                               /* (a word across a bank's end: byte by byte) */
		if (bank >= 0xC0) return p16(cart_ptr(a));
		if (bank == 0x7E && !(off & 1)) return r16e(off);
	}
	return long8(a) | long8(a + 1) << 8;
}

/* FF3_SNES_VIDEO (1 in the host harness): the SNES presentation the 65816 code keeps in work RAM is kept too (the
 * OAM-style display lists, the depth list, the sprite-tile DMA queue and VRAM slots), so the check covers every
 * byte. The CPS-2 build (0) leaves it out and draws each object from its converted frames instead (cps_object). */
#ifndef FF3_SNES_VIDEO
#define FF3_SNES_VIDEO 1
#endif
void cps_object(unsigned o, unsigned flip);   /* the platform's sprite output for an object (FF3_SNES_VIDEO 0) */
void cps_object2(unsigned o, unsigned flip);  /* and for its second sprite (op $09: +F9 set, +FA frame) */
void cps_small(unsigned s);                   /* and for a small object (small.c: its script's set and frame) */

/* a routine's 65816 registers, for ports called with register arguments (and for the harness) */
typedef struct { uint16_t a, x, y, d; uint8_t p, dbr; } Regs;

/* a code path not ported yet: the harness counts the slice apart (never returns) */
void not_ported(uint32_t pc);

#endif
