/* Portions Copyright (c) Nokia Corporation and/or its subsidiary(-ies)
 * Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

// variantmediadef.h -- the Phorepoc AArch64 LP64 board's local-media map (VariantMediaDefIncludePath).
// Derived from Syborg's variantmediadef.h (oss.FCL.sf.adapt.Qemu baseport/syborg/specific, EPL-1.0): the same guard,
// macro set and IRAM / NVMEM1 values, with Phorepoc's comments. No ATA disk on this architecture.
// Read by the unmodified drivers/medint/iram.cpp (the internal RAM drive).
//
// The internal RAM drive is LOCAL DRIVE 0. ESTART's auto-detect path (no ESTART.TXT) maps local
// drive 0 -> C: (DefaultLocalDrives[]) and, because DetectIRam recognises it, mounts elocal/FAT with
// FS_FORMAT_COLD: C: is volatile, and always there. A board's block device takes local drive 1 (below).
#ifndef __VARIANTMEDIADEF_H__
#define __VARIANTMEDIADEF_H__

#define IRAM_DRIVECOUNT 1
#define IRAM_DRIVELIST  0       // C:
#define IRAM_NUMMEDIA   1
#define IRAM_DRIVENAME "IRam"

// the board's block device (Syborg's REAL NVMemory media driver over it, the board layer's driver)
// = local drive 1; estart.txt mounts it as the persistent C: (the IRAM drive 0 becomes D:).
#define NVMEM1_DRIVECOUNT	1
#define NVMEM1_DRIVELIST	1
#define NVMEM1_NUMMEDIA		1
#define NVMEM1_DRIVENAME	"NVMem"

#endif  // __VARIANTMEDIADEF_H__
