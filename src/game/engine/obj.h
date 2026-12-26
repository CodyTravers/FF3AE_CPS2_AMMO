/* FF3's object slots: $100 bytes each from $0500 (the 65816 code runs them with D = the slot base). Field names
 * as far as the code has been read (docs/m1.md); offsets are the cart's. */
#ifndef FF3_OBJ_H
#define FF3_OBJ_H
#include "mem.h"

enum {
	O_FLAGS = 0x00,     /* bit 0 active, 5 ?, 7 facing left */
	O_ANIM = 0x02,      /* the animation now running */
	O_ANIM_REQ = 0x03,  /* animation requested ($FF none) */
	O_HEIGHT = 0x05,
	O_STATE07 = 0x07,   /* bits: 1 held, 2 ?, 3 skip the box load, 4 ?, 7 ? */
	O_BOXMASK = 0x09,   /* bit 4 keep +3C, bit 5 keep +3E */
	O_FLAGS0A = 0x0a,
	O_HELD = 0x0c,      /* bit 0 held by +82, bit 1 frozen */
	O_ANIM_TIMER = 0x10,
	O_ANIM_CMD = 0x12,  /* 0 start, 1 restart, 2 start and clear, 3 by the script's flags */
	O_ROOT_LEAVE = 0x1d,
	O_X = 0x34,         /* 1/16 px */
	O_Y = 0x36,         /* 1/16 px (depth) */
	O_BOX_X = 0x3a, O_BOX_W = 0x3c, O_BOX_H = 0x3e,
	O_ANIM_NEXT = 0x51, /* an animation to switch to ($FF ...) */
	O_ANIM_AFTER = 0x53,
	O_HOLD_TIMER = 0x80,/* 16-bit */
	O_HOLDER = 0x82,    /* 16-bit slot of the object holding this one */
	O_SCRIPT = 0xc6,    /* 24-bit animation script pointer */
	O_ANIM_TABLE = 0xdb,/* 24-bit: 3 bytes per animation, its script */
	O_BOX_INDEX = 0xde, /* 24-bit: a byte per animation, its box record */
	O_BOX_TABLE = 0xe1, /* 24-bit: header (3 words) then 6-byte box records */
};

static inline unsigned o8(unsigned o, unsigned f) { return f8(o, f); }
static inline unsigned o16(unsigned o, unsigned f) { return f16(o, f); }
/* (the speed pass 8: a field at an odd offset as its low byte and the word after it, at an even offset: one word read
 * and a shift, not three bytes put together, ~30 cycles less) */
static inline uint32_t o24(unsigned o, unsigned f)
{
	if (f & 1) return (uint32_t)f16(o, f + 1) << 8 | f8(o, f);
	return f16(o, f) | (uint32_t)f8(o, f + 2) << 16;
}
static inline void so8(unsigned o, unsigned f, unsigned v) { sf8(o, f, v); }
static inline void so16(unsigned o, unsigned f, unsigned v) { sf16(o, f, v); }
static inline void so24(unsigned o, unsigned f, uint32_t v)
{
	if (f & 1) { sf8(o, f, v); sf16(o, f + 1, (v >> 8) & 0xFFFF); return; }
	sf16(o, f, v); sf8(o, f + 2, v >> 16);
}
/* set / clear bits of a field (TSB / TRB) */
static inline void oset(unsigned o, unsigned f, unsigned b) { sf8(o, f, f8(o, f) | b); }
static inline void oclr(unsigned o, unsigned f, unsigned b) { sf8(o, f, f8(o, f) & ~b); }

/* the running task's object: the task table entry's +3 word (the scheduler leaves the entry's offset in $0020) */
static inline unsigned task_obj(void) { return r16(0x25 + r16(0x20)); }

#endif
