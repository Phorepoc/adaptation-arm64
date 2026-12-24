/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */
/* vectors.S -- Phorepoc AArch64 the VBAR_EL1 exception table. IRQ from EL1h saves the whole register
 * file (x0-x30, ELR_EL1, SPSR_EL1) on the current thread's stack and calls irq_dispatch(); a reschedule inside it
 * switches stacks with __phore_switch, so the frame stays with its thread. Everything else is fatal for now:
 * exc_fatal(kind, esr, elr, far).
 * Provenance: basis: Arm ARM the LP64 layout.10 (exception vectors: 4 sources x 4 kinds, 0x80 apart, 2 KB aligned), ESR/ELR/FAR.
 *   derived: new code (Phorepoc). not-read: Linux entry.S (GPL). */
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
    .balign 0x80     /* current EL, SP_ELx: sync (the FP-access trap, EC 0x07) */
    b       sync_el1h
    .balign 0x80     /*                     irq  */
    b       irq_el1h
    FATAL 6          /*                     fiq  */
    FATAL 7          /*                     serr */
    .balign 0x80     /* lower EL AArch64: sync (svc = the exec call; FP trap) */
    b       sync_el0
    .balign 0x80     /*                   irq  */
    b       irq_el0
    FATAL 10
    FATAL 11
    .balign 0x80     /* lower EL AArch32: sync (SoP64: svc = a 32-bit exec call; FP trap) */
    b       sync_el0_32
    .balign 0x80     /*                   irq  (the same frame and path as from AArch64) */
    b       irq_el0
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
    mov     x0, sp          /* the frame, for the board's tick crumb (x30 at +240) */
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

