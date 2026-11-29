/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */
/* boot_hooks.inc -- the hook points of the generic bootstrap (boot.S) and AP entry (smp_entry.S). A SoC layer may
 * supply soc_boot.inc and a board layer board_boot.inc (found through the -I paths of its board.env BOARD_DEFS); each
 * defines the macros it replaces and says so with a HAVE_<macro> define. Defaults:
 *   EL2_SETUP        the EL2 state before the drop to EL1: HCR_EL2.RW, EL1 owns the timer, no virtual offset.
 *                    Clobbers x1, x2. A SoC whose firmware leaves more EL2 state UNKNOWN sets it all here.
 *   BOOT_EXTRA_MAPS  more 1 GB L1 block entries after the generic two (PA 0-1 GB device, 1-2 GB normal); called once
 *                    per table with x1 = the table, x3 = the device descriptor, x4 = the normal descriptor of PA 1 GB.
 *                    Clobbers x5. Default: none.
 *   BOOT_MARK n      a progress mark (n = 1 entry, 2 at EL1, 3 MMU on, still at the identity address). Clobbers
 *                    x1-x3. Default: none.
 * Provenance: basis: Arm ARM (DDI 0487) D13 (HCR_EL2, CNTHCTL_EL2). derived: new code (Phorepoc). */
#if defined(__has_include)
#if __has_include("soc_boot.inc")
#include "soc_boot.inc"
#endif
#if __has_include("board_boot.inc")
#include "board_boot.inc"
#endif
#endif

#ifndef HAVE_EL2_SETUP
    .macro  EL2_SETUP
    mov     x1, #(1 << 31)              /* HCR_EL2.RW: EL1 is AArch64 */
    msr     hcr_el2, x1
    mov     x1, #3                      /* CNTHCTL_EL2: EL1 owns the physical timer + counter */
    msr     cnthctl_el2, x1
    msr     cntvoff_el2, xzr
    .endm
#endif
#ifndef HAVE_BOOT_EXTRA_MAPS
    .macro  BOOT_EXTRA_MAPS
    .endm
#endif
#ifndef HAVE_BOOT_MARK
    .macro  BOOT_MARK n
    .endm
#endif

/* SCTLR_EL1 with the MMU and caches off and every RES1 bit set (bits 29:28, 23:22, 20, 11): its reset value is
 * UNKNOWN on silicon, so it is written whole, never read-modify-written */
#define SCTLR_EL1_RES1 0x30D00800
