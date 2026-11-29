// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// p64loader.cpp -- rung L6: the kernel-side P64Image reader (see p64loader.h).
// Provenance: basis: the P64Image format as emitted by our emitter/p64image.py (header word layout of the 2010
// E32Image, f32image.h, EPL, read for field offsets only; the "PH64" signature, CPU 0x2003, the LP64 flag and the
// 0x4000/0x5000 relocation types are ours, D1). derived: new code (our own). not-read: elf2e32, GPL loaders.
#include "p64loader.h"

static inline p64_u32 Rd32(const p64_u8* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((p64_u32)p[3] << 24); }
static inline p64_u16 Rd16(const p64_u8* p) { return (p64_u16)(p[0] | (p[1] << 8)); }
static inline p64_u64 Rd64(const p64_u8* p) { return Rd32(p) | ((p64_u64)Rd32(p + 4) << 32); }
static inline void Wr64(p64_u8* p, p64_u64 v) { for (int i = 0; i < 8; ++i) p[i] = (p64_u8)(v >> (8 * i)); }

// The E32Image header CRC: reflected CRC-32 (0xEDB88320), register starting at 0, no final inversion -- the same
// value as emitter/e32image.py mem_crc32() -- over the header with iHeaderCrc set to KP64CrcInit.
static p64_u32 HeaderCrc(const p64_u8* aImage, p64_u32 aLength)
	{
	p64_u32 c = 0;
	for (p64_u32 i = 0; i < aLength; ++i)
		{
		p64_u8 b = aImage[i];
		if (i >= 0x14 && i < 0x18)
			b = (p64_u8)(KP64CrcInit >> (8 * (i - 0x14)));
		c ^= b;
		for (int k = 0; k < 8; ++k)
			c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
		}
	return c;
	}

static inline bool Inside(p64_u32 aOff, p64_u32 aSize, p64_u32 aLength)
	{
	return aOff <= aLength && aSize <= aLength - aOff;
	}

int P64Parse(const p64_u8* aImage, p64_u32 aLength, SP64Info& aInfo)
	{
	if (aLength < 0x7C + 4)
		return EP64ErrTooShort;
	const p64_u8* h = aImage;
	if (Rd32(h + 0x10) != KP64Signature)
		return EP64ErrSignature;
	if (Rd16(h + 0x7A) != KP64CpuArmV8A64)
		return EP64ErrCpu;
	aInfo.iUid1 = Rd32(h + 0x00); aInfo.iUid2 = Rd32(h + 0x04); aInfo.iUid3 = Rd32(h + 0x08);
	aInfo.iFlags = Rd32(h + 0x2C);
	if (!(aInfo.iFlags & KP64FlagLP64))
		return EP64ErrNotLP64;
	aInfo.iCodeSize = Rd32(h + 0x30); aInfo.iDataSize = Rd32(h + 0x34);
	aInfo.iHeapMin = Rd32(h + 0x38); aInfo.iHeapMax = Rd32(h + 0x3C); aInfo.iStackSize = Rd32(h + 0x40);
	aInfo.iBssSize = Rd32(h + 0x44); aInfo.iEntryPoint = Rd32(h + 0x48);
	aInfo.iCodeBase = Rd32(h + 0x4C); aInfo.iDataBase = Rd32(h + 0x50);
	const p64_u32 dllRefs = Rd32(h + 0x54);
	aInfo.iExportDirOffset = Rd32(h + 0x58); aInfo.iExportDirCount = Rd32(h + 0x5C);
	aInfo.iTextSize = Rd32(h + 0x60); aInfo.iCodeOffset = Rd32(h + 0x64); aInfo.iDataOffset = Rd32(h + 0x68);
	aInfo.iImportOffset = Rd32(h + 0x6C);
	aInfo.iCodeRelocOffset = Rd32(h + 0x70); aInfo.iDataRelocOffset = Rd32(h + 0x74);
	// (2026-11-27) header V's iExceptionDescriptor (+0x90: 0x80 + SSecurityInfo), valid with bit 0 (f32image.h)
	aInfo.iExceptionDescriptor = aInfo.iCodeOffset >= 0x94 ? Rd32(h + 0x90) : 0;
	if (!(aInfo.iExceptionDescriptor & 1) || aInfo.iExceptionDescriptor == 0xffffffffu) aInfo.iExceptionDescriptor = 0;
	if (!Inside(0, aInfo.iCodeOffset, aLength) || HeaderCrc(aImage, aInfo.iCodeOffset) != Rd32(h + 0x14))
		return EP64ErrHeaderCrc;
	if (!Inside(aInfo.iCodeOffset, aInfo.iCodeSize, aLength) || aInfo.iTextSize > aInfo.iCodeSize)
		return EP64ErrBounds;
	if (aInfo.iDataOffset && !Inside(aInfo.iDataOffset, aInfo.iDataSize, aLength))
		return EP64ErrBounds;
	if (aInfo.iEntryPoint >= aInfo.iCodeSize)
		return EP64ErrBounds;
	if (aInfo.iExportDirCount)
		{
		if (aInfo.iExportDirOffset < aInfo.iCodeOffset || (aInfo.iExportDirOffset - aInfo.iCodeOffset) & 7 ||
			!Inside(aInfo.iExportDirOffset - aInfo.iCodeOffset, aInfo.iExportDirCount * 8, aInfo.iCodeSize))
			return EP64ErrBounds;
		}
	aInfo.iImportBlocks = dllRefs;	// resolved by P64Import (L8); a caller that cannot must refuse the image
	return EP64Ok;
	}