/* a sync exception from EL1h. EC 0x07 (FP/SIMD access trapped by CPACR_EL1.FPEN) -> fpu_trap() swaps the
 * lazy FP owner, then ERET retries the instruction. EC 0x25 (a data abort of the kernel itself) -> el1_abort_entry.
 * Anything else is fatal. Saves the AAPCS64 caller-saved set. */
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
1:  cmp     x1, #0x25
    b.ne    2f
    ldp     x2, x3, [sp, #16]
    ldp     x0, x1, [sp, #0]
    add     sp, sp, #176
    b       el1_abort_entry
2:  add     sp, sp, #176
    mov     x0, #4
    mrs     x1, esr_el1
    mrs     x2, elr_el1
    mrs     x3, far_el1
    mov     x4, x30
    b       exc_fatal

/* entry from EL0 (AArch64). The frame (288 bytes) = x0-x30, ELR_EL1, SPSR_EL1, SP_EL0, TPIDR_EL0; it sits at the
 * top of the thread's supervisor stack (SP_EL1 is the stack top whenever a thread runs at EL0: EpocThreadFunction
 * ERETs with an empty stack and every EL0 entry is balanced). SP_EL0/TPIDR_EL0 are per thread: a reschedule inside
 * the handler resumes another thread on ITS stack, so they live in the frame. el0_sync(frame) handles svc (the exec
 * call, the SVC ABI) and the FP-access trap; irq_dispatch as from EL1.
 * Provenance: basis: Arm ARM the LP64 layout.10 (exception entry from a lower EL, SP_EL0, ESR EC 0x15 = SVC64). derived: Phorepoc's. */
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

/* a data abort in the kernel: the whole register file goes into a frame of the EL0 layout, and el1_abort(frame) decides.
 * It returns 1 = go on at the frame's ELR_EL1 (a64_safe_copy's fault exit), 0 = fatal (it left interrupts off, so
 * ESR_EL1 / FAR_EL1 still tell this abort). Otherwise the thread left through its exception trap or was panicked. */
el1_abort_entry:
    SAVE_EL0
    mov     x0, sp
    bl      el1_abort
    cbz     w0, 1f
    ldr     x0, [sp, #256]
    msr     spsr_el1, x0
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
1:  ldp     x28, x29, [sp, #224]
    ldp     x4, x2, [sp, #240]
    add     sp, sp, #288
    mov     x0, #4
    mrs     x1, esr_el1
    mrs     x3, far_el1
    b       exc_fatal

/* TUint64 a64_safe_copy(void* aDst, const void* aSrc, TUint64 aLen): 0, or the address that could not be accessed.
 * el1_abort knows an abort in here by its PC: it puts the address into x0 and goes on at a64_safe_copy_fault (the
 * "magic" instructions of the 32-bit kernel). Aligned words are copied whole: a word another thread reads is never torn. */
    .global a64_safe_copy
    .global a64_safe_copy_fault
a64_safe_copy:
    orr     x3, x0, x1
    tst     x3, #7
    b.ne    2f
1:  subs    x4, x2, #8
    b.lo    2f
    ldr     x5, [x1], #8
    str     x5, [x0], #8
    mov     x2, x4
    b       1b
2:  tst     x3, #3
    b.ne    4f
3:  subs    x4, x2, #4
    b.lo    4f
    ldr     w5, [x1], #4
    str     w5, [x0], #4
    mov     x2, x4
    b       3b
4:  cbz     x2, 6f
5:  ldrb    w5, [x1], #1
    strb    w5, [x0], #1
    subs    x2, x2, #1
    b.ne    5b
6:  mov     x0, xzr
a64_safe_copy_fault:
    ret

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
 * contract) and the normal return runs them. Everything else (slow execs, WaitForAnyRequest, the FP trap, faults,
 * an svc with a non-zero immediate) takes the full frame as before. */
sync_el0:
    sub     sp, sp, #288
    stp     x16, x17, [sp, #128]
    mrs     x17, esr_el1
    ubfx    x16, x17, #26, #6
    cmp     x16, #0x15
    b.ne    2f
    tst     x17, #0xffff                /* only svc #0 (the LP64 stubs): SoP64's translated A32 code uses svc #0x5A64 */
    b.ne    2f                          /* with an arbitrary guest r8 in w8 -- never a fast exec number */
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
    bl      el0_user_callbacks          /* queued TUserModeCallbacks (request completions) before EL0 */
    b       el0_return

/* SoP64 (docs: sop64.md rung S2): entry from AArch32 EL0. r0-r14 arrive in x0-x14 (r13 = the user SP, r14 = LR),
 * so the AArch64 frame holds them; ELR = the AArch32 PC, SPSR.M[4] = 1, and el0_return goes back the same way. */
sync_el0_32:
    SAVE_EL0
    mov     x0, sp
    bl      el0_sync32
    bl      el0_user_callbacks
    b       el0_return

/* the S2 test harness (xa_sop64.cpp): sop64_enter(jmp, ttbr0) saves x19-x30, SP, DAIF and TTBR0 in jmp[0..15],
 * switches TTBR0 to the test's table and ERETs to AArch32 usr mode at 0x8000 with IRQ/FIQ masked (no reschedule
 * can run while TTBR0 is the test's); sop64_leave(jmp, ret) undoes it and returns ret from sop64_enter. */
    .global sop64_enter
sop64_enter:
    stp     x19, x20, [x0, #0]
    stp     x21, x22, [x0, #16]
    stp     x23, x24, [x0, #32]
    stp     x25, x26, [x0, #48]
    stp     x27, x28, [x0, #64]
    stp     x29, x30, [x0, #80]
    mov     x2, sp
    mrs     x3, daif
    stp     x2, x3, [x0, #96]
    msr     daifset, #0xf
    mrs     x2, ttbr0_el1
    str     x2, [x0, #112]
    dsb     ishst
    msr     ttbr0_el1, x1
    isb
    tlbi    vmalle1
    dsb     ish
    isb
    mov     x2, #0x8000
    msr     elr_el1, x2
    mov     x2, #0x1d0          /* M = 0x10 usr (M[4] = AArch32), A32, A+I+F masked */
    msr     spsr_el1, x2
    mov     x13, #0xa000        /* r13 = the stack page's top */
    mov     x0, xzr
    mov     x1, xzr
    mov     x2, xzr
    mov     x3, xzr
    mov     x4, xzr
    mov     x5, xzr
    mov     x6, xzr
    mov     x7, xzr
    mov     x8, xzr
    mov     x9, xzr
    mov     x10, xzr
    mov     x11, xzr
    mov     x12, xzr
    mov     x14, xzr
    eret

    .global sop64_leave
sop64_leave:
    ldr     x2, [x0, #112]
    dsb     ishst
    msr     ttbr0_el1, x2
    isb
    tlbi    vmalle1
    dsb     ish
    isb
    ldp     x19, x20, [x0, #0]
    ldp     x21, x22, [x0, #16]
    ldp     x23, x24, [x0, #32]
    ldp     x25, x26, [x0, #48]
    ldp     x27, x28, [x0, #64]
    ldp     x29, x30, [x0, #80]
    ldp     x2, x3, [x0, #96]
    mov     sp, x2
    msr     daif, x3
    mov     x0, x1
    ret

irq_el0:
    SAVE_EL0
    mov     x0, sp          /* the frame, as irq_el1h */
    bl      irq_dispatch
    bl      el0_user_callbacks
    b       el0_return
