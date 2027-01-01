// Portions Copyright (c) Nokia Corporation and/or its subsidiary(-ies)
// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later
// xa_mmu.cpp -- Phorepoc AArch64 (LP64): the arch half of the flexible memory model (the sibling of
// memmodel/epoc/flexible/mmu/{x86,arm}/xmmu.cpp) + TLB and cache maintenance, over VMSAv8-64 descriptors
// (ekern/mm/mmboot.h, xmmu.h). Adapted from our amd64 x64mm/xmmu.cpp (same functions, AArch64 descriptor bits).
// Provenance: basis: our x64mm/xmmu.cpp (EPL-1.0 derived); Arm ARM the LP64 layout (descriptors), the LP64 layout.7 (TLBI), C5.3 (DC/IC).
//   derived: adapted. not-read: Linux arch/arm64 (GPL). TODO = honest first cut.
#include "memmodel.h"
#include "mm.h"
#include "mmu.h"
#include "mpager.h"
#include "cache_maintenance.h"
#include "cache_maintenance.inl"
#include <kernel/cache.h>

/******************************************************************************
 * TLB maintenance. aLinAddrAndAsid = page address | OS ASID in the page-offset bits (the flexible model's
 * encoding). TLBI ...IS broadcasts to every core in the Inner Shareable domain: no IPIs.
 ******************************************************************************/
static inline TUint64 TlbiArg(TLinAddr aLinAddrAndAsid)
	{
	TUint64 asid = aLinAddrAndAsid & KPageMask;
	return ((aLinAddrAndAsid >> KPageShift) & 0xFFFFFFFFFFFull) | (asid << 48);
	}
// SoP64 (sop64.md S3): a 32-bit process sees its user window [4 GB, 8 GB) again at [0, 4 GB) (board_switch_as), so a
// page's TLB entry may be cached under either VA: invalidate the low mirror too (same ASID).
static inline TBool InUserWindow(TLinAddr aLinAddrAndAsid)
	{ return (aLinAddrAndAsid >> 32) == 1; }
void DoInvalidateTLBForPage(TLinAddr aLinAddrAndAsid)
	{
	__asm__ __volatile__("dsb ishst; tlbi vae1, %0; dsb ish; isb" : : "r"(TlbiArg(aLinAddrAndAsid)) : "memory");
	if (InUserWindow(aLinAddrAndAsid))
		__asm__ __volatile__("dsb ishst; tlbi vae1, %0; dsb ish; isb" : : "r"(TlbiArg(aLinAddrAndAsid - ((TLinAddr)1 << 32))) : "memory");
	}
void DoInvalidateTLB()
	{ __asm__ __volatile__("dsb ishst; tlbi vmalle1; dsb ish; isb" ::: "memory"); }
// Threads that are copying between two programs (DMemModelThread::Alias), on all CPUs; changed under the MMU lock.
static volatile TInt LiveAliases;
// A thread on any CPU may be copying to or from the page at the alias of its page table, which has the same offset in its chunk.
// The caller's DSB ISH orders the change of the entry before this read; Alias() counts itself in before it uses the entry.
static inline void InvalidateAliasesOfPage(TLinAddr aLinAddr)
	{
	if (!LiveAliases)
		return;
	for (TInt i = NKern::NumberOfCpus() - 1; i >= 0; --i)
		{
		const TLinAddr a = KIPCAlias + ((TLinAddr)i << KChunkShift) + (aLinAddr & KChunkMask);
		__asm__ __volatile__("tlbi vaae1is, %0" : : "r"((a >> KPageShift) & 0xFFFFFFFFFFFul) : "memory");
		}
	__asm__ __volatile__("dsb ish; isb" ::: "memory");
	}
void InvalidateTLBForPage(TLinAddr aLinAddrAndAsid)
	{
	__asm__ __volatile__("dsb ishst; tlbi vae1is, %0; dsb ish; isb" : : "r"(TlbiArg(aLinAddrAndAsid)) : "memory");
	if (InUserWindow(aLinAddrAndAsid))
		__asm__ __volatile__("dsb ishst; tlbi vae1is, %0; dsb ish; isb" : : "r"(TlbiArg(aLinAddrAndAsid - ((TLinAddr)1 << 32))) : "memory");
	InvalidateAliasesOfPage(aLinAddrAndAsid);
	}
