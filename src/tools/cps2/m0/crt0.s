| CPS-2 68000 start-up for the Milestone 0 test ROM.
| Vector table (only the reset SSP/PC words are encrypted: tools/cps2/build_m0.sh), RAM clear, .data copy,
| vblank (IPL level 2) handler. Faults are recorded at $FFFF00 (vector word, PC long, access address long) as in
| FF2AE's crt0, then the CPU halts with interrupts masked.

	.section .vectors,"a"
	.long	0x00FFF000		| initial supervisor stack
	.long	_start			| reset PC
	.long	bus_error		| 2
	.long	address_error		| 3
	.long	illegal_instruction	| 4
	.long	zero_divide		| 5
	.rept	18			| 6-23
	.long	unexpected
	.endr
	.long	unexpected		| 24 spurious
	.long	default_handler		| 25 level 1
	.long	vblank_handler		| 26 level 2: vblank (line 240)
	.long	default_handler		| 27 level 3
	.long	raster_handler		| 28 level 4: raster (CPS-B scanline 1: raster(), weak in cps2_video.c)
	.rept	35			| 29-63
	.long	default_handler
	.endr
	.balign	0x400, 0

	.text
	.globl	_start
_start:
	move.w	#0x2700, %sr
	move.l	#0x00FFF000, %sp
	lea	0xFF0000, %a0		| work RAM but the fault record
	move.l	#0xFF00/4-1, %d0
1:	clr.l	(%a0)+
	dbra	%d0, 1b
	lea	0x900000, %a0		| GFX RAM (192 KB)
	move.l	#0x30000/4-1, %d0
2:	clr.l	(%a0)+
	subq.l	#1, %d0
	bpl.s	2b
	lea	__data_load, %a0
	lea	__data_start, %a1
	lea	__data_end, %a2
3:	cmpa.l	%a2, %a1
	bcc.s	4f
	move.w	(%a0)+, (%a1)+
	bra.s	3b
4:	jsr	main
5:	bra.s	5b

	.globl	watchdog
watchdog:				| the key's watchdog instruction (3 words): run every frame by main
	move.l	#0x46463341, %d0
	rts

raster_handler:
	movem.l	%d0-%d1/%a0-%a1, -(%sp)
	jsr	raster
	movem.l	(%sp)+, %d0-%d1/%a0-%a1
	rte

vblank_handler:
	movem.l	%d0-%d7/%a0-%a6, -(%sp)
	jsr	vblank
	movem.l	(%sp)+, %d0-%d7/%a0-%a6
	rte

default_handler:
	rte

unexpected:
	move.w	#6, 0xFFFF00
	bra.s	short_frame
bus_error:
	move.w	#2, 0xFFFF00
	bra.s	long_frame
address_error:
	move.w	#3, 0xFFFF00
long_frame:
	move.l	10(%sp), 0xFFFF02
	move.l	2(%sp), 0xFFFF06
	bra.s	halt
illegal_instruction:
	move.w	#4, 0xFFFF00
	bra.s	short_frame
zero_divide:
	move.w	#5, 0xFFFF00
short_frame:
	move.l	2(%sp), 0xFFFF02
halt:
	move.w	#0x2700, %sr
6:	bra.s	6b
