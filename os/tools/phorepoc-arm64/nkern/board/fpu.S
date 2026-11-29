/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

/* fpu.S -- Phorepoc AArch64 rung L3b: lazy floating point. fp_save/fp_restore move the whole FP/SIMD file
 * (V0-V31 = 512 bytes, then FPCR, FPSR) to/from NThread::iCoprocessorState[66]; fp_worker is the L3b test body: it
 * loads a per-thread pattern into all 32 V registers + FPCR, then spins checking them while being preempted.
 * Assembled WITHOUT -mgeneral-regs-only (the rest of the kernel never touches FP).
 * Provenance: basis: Arm ARM (CPACR_EL1.FPEN, the SIMD&FP register file, FPCR/FPSR). derived: new code (our own).
 *   not-read: Linux fpsimd.S (GPL). */
    .text
    .global fp_save                     /* void fp_save(TUint64* area) */
fp_save:
    stp     q0, q1, [x0, #0]
    stp     q2, q3, [x0, #32]
    stp     q4, q5, [x0, #64]
    stp     q6, q7, [x0, #96]
    stp     q8, q9, [x0, #128]
    stp     q10, q11, [x0, #160]
    stp     q12, q13, [x0, #192]
    stp     q14, q15, [x0, #224]
    stp     q16, q17, [x0, #256]
    stp     q18, q19, [x0, #288]
    stp     q20, q21, [x0, #320]
    stp     q22, q23, [x0, #352]
    stp     q24, q25, [x0, #384]
    stp     q26, q27, [x0, #416]
    stp     q28, q29, [x0, #448]
    stp     q30, q31, [x0, #480]
    mrs     x1, fpcr
    mrs     x2, fpsr
    str     x1, [x0, #512]
    str     x2, [x0, #520]
    ret

    .global fp_restore                  /* void fp_restore(const TUint64* area) */
fp_restore:
    ldp     q0, q1, [x0, #0]
    ldp     q2, q3, [x0, #32]
    ldp     q4, q5, [x0, #64]
    ldp     q6, q7, [x0, #96]
    ldp     q8, q9, [x0, #128]
    ldp     q10, q11, [x0, #160]
    ldp     q12, q13, [x0, #192]
    ldp     q14, q15, [x0, #224]
    ldp     q16, q17, [x0, #256]
    ldp     q18, q19, [x0, #288]
    ldp     q20, q21, [x0, #320]
    ldp     q22, q23, [x0, #352]
    ldp     q24, q25, [x0, #384]
    ldp     q26, q27, [x0, #416]
    ldp     q28, q29, [x0, #448]
    ldp     q30, q31, [x0, #480]
    ldr     x1, [x0, #512]
    ldr     x2, [x0, #520]
    msr     fpcr, x1
    msr     fpsr, x2
    ret

/* pattern for V<n> (both 64-bit lanes): x9 + n, x9 = (id + 1) << 40 | 0xF00D0000 */
    .macro  LOADV n
    add     x10, x9, #\n
    dup     v\n\().2d, x10
    .endm
    .macro  CHECKV n
    add     x10, x9, #\n
    umov    x11, v\n\().d[0]
    cmp     x11, x10
    b.ne    9f
    umov    x11, v\n\().d[1]
    cmp     x11, x10
    b.ne    9f
    .endm

    .global fp_worker                   /* void fp_worker(TInt id, TUint64* iters, TUint64* errs): never returns */
fp_worker:
    add     x9, x0, #1
    lsl     x9, x9, #40
    movz    x10, #0xF00D, lsl #16
    orr     x9, x9, x10
    and     x12, x0, #3
    lsl     x12, x12, #22               /* FPCR.RMode = id & 3: a per-thread control value */
    msr     fpcr, x12
    LOADV 0
    LOADV 1
    LOADV 2
    LOADV 3
    LOADV 4
    LOADV 5
    LOADV 6
    LOADV 7
    LOADV 8
    LOADV 9
    LOADV 10
    LOADV 11
    LOADV 12
    LOADV 13
    LOADV 14
    LOADV 15
    LOADV 16
    LOADV 17
    LOADV 18
    LOADV 19
    LOADV 20
    LOADV 21
    LOADV 22
    LOADV 23
    LOADV 24
    LOADV 25
    LOADV 26
    LOADV 27
    LOADV 28
    LOADV 29
    LOADV 30
    LOADV 31
1:  CHECKV 0
    CHECKV 1
    CHECKV 2
    CHECKV 3
    CHECKV 4
    CHECKV 5
    CHECKV 6
    CHECKV 7
    CHECKV 8
    CHECKV 9
    CHECKV 10
    CHECKV 11
    CHECKV 12
    CHECKV 13
    CHECKV 14
    CHECKV 15
    CHECKV 16
    CHECKV 17
    CHECKV 18
    CHECKV 19
    CHECKV 20
    CHECKV 21
    CHECKV 22
    CHECKV 23
    CHECKV 24
    CHECKV 25
    CHECKV 26
    CHECKV 27
    CHECKV 28
    CHECKV 29
    CHECKV 30
    CHECKV 31
    mrs     x11, fpcr
    cmp     x11, x12
    b.ne    9f
    ldr     x11, [x1]
    add     x11, x11, #1
    str     x11, [x1]
    b       1b
9:  ldr     x11, [x2]                   /* a register lost its value across a switch */
    add     x11, x11, #1
    str     x11, [x2]
    b       fp_worker                   /* reload and continue (x0-x2 are untouched) */