void InvalidateTLB()
	{ __asm__ __volatile__("dsb ishst; tlbi vmalle1is; dsb ish; isb" ::: "memory"); }
void InvalidateTLBForAsid(TUint aAsid)
	{ __asm__ __volatile__("dsb ishst; tlbi aside1is, %0; dsb ish; isb" : : "r"((TUint64)aAsid << 48) : "memory"); }
// the table walker reads through the caches (arm64_cpu.h): a DSB makes a descriptor write visible
void SinglePdeUpdated(TPde*)
	{ __asm__ __volatile__("dsb ishst" ::: "memory"); }

/******************************************************************************
 * Cache maintenance by VA (DC CVAC / CIVAC / CVAU, IC IVAU), line size from CTR_EL0.
 ******************************************************************************/
static inline TUint DLine() { TUint64 c; __asm__("mrs %0, ctr_el0" : "=r"(c)); return 4u << ((c >> 16) & 15); }
static inline TUint ILine() { TUint64 c; __asm__("mrs %0, ctr_el0" : "=r"(c)); return 4u << (c & 15); }
#define A64_DC_RANGE(op, base, size) do { TUint l = DLine(); TLinAddr a = (base) & ~(TLinAddr)(l-1); \
	for (; a < (base)+(size); a += l) __asm__ __volatile__("dc " op ", %0" : : "r"(a) : "memory"); \
	__asm__ __volatile__("dsb ish" ::: "memory"); } while (0)

void CacheMaintenance::Init1() {}
TBool CacheMaintenance::IsCached(TMemoryType aType) { return aType >= EMemAttNormalCached; }
TMemoryType CacheMaintenance::TemporaryMapping() { return EMemAttNormalCached; }
void CacheMaintenance::CodeChanged(TLinAddr aBase, TUint aSize, TCodeChangedBy)
	{
	A64_DC_RANGE("cvau", aBase, aSize);
	TUint l = ILine();
	for (TLinAddr a = aBase & ~(TLinAddr)(l-1); a < aBase+aSize; a += l)
		__asm__ __volatile__("ic ivau, %0" : : "r"(a) : "memory");
	__asm__ __volatile__("dsb ish; isb" ::: "memory");
	}
void CacheMaintenance::MakeCPUChangesVisible(TLinAddr aBase, TUint aSize, TUint32, TPhysAddr)
	{ A64_DC_RANGE("cvac", aBase, aSize); }
void CacheMaintenance::PrepareMemoryForExternalWrites(TLinAddr aBase, TUint aSize, TUint32, TPhysAddr)
	{ A64_DC_RANGE("civac", aBase, aSize); }
void CacheMaintenance::MakeExternalChangesVisible(TLinAddr aBase, TUint aSize, TUint32, TPhysAddr)
	{ A64_DC_RANGE("civac", aBase, aSize); }
TUint32 InternalCache::TypeToCachingAttributes(TMemoryType aType)
	{ return aType >= EMemAttNormalCached ? (TUint32)EMapAttrCachedMax : (TUint32)EMapAttrFullyBlocking; }

EXPORT_C void Cache::IMB_Range(TLinAddr aBase, TUint aSize) { CacheMaintenance::CodeChanged(aBase, aSize); }
EXPORT_C void Cache::SyncMemoryBeforeDmaWrite(TLinAddr aBase, TUint aSize) { A64_DC_RANGE("cvac", aBase, aSize); }
// The device reads the memory: clean. The device writes it: clean + invalidate before (no dirty line may land on the
// device's data later, and a partly covered line keeps the CPU's bytes) and after (lines the core fetched speculatively
// during the transfer are stale). A board's GPU, display, camera and MMC need not be cache-coherent; a barrier alone left the
// CPU reading its own old lines of a GPU-written image (glpixmaptest step 4).
EXPORT_C void Cache::SyncMemoryBeforeDmaWrite(TLinAddr aBase, TUint aSize, TUint32) { A64_DC_RANGE("cvac", aBase, aSize); }
EXPORT_C void Cache::SyncMemoryBeforeDmaRead(TLinAddr aBase, TUint aSize) { A64_DC_RANGE("civac", aBase, aSize); }
EXPORT_C void Cache::SyncMemoryBeforeDmaRead(TLinAddr aBase, TUint aSize, TUint32) { A64_DC_RANGE("civac", aBase, aSize); }
EXPORT_C void Cache::SyncMemoryAfterDmaRead(TLinAddr aBase, TUint aSize) { A64_DC_RANGE("civac", aBase, aSize); }
EXPORT_C void Cache::SyncMemoryAfterDmaRead(TLinAddr aBase, TUint aSize, TUint32) { A64_DC_RANGE("civac", aBase, aSize); }
EXPORT_C TUint Cache::DmaBufferAlignment() { return DLine() > 64 ? DLine() : 64; }

