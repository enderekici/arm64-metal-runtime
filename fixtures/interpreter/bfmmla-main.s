.text
.p2align 2
.globl _main
_main:
    mov x0, #1
    adrp x1, bfmmla_inputs@PAGE
    add x1, x1, bfmmla_inputs@PAGEOFF
    ldr q0, [x1]
    ldr q1, [x1, #16]
    ldr q2, [x1, #32]
    bfmmla v0.4s, v1.8h, v2.8h
    str q0, [sp, #-16]!
    movz w4, #0x41f0, lsl #16
    ldr w3, [sp]
    cmp w3, w4
    b.ne done
    movz w4, #0x428c, lsl #16
    ldr w3, [sp, #4]
    cmp w3, w4
    b.ne done
    movz w4, #0x428c, lsl #16
    ldr w3, [sp, #8]
    cmp w3, w4
    b.ne done
    movz w4, #0x432e, lsl #16
    ldr w3, [sp, #12]
    cmp w3, w4
    b.ne done
    ldr q0, [x1, #48]
    ldr q1, [x1, #64]
    ldr q2, [x1, #80]
    bfmmla v0.4s, v1.8h, v2.8h
    umov w3, v0.s[0]
    movz w4, #0x7fc0, lsl #16
    cmp w3, w4
    b.ne done
    mov x0, #42
    movz w1, #0x7f81, lsl #16
    movz w2, #0x3f80, lsl #16
    fmov s1, w1
    fmov s2, w2
    fmul s3, s1, s2
    fmov w3, s3
    cmp w3, w4
    b.ne done
    mov x0, #1
done:
    add sp, sp, #16
    ret
.data
.p2align 4
bfmmla_inputs:
    .quad 0, 0
    .quad 0x4080404040003f80, 0x410040e040c040a0
    .quad 0x4080404040003f80, 0x410040e040c040a0
    .quad 0, 0
    .quad 0x0000000000007f81, 0
    .quad 0x0000000000003f80, 0
