.text
.globl _main
_main:
    mov x9, x30
    adr x10, .Ltarget
    mov x12, xzr

    mov x30, x10
    paciaz
#ifdef __arm64e__
    mov x11, x10
    paciza x11
    cmp x30, x11
    b.ne .Lfail
    eor x11, x11, x10
    orr x12, x12, x11
#else
    cmp x30, x10
    b.ne .Lfail
#endif
    autiaz
    cmp x30, x10
    b.ne .Lfail

    mov x30, x10
    pacibz
#ifdef __arm64e__
    mov x11, x10
    pacizb x11
    cmp x30, x11
    b.ne .Lfail
    eor x11, x11, x10
    orr x12, x12, x11
#else
    cmp x30, x10
    b.ne .Lfail
#endif
    autibz
    cmp x30, x10
    b.ne .Lfail

    mov x30, x10
    paciasp
#ifdef __arm64e__
    mov x11, x10
    pacia x11, sp
    cmp x30, x11
    b.ne .Lfail
    eor x11, x11, x10
    orr x12, x12, x11
#else
    cmp x30, x10
    b.ne .Lfail
#endif
    autiasp
    cmp x30, x10
    b.ne .Lfail

    mov x30, x10
    paciaz
    xpaclri
    cmp x30, x10
    b.ne .Lfail

#ifdef __arm64e__
    cbz x12, .Lfail
#endif
    mov x0, #42
    mov x30, x9
    ret
.Lfail:
    mov x0, #1
    mov x30, x9
    ret
.Ltarget:
    nop
