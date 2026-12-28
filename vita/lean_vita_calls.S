@ The lean code's short calls into the runtime (vita/include/ps2_lean_vita.h): each keeps every register but the ones named
@ there (and lr, ip and the flags), so that the code around an access or a loop's checkpoint keeps its values in registers.
    .syntax unified
    .cpu cortex-a9
    .fpu neon
    .thumb
    .text

    .macro entry name
    .p2align 2
    .global \name
    .type \name, %function
    .thumb_func
\name:
    .endm

@ What a C function may change besides r0, kept; sp aligned for it (the code called from may hold it at 4). r4: sp as it was.
    .macro keep_all
    push {r1-r4, ip, lr}
    mov r4, sp
    bic ip, r4, #7
    mov sp, ip
    vpush {d16-d31}
    vpush {d0-d7}
    .endm
    .macro restore_all
    vpop {d0-d7}
    vpop {d16-d31}
    mov sp, r4
    .endm

@ Reads: the scratchpad at once (it follows main RAM: kLeanScratchpad = 32 MB + 64 KB), the rest through C.
    .macro slow_read name, load, function
    entry \name
    sub ip, r0, #0x70000000
    cmp ip, #0x4000
    bhs 1f
    movw r0, #:lower16:g_leanRam
    movt r0, #:upper16:g_leanRam
    ldr r0, [r0]
    add r0, r0, #0x02000000
    add r0, r0, #0x00010000
    \load r0, [r0, ip]
    bx lr
1:  keep_all
    bl \function
    restore_all
    pop {r1-r4, ip, pc}
    .size \name, . - \name
    .endm

    slow_read TfLeanSlowRead8, ldrb, TfLeanRead8
    slow_read TfLeanSlowRead16, ldrh, TfLeanRead16
    slow_read TfLeanSlowRead32, ldr, TfLeanRead32

@ r0: the address; out: r0 / r1
    entry TfLeanSlowRead64
    sub ip, r0, #0x70000000
    cmp ip, #0x4000
    bhs 1f
    movw r1, #:lower16:g_leanRam
    movt r1, #:upper16:g_leanRam
    ldr r1, [r1]
    add r1, r1, #0x02000000
    add r1, r1, #0x00010000
    add ip, ip, r1
    ldr r0, [ip]
    ldr r1, [ip, #4]
    bx lr
1:  keep_all
    bl TfLeanRead64
    restore_all
    str r1, [sp]
    pop {r1-r4, ip, pc}
    .size TfLeanSlowRead64, . - TfLeanSlowRead64

@ out: q0
    entry TfLeanSlowRead128
    sub ip, r0, #0x70000000
    cmp ip, #0x4000
    bhs 1f
    movw r0, #:lower16:g_leanRam
    movt r0, #:upper16:g_leanRam
    ldr r0, [r0]
    add r0, r0, #0x02000000
    add r0, r0, #0x00010000
    add r0, r0, ip
    vld1.32 {d0-d1}, [r0]
    bx lr
1:  keep_all
    mov r1, sp              @ (d0-d1's place: what comes back in them)
    bl TfLeanRead128
    restore_all
    pop {r1-r4, ip, pc}
    .size TfLeanSlowRead128, . - TfLeanSlowRead128

@ Writes: r0 the address, r1 the value. The scratchpad's bytes and half words at once; its words through C (DMA handlers
@ that ended are handed on after them, as the runtime's Store32 does).
    .macro slow_write name, function
    entry \name
    keep_all
    bl \function
    restore_all
    pop {r1-r4, ip, pc}
    .size \name, . - \name
    .endm

    slow_write TfLeanSlowWrite8, TfLeanWrite8
    slow_write TfLeanSlowWrite16, TfLeanWrite16

    entry TfLeanSlowWrite32
    push {r2, r3}
    sub ip, r0, #0x70000000
    cmp ip, #0x4000
    bhs 1f
    movw r3, #:lower16:g_leanDmacPending
    movt r3, #:upper16:g_leanDmacPending
    ldr r3, [r3]
    ldrb r3, [r3]
    cbnz r3, 1f
    movw r2, #:lower16:g_leanRam
    movt r2, #:upper16:g_leanRam
    ldr r2, [r2]
    add r2, r2, #0x02000000
    add r2, r2, #0x00010000
    str r1, [r2, ip]
    pop {r2, r3}
    bx lr
1:  pop {r2, r3}
    keep_all
    bl TfLeanWrite32
    restore_all
    pop {r1-r4, ip, pc}
    .size TfLeanSlowWrite32, . - TfLeanSlowWrite32

@ r0: the address, r2 / r3: the value
    entry TfLeanSlowWrite64
    sub ip, r0, #0x70000000
    cmp ip, #0x4000
    bhs 1f
    push {r1}
    movw r1, #:lower16:g_leanRam
    movt r1, #:upper16:g_leanRam
    ldr r1, [r1]
    add r1, r1, #0x02000000
    add r1, r1, #0x00010000
    add ip, ip, r1
    str r2, [ip]
    str r3, [ip, #4]
    pop {r1}
    bx lr
1:  keep_all
    bl TfLeanWrite64
    restore_all
    pop {r1-r4, ip, pc}
    .size TfLeanSlowWrite64, . - TfLeanSlowWrite64

@ r0: the address, q0: the value
    entry TfLeanSlowWrite128
    sub ip, r0, #0x70000000
    cmp ip, #0x4000
    bhs 1f
    push {r1}
    movw r1, #:lower16:g_leanRam
    movt r1, #:upper16:g_leanRam
    ldr r1, [r1]
    add r1, r1, #0x02000000
    add r1, r1, #0x00010000
    add ip, ip, r1
    vst1.32 {d0-d1}, [ip]
    pop {r1}
    bx lr
1:  keep_all
    mov r1, sp              @ (where d0-d1 were kept)
    bl TfLeanWrite128
    restore_all
    pop {r1-r4, ip, pc}
    .size TfLeanSlowWrite128, . - TfLeanSlowWrite128

@ A loop's checkpoint: r0 = 1 when the loop has to give way. The usual way uses no floating point register
@ (TfLeanDueFast, compiled with the general ones alone): 0, or a number for TfLeanDueSlow, which has the last word.
    entry TfLeanDue
    push {r1-r4, ip, lr}
    mov r4, sp
    bic ip, r4, #7
    mov sp, ip
    bl TfLeanDueFast
    cmp r0, #0
    bne 1f
    mov sp, r4
    pop {r1-r4, ip, pc}
1:  vpush {d16-d31}
    vpush {d0-d7}
    bl TfLeanDueSlow
    restore_all
    pop {r1-r4, ip, pc}
    .size TfLeanDue, . - TfLeanDue

    .section .note.GNU-stack, "", %progbits
