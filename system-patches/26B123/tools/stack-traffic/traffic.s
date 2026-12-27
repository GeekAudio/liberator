// Repeatedly enter the native C bridge from 8 guest call sites spaced by
// 10946 words. Their original 10-bit indices occupy at most two buckets.
.text
.p2align 2
.globl _main
_main:
    stp x29, x30, [sp, #-32]!
    stp x19, x20, [sp, #16]
    mov x29, sp
    sub sp, sp, #256
    mov w20, #0
Lphase:
    mov w19, #12500
Lnext:
.rept 8
    bl _sample_tick
    b 1f
    .space 43776
1:
.endr
    subs w19, w19, #1
    b.ne Lnext
    bl _sample_heap
    add w20, w20, #1
    cmp w20, #3
    b.ne Lphase
    add sp, sp, #256
    ldp x19, x20, [sp, #16]
    ldp x29, x30, [sp], #32
    ret
