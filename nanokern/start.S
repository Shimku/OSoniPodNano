/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern's entry: from shim.S in SVC mode, MMU and data cache off,
 * interrupts off, r2 = the device tree. A stack for each mode the CPU
 * enters on an exception, the vectors (VBAR), the BSS cleared, then kmain.
 */
    .syntax unified
    .arm
    .section .text.entry, "ax"
    .global _start
_start:
    cpsid   aif
    mov     r4, r2                      /* the device tree */
    /* stacks: FIQ (the tick and its watchdog, dev.c), IRQ, abort,
     * undefined, then SVC (the kernel's own) */
    cps     #0x11
    ldr     sp, =fiq_stack_top
    cps     #0x12
    ldr     sp, =irq_stack_top
    cps     #0x17
    ldr     sp, =abt_stack_top
    cps     #0x1b
    ldr     sp, =und_stack_top
    cps     #0x13
    ldr     sp, =svc_stack_top
    /* vectors */
    ldr     r0, =vectors
    mcr     p15, 0, r0, c12, c0, 0      /* VBAR */
    mrc     p15, 0, r0, c1, c0, 0
    bic     r0, r0, #(1 << 13)          /* SCTLR.V = 0: vectors at VBAR */
    mcr     p15, 0, r0, c1, c0, 0
    isb
    /* BSS */
    ldr     r0, =__bss_start
    ldr     r1, =__bss_end
    mov     r2, #0
1:  cmp     r0, r1
    strlo   r2, [r0], #4
    blo     1b
    mov     r0, r4
    bl      kmain
2:  wfi
    b       2b

    .align 5
vectors:
    b       _start                      /* reset */
    b       und_entry
    b       svc_entry
    b       pabt_entry
    b       dabt_entry
    b       .
    b       irq_entry
    b       fiq_entry

/*
 * Exceptions: lr and spsr pushed onto the SVC stack (srsdb), then r0-r12,
 * the user-mode sp and lr and the SVC-mode lr (an interrupt taken in the
 * kernel must not lose it): a 72-byte frame (struct frame, proc.h). trap()
 * gets it with the kind and returns the frame to go back to.
 */
    .macro TRAP kind, adjust
    .if \adjust
    sub     lr, lr, #\adjust
    .endif
    srsdb   sp!, #0x13
    cps     #0x13
    sub     sp, sp, #64
    stmia   sp, {r0-r12}
    add     r0, sp, #52
    stmia   r0, {sp, lr}^
    str     lr, [sp, #60]
    mov     r0, sp
    mov     r1, #\kind
    b       trap_common
    .endm

irq_entry:  TRAP 1, 4
svc_entry:  TRAP 2, 0
dabt_entry: TRAP 3, 8
pabt_entry: TRAP 4, 4
und_entry:  TRAP 5, 4

/*
 * The tick as a FIQ (dev.c, fiq_init): a FIQ comes even while the kernel
 * runs with interrupts off, so a kernel that stops taking ticks is seen
 * (fiq_c's watchdog). fiq_c acknowledges the timer; where interrupts were
 * on (a program, or the idle thread's wfi) it returns 1 and the tick is
 * taken here as the IRQ was, a trap of kind 6, else it returns 0 and the
 * kernel takes the tick when it next could have (proc.c, sched.c).
 * r8-r12, sp and lr are the FIQ mode's own: r0-r3 are saved for fiq_c.
 */
fiq_entry:
    sub     lr, lr, #4
    push    {r0-r3, r12, lr}
    mrs     r0, spsr
    mov     r1, lr
    bl      fiq_c
    cmp     r0, #0
    pop     {r0-r3, r12, lr}
    subseq  pc, lr, #0                  /* back where it was (CPSR from SPSR) */
    TRAP 6, 0

trap_common:
    bl      trap
    mov     sp, r0
    add     r0, sp, #52
    ldmia   r0, {sp, lr}^
    nop
    ldr     lr, [sp, #60]
    ldmia   sp, {r0-r12}
    add     sp, sp, #64
    rfeia   sp!

/* start a frame built by the kernel (the first user thread) */
    .global frame_enter
frame_enter:
    mov     sp, r0
    b       trap_common + 4

/*
 * switch_to(prev ctx, next ctx): the kernel side of a thread switch. Each
 * thread has its own kernel stack; r4-r11, sp and lr are its context.
 */
    .global switch_to
switch_to:
    stmia   r0, {r4-r11, sp, lr}
    ldmia   r1, {r4-r11, sp, lr}
    bx      lr

/* a new thread's first switch lands here: sp is its user frame */
    .global thread_start
thread_start:
    mov     r0, sp
    b       frame_enter

/*
 * banked_sp_lr(mode, out[2]): another mode's sp and lr (the watchdog's
 * report, dev.c), from a mode with I and F masked; System mode for a
 * program's (its registers are User mode's)
 */
    .global banked_sp_lr
banked_sp_lr:
    mrs     r2, cpsr
    bic     r3, r2, #0x1f
    orr     r3, r3, r0
    msr     cpsr_c, r3
    str     sp, [r1]
    str     lr, [r1, #4]
    msr     cpsr_c, r2
    bx      lr

/* the idle thread: interrupts on, wait for one, off again */
    .global idle_wait
idle_wait:
    push    {lr}
    cpsie   i
    wfi
    cpsid   i
    pop     {pc}

    .bss
    .align 3
    .space 8192
fiq_stack_top:
    .space 4096
irq_stack_top:
    .space 2048
abt_stack_top:
    .space 2048
und_stack_top:
    .space 16384
svc_stack_top:
