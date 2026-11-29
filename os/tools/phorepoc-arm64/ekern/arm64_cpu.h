/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

/* arm64_cpu.h -- the AArch64 CPU feature macros. A 2010 ARM build gets these from nk_cpu.h (selected by a
 * __CPU_<core> macro from the variant.mmh); AArch64 has no entry there, so this header is force-included
 * (-include) by the arm64 kernel builds, the way a variant.mmh MACRO list would add them.
 * Provenance: basis: include/nkern/nk_cpu.h (EPL-1.0: the macro NAMES and their meaning); Arm ARM D8 (the table
 *   walker reads through the data caches when TCR_EL1.IRGN/ORGN = WB). derived: new (our own). not-read: n/a. */
#ifndef __PHOREPOC_ARM64_CPU_H__
#define __PHOREPOC_ARM64_CPU_H__
#define __CPU_HAS_MMU
#define __CPU_HAS_CACHE
#define __CPU_CACHE_PHYSICAL_TAG
#define __CPU_MEMORY_TYPE_REMAPPING                 /* MAIR_EL1 */
#define __CPU_SUPPORTS_PAGE_TABLE_WALK_TO_L1_CACHE  /* a PTE write needs only a DSB, no cache clean */
#define __CPU_PAGE_TABLES_FULLY_CACHED              /* page tables + directories mapped Normal WB like the walks (TCR_EL1); without it the
                                                       flexible model maps them uncached and the walker reads stale lines (P64-3, the A53) */
#define __BROADCAST_CACHE_MAINTENANCE__             /* DC/IC/TLBI ...IS reach every core in the Inner Shareable domain */
#endif
