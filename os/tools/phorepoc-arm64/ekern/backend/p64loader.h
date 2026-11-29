/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

// p64loader.h -- rung L6: the kernel-side P64Image (Phorepoc64, the LP64 E32Image variant,
// decision D1) reader: header checks, the 64-bit relocation pass, the 8-byte export directory. Freestanding: no
// kernel object is touched, so the same code runs in the code-seg path, in the bootstrap's ROM builder and in the
// tests/lp64/p64loader host test.
// Provenance: basis: the P64Image format as emitted by our emitter/p64image.py (itself from the 2010 E32Image
// header/relocation model, EPL, field layout only). derived: new code (our own). not-read: elf2e32, GPL loaders.
#ifndef __P64LOADER_H__
#define __P64LOADER_H__

typedef unsigned char p64_u8;
typedef unsigned short p64_u16;
typedef unsigned int p64_u32;
typedef unsigned long long p64_u64;

const p64_u32 KP64Signature		= 0x34364850u;	// "PH64"
const p64_u16 KP64CpuArmV8A64	= 0x2003;
const p64_u32 KP64FlagLP64		= 0x00008000u;
const p64_u32 KP64CrcInit		= 0xC90FDAA2u;
const p64_u16 KP64RelocText64	= 0x4000;		// 64-bit word + code delta
const p64_u16 KP64RelocData64	= 0x5000;		// 64-bit word + data delta

enum TP64Error
	{
	EP64Ok = 0,
	EP64ErrTooShort = -1,
	EP64ErrSignature = -2,
	EP64ErrCpu = -3,
	EP64ErrNotLP64 = -4,
	EP64ErrHeaderCrc = -5,
	EP64ErrBounds = -6,
	EP64ErrRelocType = -7,		// a 32-bit (or unknown) relocation type in a v64 image
	EP64ErrRelocCount = -8,
	EP64ErrImports = -9			// an import the resolver cannot satisfy (L8; L6: any import)
	};

struct SP64Info
	{
	p64_u32 iUid1, iUid2, iUid3;
	p64_u32 iFlags;
	p64_u32 iCodeSize, iTextSize, iDataSize, iBssSize;
	p64_u32 iEntryPoint;			// offset from the start of the code section
	p64_u32 iCodeBase, iDataBase;	// link-time bases (32-bit, low window)
	p64_u32 iExportDirOffset, iExportDirCount;	// file offset of entry 1, entries are 8 bytes
	p64_u32 iCodeOffset, iDataOffset, iImportOffset;
	p64_u32 iCodeRelocOffset, iDataRelocOffset;
	p64_u32 iHeapMin, iHeapMax, iStackSize;
	p64_u32 iImportBlocks;			// DLLs imported from (L8: P64Import resolves them)
	p64_u32 iExceptionDescriptor;	// (2026-11-27) E32ImageHeaderV's: code offset | 1 of the image's {eh_frame_hdr, end,
									// code start, code end} (p64image.py), 0 = none; UserSvr::ExceptionDescriptor -> pheeh
	};

// Check the header (signature, CPU, LP64 flag, header CRC, section bounds) and fill aInfo.
int P64Parse(const p64_u8* aImage, p64_u32 aLength, SP64Info& aInfo);

// Copy code and data out of the image into the run buffers (aCode: iCodeSize bytes; aData: iDataSize + iBssSize,
// .bss zeroed) and apply both relocation sections for the given run addresses. Words are 64-bit, deltas 64-bit.
int P64Load(const p64_u8* aImage, const SP64Info& aInfo, p64_u8* aCode, p64_u64 aCodeRun, p64_u8* aData, p64_u64 aDataRun);

// L8: resolve the imports into the LOADED buffers (after P64Load): aResolve(dll name, ordinal) returns the export's
// run address, 0 = unresolved (-> EP64ErrImports).
typedef p64_u64 (*TP64Resolve)(const char* aDll, p64_u32 aOrdinal, void* aCtx);
int P64Import(const p64_u8* aImage, p64_u32 aLength, const SP64Info& aInfo, p64_u8* aCode, p64_u8* aData,
	TP64Resolve aResolve, void* aCtx);
// Export aOrdinal (1-based) of a LOADED code buffer: the relocated run address, 0 if out of range.
p64_u64 P64Export(const p64_u8* aLoadedCode, const SP64Info& aInfo, p64_u32 aOrdinal);

// The run address of the entry point.
inline p64_u64 P64Entry(const SP64Info& aInfo, p64_u64 aCodeRun) { return aCodeRun + aInfo.iEntryPoint; }

#endif