// One relocation section: [size][count] then per-4 KB blocks [page base][block size][u16 entries...]
static int Relocate(const p64_u8* aImage, p64_u32 aOff, p64_u8* aBuf, p64_u32 aBufSize, p64_u64 aCodeDelta,
	p64_u64 aDataDelta)
	{
	if (!aOff)
		return EP64Ok;
	const p64_u32 size = Rd32(aImage + aOff), count = Rd32(aImage + aOff + 4);
	const p64_u8* p = aImage + aOff + 8;
	const p64_u8* end = p + size;
	p64_u32 done = 0;
	while (p < end)
		{
		const p64_u32 page = Rd32(p), blockSize = Rd32(p + 4);
		if (blockSize < 8 || p + blockSize > end)
			return EP64ErrBounds;
		for (p64_u32 k = 8; k + 2 <= blockSize; k += 2)
			{
			const p64_u16 e = Rd16(p + k);
			if (!e)
				continue;					// padding
			const p64_u16 type = e & 0xF000;
			const p64_u32 at = page + (e & 0x0FFF);
			if (type != KP64RelocText64 && type != KP64RelocData64)
				return EP64ErrRelocType;
			if (at > aBufSize || aBufSize - at < 8)
				return EP64ErrBounds;
			Wr64(aBuf + at, Rd64(aBuf + at) + (type == KP64RelocText64 ? aCodeDelta : aDataDelta));
			++done;
			}
		p += blockSize;
		}
	return done == count ? EP64Ok : EP64ErrRelocCount;
	}

int P64Load(const p64_u8* aImage, const SP64Info& aInfo, p64_u8* aCode, p64_u64 aCodeRun, p64_u8* aData, p64_u64 aDataRun)
	{
	for (p64_u32 i = 0; i < aInfo.iCodeSize; ++i)
		aCode[i] = aImage[aInfo.iCodeOffset + i];
	for (p64_u32 i = 0; i < aInfo.iDataSize; ++i)
		aData[i] = aInfo.iDataOffset ? aImage[aInfo.iDataOffset + i] : 0;
	for (p64_u32 i = 0; i < aInfo.iBssSize; ++i)
		aData[aInfo.iDataSize + i] = 0;
	const p64_u64 cd = aCodeRun - aInfo.iCodeBase, dd = aDataRun - aInfo.iDataBase;
	int r = Relocate(aImage, aInfo.iCodeRelocOffset, aCode, aInfo.iCodeSize, cd, dd);
	if (r == EP64Ok)
		r = Relocate(aImage, aInfo.iDataRelocOffset, aData, aInfo.iDataSize, cd, dd);
	return r;
	}

p64_u64 P64Export(const p64_u8* aLoadedCode, const SP64Info& aInfo, p64_u32 aOrdinal)
	{
	if (aOrdinal < 1 || aOrdinal > aInfo.iExportDirCount)
		return 0;
	return Rd64(aLoadedCode + (aInfo.iExportDirOffset - aInfo.iCodeOffset) + 8 * (aOrdinal - 1));
	}

// L8: the import section (emitter/p64image.py): [u32 blocks] then per DLL [u32 name length][name, 4-aligned]
// [u32 n][n x (u32 site, u32 ordinal)]; site = code offset, bit 31 = data offset; the word holds the addend.
int P64Import(const p64_u8* aImage, p64_u32 aLength, const SP64Info& aInfo, p64_u8* aCode, p64_u8* aData,
	TP64Resolve aResolve, void* aCtx)
	{
	if (!aInfo.iImportBlocks)
		return EP64Ok;
	p64_u32 p = aInfo.iImportOffset + 4;
	for (p64_u32 b = 0; b < aInfo.iImportBlocks; ++b)
		{
		if (!Inside(p, 4, aLength))
			return EP64ErrBounds;
		const p64_u32 nl = Rd32(aImage + p);
		char name[64];
		if (nl >= sizeof(name) || !Inside(p + 4, nl, aLength))
			return EP64ErrBounds;
		for (p64_u32 i = 0; i < nl; ++i)
			name[i] = (char)aImage[p + 4 + i];
		name[nl] = 0;
		p += 4 + ((nl + 3) & ~3u);
		if (!Inside(p, 4, aLength))
			return EP64ErrBounds;
		const p64_u32 n = Rd32(aImage + p);
		p += 4;
		if (!Inside(p, n * 8, aLength))
			return EP64ErrBounds;
		for (p64_u32 i = 0; i < n; ++i, p += 8)
			{
			const p64_u32 site = Rd32(aImage + p), ord = Rd32(aImage + p + 4);
			const p64_u64 a = aResolve(name, ord, aCtx);
			if (!a)
				return EP64ErrImports;
			p64_u8* w;
			if (site & 0x80000000u)
				{
				if ((site & 0x7FFFFFFFu) + 8 > aInfo.iDataSize)
					return EP64ErrBounds;
				w = aData + (site & 0x7FFFFFFFu);
				}
			else
				{
				if (site + 8 > aInfo.iCodeSize)
					return EP64ErrBounds;
				w = aCode + site;
				}
			Wr64(w, Rd64(w) + a);
			}
		}
	return EP64Ok;
	}