/******************************************************************************
 * class Mmu: descriptor helpers
 ******************************************************************************/
const TPde KPdeForBlankPageTable = KPdePtePresent|KDescTableOrPage;
const TPte KPteNormal = KPdePtePresent|KDescTableOrPage|KPdePteAccessed|KDescInnerShareable;

TPhysAddr Mmu::PtePhysAddr(TPte aPte, TUint)
	{
	return (aPte&KPdePtePresent) ? (TPhysAddr)(aPte & KPdePtePhysAddrMask) : KPhysAddrInvalid;
	}
TPte* Mmu::PageTableFromPde(TPde aPde)
	{
	if (!PdeMapsPageTable(aPde) || !(aPde&KPdePtePresent))
		return 0;
	TPhysAddr pa = aPde & KPdePtePhysAddrMask;
	SPageInfo* pi = SPageInfo::FromPhysAddr(pa);
	TInt id = (pi->Index()<<KPtClusterShift) | ((pa>>KPageTableShift)&KPtClusterMask);
	return (TPte*)(KPageTableBase+((TLinAddr)id<<KPageTableShift));
	}
TPhysAddr Mmu::SectionBaseFromPde(TPde aPde)
	{
	return PdeMapsSection(aPde) ? (TPhysAddr)(aPde&KPdeLargePagePhysAddrMask) : KPhysAddrInvalid;
	}
TPte* Mmu::PtePtrFromLinAddr(TLinAddr aAddress, TInt aOsAsid)
	{
	TPte* pt = PageTableFromPde(*PageDirectoryEntry(aOsAsid, aAddress));
	return pt + ((aAddress>>KPageShift)&(KChunkMask>>KPageShift));
	}
TPte* Mmu::SafePtePtrFromLinAddr(TLinAddr aAddress, TInt aOsAsid)
	{
	TPde pde = *PageDirectoryEntry(aOsAsid, aAddress);
	if (!PdeMapsPageTable(pde) || !(pde&KPdePtePresent))
		return 0;
	SPageInfo* pi = SPageInfo::SafeFromPhysAddr(pde&KPdePtePhysAddrMask);
	if (!pi)
		return 0;
	TPte* pt = (TPte*)(KPageTableBase+((TLinAddr)pi->Index()<<KPageShift));
	return pt + ((aAddress>>KPageShift)&(KChunkMask>>KPageShift));
	}
TPhysAddr Mmu::PageTablePhysAddr(TPte* aPt)
	{
	TPte* pte = PtePtrFromLinAddr((TLinAddr)aPt, KKernelOsAsid);
	return (TPhysAddr)(*pte & KPdePtePhysAddrMask);
	}
TPhysAddr Mmu::UncheckedLinearToPhysical(TLinAddr aLinAddr, TInt aOsAsid)
	{
	TPde pde = *PageDirectoryEntry(aOsAsid, aLinAddr);
	if (!(pde & KPdePtePresent))
		return KPhysAddrInvalid;
	if (PdeMapsSection(pde))
		return (TPhysAddr)((pde&KPdeLargePagePhysAddrMask) + (aLinAddr&KChunkMask));
	TPte pte = PageTableFromPde(pde)[(aLinAddr&KChunkMask)>>KPageShift];
	return (pte & KPdePtePresent) ? (TPhysAddr)((pte&KPdePtePhysAddrMask) + (aLinAddr&KPageMask)) : KPhysAddrInvalid;
	}

