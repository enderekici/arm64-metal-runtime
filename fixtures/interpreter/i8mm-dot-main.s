.text
#ifndef ARM64_GUEST_NATIVE_TEST
.globl _main
_main:
#endif
.globl _guest_i8mm_dot_main
_guest_i8mm_dot_main:
    movi v0.4s, #0
    movi v1.16b, #0xff
    movi v2.16b, #0xff
    usdot v0.4s, v1.16b, v2.16b
    umov w3, v0.s[0]
    movz w4, #0xfc04
    movk w4, #0xffff, lsl #16
    cmp w3, w4
    b.ne .Lfail

    movi v0.4s, #0
    movi v1.16b, #0xff
    movi v2.16b, #0x80
    usdot v0.4s, v1.16b, v2.4b[3]
    umov w3, v0.s[0]
    movz w4, #0x0200
    movk w4, #0xfffe, lsl #16
    cmp w3, w4
    b.ne .Lfail

    movi v0.4s, #0
    movi v1.16b, #0x80
    movi v2.16b, #0xff
    sudot v0.4s, v1.16b, v2.4b[3]
    umov w3, v0.s[0]
    movz w4, #0x0200
    movk w4, #0xfffe, lsl #16
    cmp w3, w4
    b.ne .Lfail

    movi v0.2s, #0
    movi v1.8b, #0xff
    movi v2.16b, #0x80
    usdot v0.2s, v1.8b, v2.4b[1]
    umov w3, v0.s[0]
    movz w4, #0x0200
    movk w4, #0xfffe, lsl #16
    cmp w3, w4
    b.ne .Lfail

    movi v0.2s, #0
    movi v1.8b, #0x80
    movi v2.16b, #0xff
    sudot v0.2s, v1.8b, v2.4b[1]
    umov w3, v0.s[0]
    movz w4, #0x0200
    movk w4, #0xfffe, lsl #16
    cmp w3, w4
    b.ne .Lfail

    mov x0, #42
    ret
.Lfail:
    mov x0, #1
    ret
