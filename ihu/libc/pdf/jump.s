@ jump.s - setjmp and longjmp for MuPDF on the unit. With them it gives up on a broken file.
    .syntax unified
    .thumb
    .text
    .globl sc_setjmp
    .p2align 2
    .thumb_func
sc_setjmp:
    mov     r1, sp
    stmia   r0!, {r1, r4-r11, lr}
    vstmia  r0, {d8-d15}
    movs    r0, #0
    bx      lr
    .globl sc_longjmp
    .p2align 2
    .thumb_func
sc_longjmp:
    ldmia   r0!, {r2, r4-r11, lr}
    vldmia  r0, {d8-d15}
    mov     sp, r2
    movs    r0, r1
    it      eq
    moveq   r0, #1
    bx      lr

@ Called by the compiler before a frame of more than a page: r4 = its size in words -> in bytes. The unit hands the stack out page by page,
@ in order, so each page is looked at once. Only r4 and r12 may change.
    .globl __chkstk
    .p2align 2
    .thumb_func
__chkstk:
    push    {r0, r1}
    lsls    r4, r4, #2
    add     r12, sp, #8
    mov     r0, r4
1:  cmp     r0, #4096
    blo     2f
    sub.w   r12, r12, #4096
    ldr.w   r1, [r12]
    sub.w   r0, r0, #4096
    b       1b
2:  sub.w   r12, r12, r0
    ldr.w   r1, [r12]
    pop     {r0, r1}
    bx      lr