void Mmu::Init1()
	{
#ifdef __SMP__
	for (TInt i=0; i<KMaxCpus; ++i)
		{
		TSubScheduler& ss = TheSubSchedulers[i];
		TLinAddr a = KIPCAlias + ((TLinAddr)i<<KChunkShift);
		ss.i_AliasLinAddr = (TAny*)a;
		ss.i_AliasPdePtr = (TAny*)PageDirectoryEntry(KKernelOsAsid, a);
		}
#endif
	Init1Common();
	K::SupervisorThreadStackSize = 0x4000;		// 64-bit frames: 16 KB (as the amd64 port)
	}
void Mmu::Init2() { Init2Common(); }
void Mmu::Init2Final() { Init2FinalCommon(); }

TPde Mmu::BlankPde(TMemoryAttributes) { return KPdeForBlankPageTable; }
TPte Mmu::BlankPte(TMemoryAttributes aAttributes, TUint aPteType)
	{
	TPte pte = KPteNormal;
	// as on 32-bit ARM: memory is executed only if it was made for code (RChunk::CreateLocalCode() for a program that makes its own), and
	// what a program can reach is never executed by the kernel
	pte |= (aPteType&EPteTypeUserAccess) ? (KPdePteUser|KDescPXN) : KDescUXN;
	if (!(aPteType&EPteTypeExecutable))
		pte |= KDescUXN|KDescPXN;
	pte |= (aPteType&EPteTypeWritable) ? KPdePteWrite : KDescReadOnly;
	if (!(aPteType&EPteTypeGlobal))
		pte |= KDescNotGlobal;
	switch ((TMemoryType)(aAttributes&EMemoryAttributeTypeMask))
		{
	case EMemAttStronglyOrdered:
	case EMemAttDevice:
		pte = (pte & ~KDescInnerShareable) | KDescAttrDevice | KDescUXN | KDescPXN;
		break;
	case EMemAttNormalUncached:
		pte |= KDescAttrNormalNC;
		break;
	default:
		pte |= KDescAttrNormal;
		break;
		}
	return pte;
	}
TPde Mmu::BlankSectionPde(TMemoryAttributes aAttributes, TUint aPteType)
	{
	return PageToSectionEntry(BlankPte(aAttributes, aPteType), KPdeForBlankPageTable);
	}
TPte Mmu::SectionToPageEntry(TPde& aPde)
	{
	TPte pte = (aPde & ~KPdeLargePagePhysAddrMask) | KDescTableOrPage;
	aPde = KPdeForBlankPageTable;
	return pte;
	}
TPde Mmu::PageToSectionEntry(TPte aPte, TPde)
	{
	return aPte & ~(KPdePtePhysAddrMask|KDescTableOrPage);		// a block descriptor: bit 1 clear
	}
TMemoryAttributes Mmu::CanonicalMemoryAttributes(TMemoryAttributes aAttr)
	{
	TUint attr = aAttr;
	if (attr&EMemoryAttributeDefaultShareable)
		attr |= EMemoryAttributeShareable;			// AArch64 SMP: inner shareable by default
	attr &= ~(EMemoryAttributeUseECC);
	return (TMemoryAttributes)(attr&EMemoryAttributeMask);
	}

void Mmu::PagesAllocated(TPhysAddr* aPageList, TUint aCount, TRamAllocFlags aFlags, TBool aReallocate)
	{
	TBool wipe = !(aFlags&EAllocNoWipe);
	TUint8 wipeByte = (aFlags&EAllocUseCustomWipeByte) ? (aFlags>>EAllocWipeByteShift)&0xff : 0x03;
	while (aCount--)
		{
		TPhysAddr pagePhys;
		if ((TUintPtr)aPageList&1)
			{
			pagePhys = (TPhysAddr)(TUintPtr)aPageList&~(TPhysAddr)1;
			*(TUintPtr*)&aPageList += KPageSize;
			}
		else
			pagePhys = *aPageList++;
		SPageInfo* pi = SPageInfo::FromPhysAddr(pagePhys);
		if (wipe)
			{
			TLinAddr tempLinAddr = iTempMap[0].iLinAddr;
			TPte* tempPte = iTempMap[0].iPtePtr;
			NKern::Lock();
			*tempPte = pagePhys | iTempPteCached;
			CacheMaintenance::SinglePteUpdated((TLinAddr)tempPte);
			LocalInvalidateTLBForPage(tempLinAddr|KKernelOsAsid);
			memset((TAny*)tempLinAddr, wipeByte, KPageSize);
			// the wipe went through a CACHED mapping: clean + invalidate it, else the dirty lines stay behind and are
			// written back over whatever an uncached / device mapping of the page wrote since (2026-11-25, 
			// the panel layer, allocated + wiped by Epoc::AllocPhysicalRam and drawn uncached, collected 0x03 bytes for
			// seconds after the soft-key bar was drawn -- the last-wiped pages, still in the L2)
			A64_DC_RANGE("civac", tempLinAddr, KPageSize);
			*tempPte = KPteUnallocatedEntry;
			CacheMaintenance::SinglePteUpdated((TLinAddr)tempPte);
			LocalInvalidateTLBForPage(tempLinAddr|KKernelOsAsid);
			NKern::Unlock();
			}
		if (aReallocate==false)
			pi->SetAllocated();
		}
	}
