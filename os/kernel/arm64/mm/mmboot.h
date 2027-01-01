// Copyright (c) 1998-2009 Nokia Corporation and/or its subsidiary(-ies).
// All rights reserved.
// This component and the accompanying materials are made available
// under the terms of the License "Eclipse Public License v1.0"
// which accompanies this distribution, and is available
// at the URL "http://www.eclipse.org/legal/epl-v10.html".
//
// Initial Contributors:
// Nokia Corporation - initial contribution.
//
// Contributors: Phorepoc (AArch64 LP64 sibling, 2026-11-16)
//
// Description:
// Phorepoc AArch64 (LP64) sibling of include/memmodel/epoc/flexible/x86/mmboot.h, selected by include order.
// Provenance: basis: the 2010 flexible x86 mmboot.h + our amd64 x64mm/mmboot.h (EPL-1.0, the constant NAMES and
//   the two-level PDE/PTE shape); Arm ARM the LP64 layout (VMSAv8-64, 4 KB granule: descriptor bits). derived: adapted.
//   not-read: Linux arch/arm64 pgtable headers (GPL).
//
// The address map:
//  * TTBR0 (user, per OS ASID): [4 GB, 8 GB) (the LP64 layout: the low 4 GB unmapped), the 32-bit map's shape moved up 4 GB. The flexible model's per-ASID
//    "page directory" = the 4 level-2 tables that cover it (2048 PDEs, 16 KB); a fixed level-1 table per ASID
//    points at them (the arch code, xmmu.cpp, keeps that one).
//  * TTBR1 (kernel): the 4 GB kernel-object window [KLp64KernelVaBase, +4 GB) (the LP64 design rule) holds the whole
//    kernel map: device IO, the kernel image, heaps, stacks, chunks, page tables. The kernel PD is the same
//    shape: 2048 PDEs indexed by the offset into the window.
//  * Physical RAM is NOT limited by either window.

/**
 @file
 @publishedPartner
 @prototype
*/
#ifndef __MMBOOT_H__
#define __MMBOOT_H__

#ifndef KLp64KernelVaBase
#define KLp64KernelVaBase 0xFFFFFF8000000000UL
#endif
#define __K(o)	((TLinAddr)(KLp64KernelVaBase + (o)))

// User (TTBR0) linear addresses -- the LP64 user address map: the low 4 GB of every
// address space stays UNMAPPED (reserved for SoP64; it is also the trap for pointers truncated to 32 bits). The
// 32-bit map's shape moves up by 4 GB into the user window [KUserWindowBase, +4 GB), which the per-ASID page
// directory covers (2048 PDEs; xmmu.h PageDirectoryEntry indexes it by the window offset).
const TLinAddr KUserWindowBase			=0x100000000ul;
#define __U(o)	((TLinAddr)(KUserWindowBase + (o)))
const TLinAddr KUserLocalDataBase		=__U(0x00400000u);
const TLinAddr KUserLocalDataEnd		=__U(0x80000000u);

/** Everything above here is global (visible to all processes).*/
const TLinAddr KGlobalMemoryBase		=__U(0x80000000u);
const TLinAddr KRomLinearBase			=__U(0x80000000u);

/** Everything below here has user access permissions, everything above is supervisor only. */
const TLinAddr KUserMemoryLimit			=__U(0x100000000ul);	// the end of the user window (8 GB)

/** Each program's own large region, for what does not fit below KGlobalMemoryBase (level-1 entries 8 to 511): local data like
    KUserLocalDataBase..KUserLocalDataEnd. Its page directories are made on demand (mpdalloc.cpp). */
const TLinAddr KUserLargeBase			=0x200000000ul;
const TLinAddr KUserLargeEnd			=0x8000000000ul;

/** True for an address in the large region of a program: user memory, and its own like KUserLocalDataBase..KUserLocalDataEnd. */
inline TBool IsLargeAddress(TLinAddr aAddr)
	{ return aAddr-KUserLargeBase < KUserLargeEnd-KUserLargeBase; }

/** True if all of aAddr..aEnd (the first address after it) can be user memory. */
inline TBool IsUserRange(TLinAddr aAddr, TLinAddr aEnd)
	{ return aEnd>=aAddr && ((aAddr>=KUserWindowBase && aEnd<=KUserMemoryLimit) || (aAddr>=KUserLargeBase && aEnd<=KUserLargeEnd)); }

// Kernel (TTBR1) linear addresses: offsets into the kernel-object window
const TLinAddr KPrimaryIOBase			=__K(0x00000000u);	// a generic arm64 board devices (PA < 1 GB), mapped 1:1 into the window
const TLinAddr KPrimaryIOEnd			=__K(0x40000000u);
const TLinAddr KKernelImageBase			=__K(0x40000000u);	// the RAM linear map the bootstrap made (kernel image at +0x80000)
const TLinAddr KKernelSectionBase		=__K(0x00000000u);	// starts at the primary I/O region (DAddressSpace::Init2 allocates it from the kernel section); heaps, stacks, chunks above it
const TLinAddr KKernelDataBase			=__K(0x80000000u);
const TLinAddr KKernelSectionEnd		=__K(0xE0000000u);

const TLinAddr KSuperPageLinAddr		=__K(0xF0000000u);
const TLinAddr KMachineConfigLinAddr	=__K(0xF0000800u);
const TLinAddr KPageInfoMap				=__K(0xF0010000u);
const TLinAddr KTempAddr				=__K(0xF0080000u);
const TLinAddr KTempAddrEnd				=__K(0xF0100000u);

