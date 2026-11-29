/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

// system.h stand-in (with syborg.h) for the REAL Syborg NVMemory media driver on the AArch64 LP64 board (plan L7):
// the driver includes them for its register helpers, which am_virtblk.cpp replaces (ReadReg/WriteReg/EIntNVMemoryDevice).
// Provenance: basis: none (our own). derived: our own. not-read: n/a.
#ifndef __PHE_ARM64_SYBORG_STANDIN_H__
#define __PHE_ARM64_SYBORG_STANDIN_H__
_LIT(KPddName, "Comm.SYBORG_SERIAL");	// the serial PDD's name (Syborg's system.h)
#endif