void Mmu::PageFreed(SPageInfo* aPageInfo)
	{
	if (aPageInfo->Type()==SPageInfo::EUnused)
		return;
	aPageInfo->SetUnused();
	}
void Mmu::CleanAndInvalidatePages(TPhysAddr* aPages, TUint aCount, TMemoryAttributes aAttributes, TUint)
	{
	if (!CacheMaintenance::IsCached((TMemoryType)(aAttributes&EMemoryAttributeTypeMask)))
		return;
	RamAllocLock::Lock();
	while (aCount--)
		{
		TPhysAddr pagePhys = *aPages++;
		TLinAddr tempLinAddr = iTempMap[0].iLinAddr;
		TPte* tempPte = iTempMap[0].iPtePtr;
		*tempPte = pagePhys | iTempPteCached;
		CacheMaintenance::SinglePteUpdated((TLinAddr)tempPte);
		InvalidateTLBForPage(tempLinAddr|KKernelOsAsid);
		A64_DC_RANGE("civac", tempLinAddr, KPageSize);
		*tempPte = KPteUnallocatedEntry;
		CacheMaintenance::SinglePteUpdated((TLinAddr)tempPte);
		InvalidateTLBForPage(tempLinAddr|KKernelOsAsid);
		RamAllocLock::Flash();
		}
	RamAllocLock::Unlock();
	}

/* IPC aliasing: another process's page table mapped for this thread at its CPU's KIPCAlias slot, so the kernel
   can copy a descriptor across address spaces (DThread::RawRead/RawWrite). The x86 flexible model's Alias /
   DoRemoveAlias (memmodel/epoc/flexible/mmu/x86/xmmu.cpp; our amd64 x64mm/xmmu.cpp), with the arm64 layout:
   KIPCAlias is in the kernel window, whose page directory (PageDirectory(KNumOsAsids)) is the one TTBR1 walks in
   every address space, so the slot PDE is the CPU's own (ss.i_AliasPdePtr, Mmu::Init1) -- no per-asid stride as on
   x86. The thread is frozen to its CPU while the alias lives; board_switch_as (xa_exec.cpp) rewrites the slot when
   it runs again. TLB: the alias VA is invalidated for every ASID on this CPU (TLBI VAAE1). */
static inline void LocalInvalidateAliasPage(TLinAddr aAddr)
	{
	__asm__ __volatile__("dsb ishst; tlbi vaae1, %0; dsb nsh; isb" : : "r"((aAddr >> 12) & 0xFFFFFFFFFFFul) : "memory");
	}
extern "C" void Arm64_AliasRestore(DMemModelThread* aT)	// board_switch_as: the incoming thread's live alias
	{
	if (aT->iAliasLinAddr)
		{
		*aT->iAliasPdePtr = aT->iAliasPde;
		LocalInvalidateAliasPage(aT->iAliasLinAddr);
		}
	}