const TLinAddr KPageTableInfoBase		=__K(0xF0C00000u);
const TLinAddr KPageTableInfoEnd		=__K(0xF1000000u);
const TLinAddr KPageArraySegmentBase	=__K(0xF1000000u);
const TLinAddr KPageArraySegmentEnd		=__K(0xF4000000u);	// (a segment books 64 KB in 136 bytes: room for 22 GB)
const TLinAddr KPageInfoLinearBase		=__K(0xE0000000u);	// 256 MB = SPageInfos for 16 GB of RAM (64 B per 4 KB page); mapped only for present RAM
const TLinAddr KPageInfoLinearEnd		=__K(0xF0000000u);

const TLinAddr KPageDirectoryBase		=__K(0xF4000000u);	// KNumOsAsids user PDs (16 KB each), then the kernel PD
const TLinAddr KPageDirectoryEnd		=__K(0xF4404000u);	// KNumOsAsids (256) user PDs + the kernel window PD = 4.1 MB over 3 chunks (LP64)

const TLinAddr KIPCAlias				=__K(0xF6000000u);
const TLinAddr KIPCAliasAreaSize		=0x02000000u;

const TLinAddr KPageTableBase			=__K(0xF8000000u);
const TLinAddr KPageTableEnd			=__K(0xFF000000u);

// Geometry: 4 KB granule. A page table (level 3) = 512 x 8-byte PTEs = one page = 2 MB of VA (a "chunk").
#ifndef __KPAGESIZE_DEFINED__
const TInt KPageShift=12;
const TInt KPageSize=1<<KPageShift;
const TInt KPageMask=KPageSize-1;
#define __KPAGESIZE_DEFINED__
#endif
const TInt KChunkShift=21;
const TInt KChunkSize=1<<KChunkShift;
const TInt KChunkMask=KChunkSize-1;
const TInt KPageTableShift=KChunkShift-KPageShift+3;
const TInt KPageTableSize=1<<KPageTableShift;
const TInt KPageTableMask=KPageTableSize-1;
const TInt KPtClusterShift=KPageShift-KPageTableShift;
const TInt KPtClusterSize=1<<KPtClusterShift;
const TInt KPtClusterMask=KPtClusterSize-1;
const TInt KPtBlockShift=KPageShift-5;					/**< @internalTechnology */	// sizeof(SPageTableInfo)=32 under LP64 (fix LP64)
const TInt KPtBlockSize=1<<KPtBlockShift;				/**< @internalTechnology */
const TInt KPtBlockMask=KPtBlockSize-1;					/**< @internalTechnology */
const TInt KPagesInPDEShift=KChunkShift-KPageShift;
const TInt KPagesInPDE=1<<KPagesInPDEShift;
const TInt KPagesInPDEMask=KPagesInPDE-1;

const TInt KPageDirectoryShift=32-KChunkShift+3;		// a 4 GB window = 2048 PDEs x 8 bytes = 16 KB
const TInt KPageDirectorySize=1<<KPageDirectoryShift;
const TInt KPageDirectoryMask=KPageDirectorySize-1;

const TInt KNumOsAsids=256;								// 8-bit ASIDs (TCR_EL1.AS = 0): a booted S^3 runs well over 64 processes
const TUint KKernelOsAsid=0;

// VMSAv8-64 descriptor bits (Arm ARM the LP64 layout.3). The x86 names are kept where the neutral code uses them.
const TUint64 KPdePtePresent		=0x1;					// bit 0: valid
const TUint64 KDescTableOrPage		=0x2;					// bit 1: L2 = table (0 = block); L3 = page (must be 1)
const TUint64 KDescAttrIdxShift		=2;						// AttrIndx[2:0] (bits 4:2) -> MAIR_EL1
const TUint64 KDescAttrDevice		=0ul<<2;				// MAIR attr0 = Device-nGnRnE (as the bootstrap)
const TUint64 KDescAttrNormal		=1ul<<2;				// MAIR attr1 = Normal WB
const TUint64 KDescAttrNormalNC		=2ul<<2;				// MAIR attr2 = Normal non-cacheable
const TUint64 KPdePteUser			=1ul<<6;				// AP[1]: EL0 access
const TUint64 KDescReadOnly			=1ul<<7;				// AP[2]: read-only
const TUint64 KDescInnerShareable	=3ul<<8;				// SH[1:0]
const TUint64 KPdePteAccessed		=1ul<<10;				// AF (no hardware AF update: set at map time)
const TUint64 KDescNotGlobal		=1ul<<11;				// nG: per-ASID (the inverse of x86 G)
const TUint64 KDescPXN				=1ul<<53;
const TUint64 KDescUXN				=1ul<<54;
const TUint64 KPdePteWrite			=1ul<<55;				// software bit: "writable" (AP[2] clear), kept for the neutral code
const TUint64 KPdePteDirty			=1ul<<56;				// software bit

const TUint64 KPdePtePhysAddrMask		=0x0000FFFFFFFFF000ul;	// OA[47:12]
const TUint64 KPdeLargePagePhysAddrMask	=0x0000FFFFFFE00000ul;	// a 2 MB block
const TUint64 KPdeUnallocatedEntry=0;
const TUint64 KPteUnallocatedEntry=0;
const TUint64 KPdeMatchMask=KPdePteAccessed|KPdePteDirty|KPdePteUser|KPdePteWrite;
const TUint64 KPteMatchMask=KPdePteAccessed|KPdePteDirty;

const TInt KPageInfoShift = 6;							// sizeof(SPageInfo)=64 under LP64 (fix LP64)

const TInt KPageColourShift=0;
const TInt KPageColourCount=(1<<KPageColourShift);
const TInt KPageColourMask=KPageColourCount-1;

#undef __K
#endif	// __MMBOOT_H__
