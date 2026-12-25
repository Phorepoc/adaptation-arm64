// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0
// stage2.h -- the stage 2 translation tables of one virtual machine (guest physical -> physical): a 39-bit guest
// physical space, 4 KB granule, walks start at level 1 with one 4 KB table (VTCR_EL2.T0SZ 25, SL0 1). Maps 2 MB blocks
// where the alignment allows it, else 4 KB pages. Pure logic: the pages come from the caller, no kernel calls, so the
// host unit test (tests/hyp) compiles this very file.
// Every change of a live table needs the caller's TLB maintenance (HYP_TLBI_IPA / HYP_TLBI_VM); a map over an existing
// different entry is refused, so invalid -> valid is the only change Map makes.
// Provenance: basis: Arm ARM (DDI 0487), VMSAv8-64 stage 2 descriptors, VTCR_EL2. derived: new code (Phorepoc).
//   not-read: KVM (GPL).
#ifndef __PHE_HYP_STAGE2_H__
#define __PHE_HYP_STAGE2_H__

typedef unsigned long long THvU64;

const int KS2Ok = 0, KS2NoMemory = -4, KS2Argument = -6, KS2Exists = -11, KS2NotFound = -1;	// the EKA2 error codes

const THvU64 KS2IpaSize = 1ull << 39;
// VTCR_EL2: RES1 bit 31, PS = 40 bits, 4 KB granule, inner shareable, write-back tables, SL0 = level 1, T0SZ = 25
const THvU64 KS2Vtcr = (1ull << 31) | (2ull << 16) | (3ull << 12) | (1ull << 10) | (1ull << 8) | (1ull << 6) | 25;

// attributes (descriptor bits)
const THvU64 KS2Ram = (0xFull << 2) | (3ull << 6) | (3ull << 8);					// normal write-back, read/write, inner shareable
const THvU64 KS2RamRo = (0xFull << 2) | (1ull << 6) | (3ull << 8);				// read only
const THvU64 KS2Device = (1ull << 2) | (3ull << 6) | (1ull << 54);				// device-nGnRE, read/write, never executed

struct SHvPages
	{
	// a zeroed 4 KB page for a table: its physical address in aPa, its address here as the result; 0 = none left
	THvU64* (*iAlloc)(void* aCtx, THvU64& aPa);
	THvU64* (*iVa)(void* aCtx, THvU64 aPa);				// the address of a page iAlloc returned
	void* iCtx;
	};

class THvStage2
	{
public:
	int Init(const SHvPages& aPages)
		{
		iPages = aPages; iLast = 0; iLastIpa = ~0ull;
		iRoot = iPages.iAlloc(iPages.iCtx, iRootPa);
		return iRoot ? KS2Ok : KS2NoMemory;
		}
	THvU64 RootPa() const { return iRootPa; }

	int Map(THvU64 aIpa, THvU64 aPa, THvU64 aSize, THvU64 aAttr)
		{
		if (((aIpa | aPa | aSize) & 0xFFF) || !aSize || aIpa >= KS2IpaSize || aSize > KS2IpaSize - aIpa || (aPa >> 48))
			return KS2Argument;
		while (aSize)
			{
			const bool block = !((aIpa | aPa) & (KBlock - 1)) && aSize >= KBlock;
			THvU64* t = Table(aIpa, block ? 2 : 3, true);
			if (!t) return iError;
			const THvU64 step = block ? KBlock : KPage;
			THvU64& e = t[Index(aIpa, block ? 2 : 3)];
			const THvU64 v = aPa | aAttr | KAf | (block ? 1 : 3);
			if (e && e != v) return KS2Exists;
			e = v;
			aIpa += step; aPa += step; aSize -= step;
			}
		return KS2Ok;
		}

	// removes 4 KB pages and whole 2 MB blocks; a range that cuts a block is refused before anything changes there
	int Unmap(THvU64 aIpa, THvU64 aSize)
		{
		if (((aIpa | aSize) & 0xFFF) || !aSize || aIpa >= KS2IpaSize || aSize > KS2IpaSize - aIpa)
			return KS2Argument;
		while (aSize)
			{
			THvU64* t2 = Table(aIpa, 2, false);
			THvU64 step = KPage;
			if (!t2)
				step = KBlock - (aIpa & (KBlock - 1));
			else
				{
				THvU64& e2 = t2[Index(aIpa, 2)];
				if (!e2)
					step = KBlock - (aIpa & (KBlock - 1));
				else if ((e2 & 3) == 1)
					{
					if ((aIpa & (KBlock - 1)) || aSize < KBlock) return KS2Argument;
					e2 = 0; step = KBlock;
					}
				else
					Table(aIpa, 3, false)[Index(aIpa, 3)] = 0;
				}
			if (step > aSize) step = aSize;
			aIpa += step; aSize -= step;
			}
		return KS2Ok;
		}

	// the walk the CPU does; aAttr gets the descriptor's attribute bits
	int Lookup(THvU64 aIpa, THvU64& aPa, THvU64& aAttr)
		{
		if (aIpa >= KS2IpaSize) return KS2Argument;
		THvU64* t = Table(aIpa, 2, false);
		if (!t) return KS2NotFound;
		THvU64 e = t[Index(aIpa, 2)], mask = KBlock - 1;
		if ((e & 3) == 3) { e = Table(aIpa, 3, false)[Index(aIpa, 3)]; mask = KPage - 1; }
		if (!(e & 1)) return KS2NotFound;
		aPa = (e & KPaMask & ~mask) | (aIpa & mask);
		aAttr = e & ~KPaMask & ~(KAf | 3);
		return KS2Ok;
		}
private:
	static const THvU64 KPage = 0x1000, KBlock = 0x200000, KAf = 1ull << 10, KPaMask = 0x0000FFFFFFFFF000ull;
	static unsigned Index(THvU64 aIpa, int aLevel) { return (unsigned)(aIpa >> (39 - 9 * aLevel)) & 511; }
	THvU64* Table(THvU64 aIpa, int aLevel, bool aMake)
		{
		if (aLevel == 3 && iLast && (aIpa >> 21) == iLastIpa) return iLast;
		THvU64* t = iRoot;
		for (int l = 1; l < aLevel; ++l)
			{
			THvU64& e = t[Index(aIpa, l)];
			if (!e)
				{
				if (!aMake) return 0;
				THvU64 pa;
				THvU64* n = iPages.iAlloc(iPages.iCtx, pa);
				if (!n) { iError = KS2NoMemory; return 0; }
				e = pa | 3;
				t = n;
				}
			else if ((e & 3) == 1) { iError = KS2Exists; return 0; }		// a block is there
			else t = iPages.iVa(iPages.iCtx, e & KPaMask);
			}
		if (aLevel == 3) { iLast = t; iLastIpa = aIpa >> 21; }
		return t;
		}
	SHvPages iPages;
	THvU64* iRoot;
	THvU64 iRootPa;
	THvU64* iLast;				// the level 3 table used last (tables are never freed before the machine is)
	THvU64 iLastIpa;
	int iError;
	};
#endif