TInt DMemModelThread::Alias(TLinAddr aAddr, DMemModelProcess* aProcess, TInt aSize, TLinAddr& aAliasAddr, TUint& aAliasSize)
	{
	__NK_ASSERT_DEBUG(this==TheCurrentThread);
	__NK_ASSERT_DEBUG(!iAliasLinAddr || aProcess == iAliasProcess);
	if (TLinAddr(aAddr^KIPCAlias) < TLinAddr(KIPCAliasAreaSize))
		return KErrBadDescriptor;			// the alias region itself
	MmuLock::Lock();
	TInt osAsid;
	if (!iAliasLinAddr)
		{
		osAsid = aProcess->TryOpenOsAsid();
		if (osAsid < 0)
			{
			MmuLock::Unlock();
			return KErrBadDescriptor;
			}
		}
	else
		osAsid = aProcess->OsAsid();
	if (!IsUserRange(aAddr, aAddr) && osAsid != (TInt)KKernelOsAsid)
		{
		NKern::ThreadEnterCS();
		MmuLock::Unlock();
		if (!iAliasLinAddr)
			aProcess->AsyncCloseOsAsid();
		NKern::ThreadLeaveCS();
		return KErrBadDescriptor;			// supervisor memory, or below the the LP64 layout user window
		}
	if (aAddr >= KGlobalMemoryBase && !IsLargeAddress(aAddr))
		{
		// the global half (the ROM, global chunks): mapped the same in every address space, no alias needed
		if (!iAliasLinAddr)
			{
			NKern::ThreadEnterCS();
			MmuLock::Unlock();
			aProcess->AsyncCloseOsAsid();
			NKern::ThreadLeaveCS();
			}
		else
			DoRemoveAlias(iAliasLinAddr);	// releases the MmuLock
		aAliasAddr = aAddr;
		TInt maxSize = KChunkSize-(aAddr&KChunkMask);
		aAliasSize = aSize<maxSize ? aSize : maxSize;
		return KErrNone;
		}
	TPde pde = *Mmu::PageDirectoryEntry(osAsid, aAddr);
	TLinAddr aliasAddr;
	if (pde == iAliasPde && iAliasLinAddr)
		{
		aliasAddr = (iAliasLinAddr & ~(TLinAddr)KChunkMask) | (aAddr & (KChunkMask & ~KPageMask));
		iAliasLinAddr = aliasAddr;
		}
	else
		{
		if (!iAliasLinAddr)
			{
			TheMmu.iAliasList.Add(&iAliasLink);
			__NK_ASSERT_DEBUG(iCpuRestoreCookie==-1);
			iCpuRestoreCookie = NKern::FreezeCpu();
			++LiveAliases;
			__asm__ __volatile__("dsb ish" ::: "memory");		// before the alias is used (InvalidateAliasesOfPage)
			}
		iAliasPde = pde;
		iAliasProcess = aProcess;
		TSubScheduler& ss = SubScheduler();
		aliasAddr = TLinAddr(ss.i_AliasLinAddr) + (aAddr & (KChunkMask & ~KPageMask));
		iAliasPdePtr = (TPde*)ss.i_AliasPdePtr;
		iAliasLinAddr = aliasAddr;
		*iAliasPdePtr = pde;
		}
	LocalInvalidateAliasPage(aliasAddr);
	TInt offset = aAddr&KPageMask;
	aAliasAddr = aliasAddr | offset;
	TInt maxSize = KPageSize - offset;
	aAliasSize = aSize<maxSize ? aSize : maxSize;
	iAliasTarget = aAddr & ~KPageMask;
	MmuLock::Unlock();
	return KErrNone;
	}

void DMemModelThread::RemoveAlias()
	{
	__NK_ASSERT_DEBUG(this==TheCurrentThread);
	TLinAddr addr = iAliasLinAddr;
	if (addr)
		{
		MmuLock::Lock();
		DoRemoveAlias(addr);	// unlocks the MmuLock
		}
	}

void DMemModelThread::DoRemoveAlias(TLinAddr aAddr)
	{
	iAliasLinAddr = 0;
	iAliasPde = KPdeUnallocatedEntry;
	*iAliasPdePtr = KPdeUnallocatedEntry;
	SinglePdeUpdated(iAliasPdePtr);
	LocalInvalidateAliasPage(aAddr);
	--LiveAliases;		// after the last entry of the alias is gone
	iAliasLink.Deque();
	__NK_ASSERT_DEBUG(iCpuRestoreCookie>=0);
	NKern::EndFreezeCpu(iCpuRestoreCookie);
	iCpuRestoreCookie = -1;
	NKern::ThreadEnterCS();
	MmuLock::Unlock();
	iAliasProcess->AsyncCloseOsAsid();
	NKern::ThreadLeaveCS();
	}
void DMemModelThread::RestoreAddressSpace() {}

