; Start-up for the FF3 AE QSound player (CPS-2 Z80, 8 MHz). ROM $0000-$7FFF, shared RAM $C000-$CFFF,
; private RAM $F000-$FFFF. IRQ0 arrives at 250 Hz (MAME irq0_line_hold, acknowledged when taken);
; mode 1 sends it to $0038, which counts frames in _frames (qsplay.c).
        .module crt0
        .globl  _main
        .globl  _frames
        .area   _HEADER (ABS)
        .org    0x0000
        di
        ld      sp, #0x0000
        jp      init
        .org    0x0038
        push    af
        ld      a, (_frames)
        inc     a
        ld      (_frames), a
        pop     af
        ei
        reti
        .org    0x0066
        retn
        .org    0x0080
init:
        im      1
        ld      hl, #0xf000
        ld      de, #0xf001
        ld      bc, #0x0eff
        ld      (hl), #0
        ldir
        call    gsinit
        call    _main
halt_loop:
        jr      halt_loop

        .area   _HOME
        .area   _CODE
        .area   _INITIALIZER
        .area   _GSINIT
        .area   _GSFINAL
        .area   _DATA
        .area   _INITIALIZED
        .area   _BSEG
        .area   _BSS
        .area   _HEAP

        .area   _GSINIT
gsinit:
        ld      bc, #l__INITIALIZER
        ld      a, b
        or      a, c
        jr      z, gsinit_done
        ld      de, #s__INITIALIZED
        ld      hl, #s__INITIALIZER
        ldir
gsinit_done:
        .area   _GSFINAL
        ret
