/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: Apache-2.0 */

// variantmediadef.h -- the Phorepoc AArch64 LP64 board's local-media map (VariantMediaDefIncludePath; plan L7: a copy
// of the amd64 board's, this path owns its version; no ATA here, virtio-blk later).
// Read by the unmodified drivers/medint/iram.cpp (the internal RAM drive).
//
// The internal RAM drive is LOCAL DRIVE 0. ESTART's auto-detect path (no ESTART.TXT) maps local
// drive 0 -> C: (DefaultLocalDrives[]) and, because DetectIRam recognises it, mounts elocal/FAT with
// FS_FORMAT_COLD: C: is volatile, and always there (X4.17). The ATA disk (xk_ata.cpp, X4.22) is a
// second fixed medium whose partitions take local drives 1-4 -> D:, E:, ... (DetectELocal).
#ifndef __VARIANTMEDIADEF_H__
#define __VARIANTMEDIADEF_H__

#define IRAM_DRIVECOUNT 1
#define IRAM_DRIVELIST  0       // C:
#define IRAM_NUMMEDIA   1
#define IRAM_DRIVENAME "IRam"

// plan L7: the virtio-blk disk (board/am_virtblk.cpp: Syborg's REAL NVMemory media driver over virtio-blk, as on
// the 32-bit virt port) = local drive 1; estart.txt mounts it as the persistent C: (the IRAM drive 0 becomes D:).
#define NVMEM1_DRIVECOUNT	1
#define NVMEM1_DRIVELIST	1
#define NVMEM1_NUMMEDIA		1
#define NVMEM1_DRIVENAME	"NVMem"

#endif  // __VARIANTMEDIADEF_H__
