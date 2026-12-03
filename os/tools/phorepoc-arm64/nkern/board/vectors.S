/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

/* vectors.S -- Phorepoc AArch64 rung L3: the VBAR_EL1 exception table. IRQ from EL1h saves the whole register
 * file (x0-x30, ELR_EL1, SPSR_EL1) on the current thread's stack and calls irq_dispatch(); a reschedule inside it
 * switches stacks with __phore_switch, so the frame stays with its thread. Everything else is fatal for now:
 * exc_fatal(kind, esr, elr, far).
 * Provenance: basis: Arm ARM D1.10 (exception vectors: 4 sources x 4 kinds, 0x80 apart, 2 KB aligned), ESR/ELR/FAR.
 *   derived: new code (our own). not-read: Linux entry.S (GPL). */
    .macro  FATAL kind
    .balign 0x80
    mov     x0, #\kind
    mrs     x1, esr_el1
    mrs     x2, elr_el1
    mrs     x3, far_el1
    mov     x4, x30
    b       exc_fatal
    .endm

    .text
    .balign 2048
    .global vectors_el1
vectors_el1:
    FATAL 0          /* current EL, SP_EL0: sync */
    FATAL 1          /*                     irq  */
    FATAL 2          /*                     fiq  */
    FATAL 3          /*                     serr */
    .balign 0x80     /* current EL, SP_ELx: sync (L3b: the FP-access trap, EC 0x07) */
    b       sync_el1h
    .balign 0x80     /*                     irq  */
    b       irq_el1h
    FATAL 6          /*                     fiq  */
    FATAL 7          /*                     serr */
    .balign 0x80     /* lower EL AArch64: sync (L6: svc = the exec call; FP trap) */
    b       sync_el0
    .balign 0x80     /*                   irq  */
    b       irq_el0
    FATAL 10
    FATAL 11
    FATAL 12         /* lower EL AArch32 (SoP64, later) */
    FATAL 13
    FATAL 14
    FATAL 15