// An access that met a page which is not there, or may not be written at the moment: the memory of a program is taken away for
// as long as its page is moved to another place in RAM (DMovableMemoryManager::MovePage). KErrNone = the page is back, repeat
// the access. As kernel/memmodel/epoc/flexible/mmu/arm/xmmu.cpp M::DemandPagingFault decides it. Interrupts on, no kernel lock.
TInt Arm64_PageFault(TLinAddr aPc, TUint64 aEsr, TLinAddr aAddr, TAny* aContext)
	{
	const TUint ec = (TUint)(aEsr >> 26) & 0x3f;
	const TBool fetch = ec == 0x20 || ec == 0x21;
	if (!fetch && ec != 0x24 && ec != 0x25)
		return KErrUnknown;			// not an instruction or data abort
	const TUint kind = (TUint)aEsr & 0x3c;
	const TBool write = !fetch && (aEsr & 0x140) == 0x40;		// WnR, which cache maintenance (CM) sets as well
	if (kind != 0x04 && !(kind == 0x0c && write))
		return KErrUnknown;			// not a translation fault, nor a write without the permission: no page to bring back
	return TheMmu.HandlePageFault(aPc, aAddr, write ? EUser|EReadWrite : EUser, aContext);
	}

// Says at the start how many pages can be written and executed: 0 is right, a program's chunks for code come later
static TInt WritableCode(const TPde* aPd)
	{
	TInt n = 0;
	for (TInt i = 0; i < (TInt)(KPageDirectorySize / sizeof(TPde)); ++i)
		{
		if (!(aPd[i] & KPdePtePresent) || Mmu::PdeMapsSection(aPd[i]))
			continue;
		const TPte* const pt = Mmu::PageTableFromPde(aPd[i]);
		for (TInt j = 0; pt && j < KChunkSize / KPageSize; ++j)
			if ((pt[j] & KPdePtePresent) && !(pt[j] & KDescReadOnly) && (pt[j] & (KDescUXN|KDescPXN)) != (KDescUXN|KDescPXN))
				++n;
		}
	return n;
	}
void Arm64_TellProtection()
	{
	Kern::Printf("[protect] pages that are writable and can be executed: %d of the kernel, %d shared between programs",
		WritableCode(Mmu::PageDirectory(KNumOsAsids)), WritableCode(Mmu::PageDirectory(KKernelOsAsid)));
	}

// ---- RAM above 4 GB check: called from A::Init3. Reports the free RAM the
// allocator holds (in pages: Kern::FreeRamInBytes saturates at 2 GB for the TInt user ABI), then allocates 1 MB
// blocks until one lands at a physical address above 4 GB, and frees them all again.
void Arm64_RamAbove4GCheck()
	{
	TUint64 freeBytes = (TUint64)TheMmu.FreeRamInPages() << KPageShift;
	Kern::Printf("[ram] free RAM %d MB, total %d MB", (TInt)(freeBytes >> 20),
		(TInt)(TheSuperPage().iTotalRamSize >> 20));
	if ((TUint64)TheSuperPage().iTotalRamSize <= 0x100000000ull)
		{	// a board with all its RAM below 4 GB (the the phone board: 2 GB used) has nothing to find up there
		Kern::Printf("RAM>4G SKIP: this board has no RAM above 4 GB");
		return;
		}
	const TInt KMax = 8192;
	static TPhysAddr blocks[KMax];
	TInt n = 0;
	TPhysAddr high = KPhysAddrInvalid;
	NKern::ThreadEnterCS();
	while (n < KMax)
		{
		TPhysAddr pa;
		if (Epoc::AllocPhysicalRam(0x100000, pa) != KErrNone)
			break;
		blocks[n++] = pa;
		if (pa >= 0x100000000ull) { high = pa; break; }
		}
	for (TInt i = 0; i < n; ++i)
		Epoc::FreePhysicalRam(blocks[i], 0x100000);
	NKern::ThreadLeaveCS();
	Kern::Printf("[ram] %d x 1 MB allocated, the last at PA %lx", n, (unsigned long)(n ? blocks[n-1] : 0));
	if (freeBytes > 0x100000000ull && high != KPhysAddrInvalid)
		Kern::Printf("RAM>4G PASS: %d MB free, kernel allocation at PA %lx", (TInt)(freeBytes >> 20), (unsigned long)high);
	else
		Kern::Printf("RAM>4G FAIL");
	}
