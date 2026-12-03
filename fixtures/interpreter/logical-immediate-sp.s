.text
.p2align 2
.globl _main
_main:
    stp x29, x30, [sp, #-16]!
    stp x19, x20, [sp, #-16]!
    mov x19, sp

    // Reserve native stack space below the argument on the expression stack.
    // If AND discards SP, the callee saves LR over that argument.
    mov x20, sp
    adr x5, Largument
    mov w6, #1
    sub x8, sp, w6, uxtw #3
    and sp, x8, #-16
    ldr x8, [x5], #8
    subs w6, w6, #1
    str x8, [x20, #-8]!
    adr x4, Lcallee
    blr x4
    mov sp, x19
    cmp w0, #42
    b.ne Ldone

    orr sp, xzr, #0x4000
    mov x10, sp
    mov sp, x19
    cmp x10, #0x4000
    b.ne Lform_failure
    eor wsp, wzr, #0x80
    mov x10, sp
    mov sp, x19
    cmp x10, #0x80
    b.ne Lform_failure

    tst xzr, #1
    b.ne Lform_failure
    mov x10, sp
    cmp x10, x19
    b.eq Ldone
Lform_failure:
    mov w0, #13
Ldone:
    mov sp, x19
    ldp x19, x20, [sp], #16
    ldp x29, x30, [sp], #16
    ret

Lcallee:
    stp x29, x30, [sp, #-16]!
    ldr x9, [x20]
    mov w0, #11
    cmp x9, x30
    b.eq Lcallee_done
    mov w0, #12
    cmp x9, #0x123
    b.ne Lcallee_done
    mov w0, #42
Lcallee_done:
    ldp x29, x30, [sp], #16
    ret

.p2align 3
Largument:
    .quad 0x123