irq_el1h:
    sub     sp, sp, #272
    stp     x0, x1, [sp, #0]
    stp     x2, x3, [sp, #16]
    stp     x4, x5, [sp, #32]
    stp     x6, x7, [sp, #48]
    stp     x8, x9, [sp, #64]
    stp     x10, x11, [sp, #80]
    stp     x12, x13, [sp, #96]
    stp     x14, x15, [sp, #112]
    stp     x16, x17, [sp, #128]
    stp     x18, x19, [sp, #144]
    stp     x20, x21, [sp, #160]
    stp     x22, x23, [sp, #176]
    stp     x24, x25, [sp, #192]
    stp     x26, x27, [sp, #208]
    stp     x28, x29, [sp, #224]
    mrs     x0, elr_el1
    mrs     x1, spsr_el1
    stp     x30, x0, [sp, #240]
    str     x1, [sp, #256]
    mov     x0, sp          /* (P64-14) the frame, for the board's tick crumb (x30 at +240) */
    bl      irq_dispatch
    ldr     x1, [sp, #256]
    ldp     x30, x0, [sp, #240]
    msr     elr_el1, x0
    msr     spsr_el1, x1
    ldp     x0, x1, [sp, #0]
    ldp     x2, x3, [sp, #16]
    ldp     x4, x5, [sp, #32]
    ldp     x6, x7, [sp, #48]
    ldp     x8, x9, [sp, #64]
    ldp     x10, x11, [sp, #80]
    ldp     x12, x13, [sp, #96]
    ldp     x14, x15, [sp, #112]
    ldp     x16, x17, [sp, #128]
    ldp     x18, x19, [sp, #144]
    ldp     x20, x21, [sp, #160]
    ldp     x22, x23, [sp, #176]
    ldp     x24, x25, [sp, #192]
    ldp     x26, x27, [sp, #208]
    ldp     x28, x29, [sp, #224]
    add     sp, sp, #272
    eret

/* L3b: a sync exception from EL1h. EC 0x07 (FP/SIMD access trapped by CPACR_EL1.FPEN) -> fpu_trap() swaps the
 * lazy FP owner, then ERET retries the instruction. Anything else is fatal. Saves the AAPCS64 caller-saved set. */
sync_el1h:
    sub     sp, sp, #176
    stp     x0, x1, [sp, #0]
    stp     x2, x3, [sp, #16]
    mrs     x0, esr_el1
    lsr     x1, x0, #26
    cmp     x1, #7
    b.ne    1f
    stp     x4, x5, [sp, #32]
    stp     x6, x7, [sp, #48]
    stp     x8, x9, [sp, #64]
    stp     x10, x11, [sp, #80]
    stp     x12, x13, [sp, #96]
    stp     x14, x15, [sp, #112]
    stp     x16, x17, [sp, #128]
    stp     x18, x30, [sp, #144]
    mrs     x0, elr_el1
    mrs     x1, spsr_el1
    stp     x0, x1, [sp, #160]
    bl      fpu_trap
    ldp     x0, x1, [sp, #160]
    msr     elr_el1, x0
    msr     spsr_el1, x1
    ldp     x4, x5, [sp, #32]
    ldp     x6, x7, [sp, #48]
    ldp     x8, x9, [sp, #64]
    ldp     x10, x11, [sp, #80]
    ldp     x12, x13, [sp, #96]
    ldp     x14, x15, [sp, #112]
    ldp     x16, x17, [sp, #128]
    ldp     x18, x30, [sp, #144]
    ldp     x0, x1, [sp, #0]
    ldp     x2, x3, [sp, #16]
    add     sp, sp, #176
    eret
1:  add     sp, sp, #176
    mov     x0, #4
    mrs     x1, esr_el1
    mrs     x2, elr_el1
    mrs     x3, far_el1
    mov     x4, x30
    b       exc_fatal

/* L6: entry from EL0 (AArch64). The frame (288 bytes) = x0-x30, ELR_EL1, SPSR_EL1, SP_EL0, TPIDR_EL0; it sits at the
 * top of the thread's supervisor stack (SP_EL1 is the stack top whenever a thread runs at EL0: EpocThreadFunction
 * ERETs with an empty stack and every EL0 entry is balanced). SP_EL0/TPIDR_EL0 are per thread: a reschedule inside
 * the handler resumes another thread on ITS stack, so they live in the frame. el0_sync(frame) handles svc (the exec
 * call, the SVC ABI) and the FP-access trap; irq_dispatch as from EL1.
 * Provenance: basis: Arm ARM D1.10 (exception entry from a lower EL, SP_EL0, ESR EC 0x15 = SVC64). derived: our own. */
    .macro  SAVE_EL0
    sub     sp, sp, #288
    SAVE_EL0_REGS
    .endm

    /* the frame's contents, into a frame already reserved */
    .macro  SAVE_EL0_REGS
    stp     x0, x1, [sp, #0]
    stp     x2, x3, [sp, #16]
    stp     x4, x5, [sp, #32]
    stp     x6, x7, [sp, #48]
    stp     x8, x9, [sp, #64]
    stp     x10, x11, [sp, #80]
    stp     x12, x13, [sp, #96]
    stp     x14, x15, [sp, #112]
    stp     x16, x17, [sp, #128]
    stp     x18, x19, [sp, #144]
    stp     x20, x21, [sp, #160]
    stp     x22, x23, [sp, #176]
    stp     x24, x25, [sp, #192]
    stp     x26, x27, [sp, #208]
    stp     x28, x29, [sp, #224]
    mrs     x0, elr_el1
    stp     x30, x0, [sp, #240]
    mrs     x0, spsr_el1
    mrs     x1, sp_el0
    stp     x0, x1, [sp, #256]
    mrs     x0, tpidr_el0
    str     x0, [sp, #272]
    mov     x29, xzr
    .endm

    .global el0_return
el0_return:
    ldr     x0, [sp, #272]
    msr     tpidr_el0, x0
    ldp     x0, x1, [sp, #256]
    msr     spsr_el1, x0
    msr     sp_el0, x1
    ldp     x30, x0, [sp, #240]
    msr     elr_el1, x0
    ldp     x0, x1, [sp, #0]
    ldp     x2, x3, [sp, #16]
    ldp     x4, x5, [sp, #32]
    ldp     x6, x7, [sp, #48]
    ldp     x8, x9, [sp, #64]
    ldp     x10, x11, [sp, #80]
    ldp     x12, x13, [sp, #96]
    ldp     x14, x15, [sp, #112]
    ldp     x16, x17, [sp, #128]
    ldp     x18, x19, [sp, #144]
    ldp     x20, x21, [sp, #160]
    ldp     x22, x23, [sp, #176]
    ldp     x24, x25, [sp, #192]
    ldp     x26, x27, [sp, #208]
    ldp     x28, x29, [sp, #224]
    add     sp, sp, #288
    eret

/* A fast exec (svc, w8 bit 31 clear, not 0 = WaitForAnyRequest) runs with interrupts off and never blocks, and the
 * user stub is an ordinary call in a translation unit of its own (core toolchain/arm64/exec_stubs.cpp), so its caller
 * already treats x0-x18 as clobbered and x19-x28 are kept by the C handler. Only x18, x29 and x30 are saved and
 * ELR/SPSR/SP_EL0/TPIDR_EL0 stay in their registers: the full 288-byte frame cost every User::Heap / FastCounter
 * call. When request completions are queued, the full frame is written after the call (x1-x17 are dead by the call
 * contract) and the normal return runs them. Everything else (slow execs, WaitForAnyRequest, the FP trap, faults)
 * takes the full frame as before. */
sync_el0:
    sub     sp, sp, #288
    stp     x16, x17, [sp, #128]
    mrs     x16, esr_el1
    ubfx    x16, x16, #26, #6
    cmp     x16, #0x15
    b.ne    2f
    tbnz    w8, #31, 2f
    cbz     w8, 2f
    str     x18, [sp, #144]
    stp     x29, x30, [sp, #224]
    mov     w4, w8
    bl      el0_fast_exec
    str     x0, [sp, #0]
    bl      el0_callbacks_pending
    cbnz    x0, 3f
    ldr     x0, [sp, #0]
    ldr     x18, [sp, #144]
    ldp     x29, x30, [sp, #224]
    add     sp, sp, #288
    eret
3:  ldr     x0, [sp, #0]
    ldr     x18, [sp, #144]
    ldp     x29, x30, [sp, #224]
    SAVE_EL0_REGS
    bl      el0_user_callbacks
    b       el0_return
2:  ldp     x16, x17, [sp, #128]
    SAVE_EL0_REGS
    mov     x0, sp
    bl      el0_sync
    bl      el0_user_callbacks          /* L8: queued TUserModeCallbacks (request completions) before EL0 */
    b       el0_return

irq_el0:
    SAVE_EL0
    mov     x0, sp          /* (P64-14) the frame, as irq_el1h */
    bl      irq_dispatch
    bl      el0_user_callbacks
    b       el0_return
