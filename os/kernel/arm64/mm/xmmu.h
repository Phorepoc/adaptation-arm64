// Copyright (c) 2007-2009 Nokia Corporation and/or its subsidiary(-ies).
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
// Phorepoc AArch64 (LP64) sibling of memmodel/epoc/flexible/mmu/x86/xmmu.h: the arch inlines of class Mmu for
// VMSAv8-64 descriptors (4 KB granule, mmboot.h in this directory).
// Provenance: basis: the 2010 flexible mmu/x86/xmmu.h (EPL-1.0, structure and every function name) + Arm ARM the LP64 layout
//   (descriptors), the LP64 layout (TLBI). derived: adapted. not-read: Linux arch/arm64 (GPL).

#ifndef __REALLY_INLINE_DEFINED
#define __REALLY_INLINE_DEFINED
#define REALLY_INLINE inline __attribute__ ((always_inline))
#endif

/** Make a page-directory change visible to the table walker (a DSB on AArch64; the arch .cpp). */
extern void SinglePdeUpdated(TPde* aPde);

extern void DoInvalidateTLBForPage(TLinAddr aLinAddrAndAsid);
extern void DoInvalidateTLB();

/** Invalidate a single TLB entry on this CPU core only (TLBI VAE1). */
REALLY_INLINE void LocalInvalidateTLBForPage(TLinAddr aLinAddrAndAsid)
	{
	DoInvalidateTLBForPage(aLinAddrAndAsid);
	}

#ifndef __SMP__
REALLY_INLINE void InvalidateTLBForPage(TLinAddr aLinAddrAndAsid)
	{
	DoInvalidateTLBForPage(aLinAddrAndAsid);
	}
REALLY_INLINE void InvalidateTLB()
	{
	DoInvalidateTLB();
	}
#else
// AArch64 broadcasts TLB maintenance in the Inner Shareable domain (TLBI ...IS): no IPIs needed, but keep the
// x86 coarse-grained model until the arch .cpp is written.
#define COARSE_GRAINED_TLB_MAINTENANCE
extern void InvalidateTLBForPage(TLinAddr aLinAddrAndAsid);
extern void InvalidateTLB();
#endif

extern void InvalidateTLBForAsid(TUint aAsid);

/** The PD of an OS ASID: the user (TTBR0) PDs first, the kernel PD after the last one. */
FORCE_INLINE TPde* Mmu::PageDirectory(TInt aOsAsid)
	{
	return (TPde*)(KPageDirectoryBase+((TLinAddr)aOsAsid<<KPageDirectoryShift));
	}

/** A kernel address (TTBR1, the 4 GB kernel-object window) is looked up in the kernel PD by its window offset;
    a user address in its ASID's PD. Both windows are 4 GB = 2048 PDEs. */
FORCE_INLINE TPde* Mmu::PageDirectoryEntry(TInt aOsAsid, TLinAddr aAddress)
	{
	if (aAddress >= (TLinAddr)KLp64KernelVaBase)
		return PageDirectory(KNumOsAsids) + ((aAddress-(TLinAddr)KLp64KernelVaBase)>>KChunkShift);
	if (aAddress-KUserLargeBase < KUserLargeEnd-KUserLargeBase)
		return LargePageDirectoryEntry(aOsAsid,aAddress);
	return PageDirectory(aOsAsid) + ((aAddress-KUserWindowBase)>>KChunkShift);	// the LP64 layout: the user window starts at 4 GB
	}

FORCE_INLINE TPhysAddr Mmu::PdePhysAddr(TPde aPde)
	{
	if ((aPde&(KPdePtePresent|KDescTableOrPage)) == KPdePtePresent)		// a 2 MB block
		return (TPhysAddr)(aPde & KPdeLargePagePhysAddrMask);
	return KPhysAddrInvalid;
	}

FORCE_INLINE TPte Mmu::MakePteInaccessible(TPte aPte, TBool aReadOnly)
	{
	if(aReadOnly)
		return (aPte&~KPdePteWrite)|KDescReadOnly;
	else
		return aPte&~KPdePtePresent;
	}

FORCE_INLINE TPte Mmu::MakePteAccessible(TPte aPte, TBool aWrite)
	{
	if((aPte&KPdePtePresent)==0)
		{
		aPte |= KPdePtePresent|KDescReadOnly;
		aPte &= ~KPdePteWrite;
		}
	if(aWrite)
		aPte = (aPte|KPdePteWrite)&~KDescReadOnly;
	return aPte;
	}

FORCE_INLINE TBool Mmu::IsPteReadOnly(TPte aPte)
	{
	__NK_ASSERT_DEBUG(aPte&KPdePtePresent);
	return (aPte&KDescReadOnly)!=0;
	}

FORCE_INLINE TBool Mmu::IsPteInaccessible(TPte aPte)
	{
	return !(aPte&KPdePtePresent);
	}

FORCE_INLINE TBool Mmu::IsPteMoreAccessible(TPte aNewPte, TPte aOldPte)
	{
	if(aNewPte&aOldPte&KPdePtePresent)
		return ((aOldPte&~aNewPte)&KDescReadOnly)!=0;	// became writable
	else
		return (aNewPte&KPdePtePresent)!=0;
	}

enum TPdeType
	{
	ENumPdeTypes			= 1
	};

enum TPteType
	{
	EPteTypeUserAccess		= EUser,
	EPteTypeWritable		= EReadWrite,
	EPteTypeExecutable		= EExecute,
	EPteTypeGlobal			= 1<<3,
	ENumPteTypes			= 16
	};

__ASSERT_COMPILE(EPteTypeUserAccess==(1<<0));
__ASSERT_COMPILE(EPteTypeWritable==(1<<1));
__ASSERT_COMPILE(EPteTypeExecutable==(1<<2));
#define MMU_SUPPORTS_EXECUTE_NEVER

FORCE_INLINE TUint Mmu::PdeType(TMemoryAttributes /*aAttributes*/)
	{
	return 0;
	}

FORCE_INLINE TUint Mmu::PteType(TMappingPermissions aPermissions, TBool aGlobal)
	{
	__NK_ASSERT_DEBUG(aPermissions&EUser || aGlobal);
	TUint pteType =	(aPermissions&(EUser|EReadWrite|EExecute));
	if(aGlobal)
		pteType |= EPteTypeGlobal;
	__NK_ASSERT_DEBUG(pteType<ENumPteTypes);
	return pteType;
	}

FORCE_INLINE TBool Mmu::CheckPteTypePermissions(TUint aPteType, TUint aAccessPermissions)
	{
	aAccessPermissions &= EUser|EReadWrite|EExecute;
	return (aPteType&aAccessPermissions)==aAccessPermissions;
	}

FORCE_INLINE TMappingPermissions Mmu::PermissionsFromPteType(TUint aPteType)
	{
	return (TMappingPermissions)(aPteType&(EPteTypeUserAccess|EPteTypeWritable|EPteTypeExecutable));
	}

extern void UserWriteFault(TLinAddr aAddr);
extern void UserReadFault(TLinAddr aAddr);

/** A level-2 descriptor that maps a page table (valid + table bit). */
FORCE_INLINE TBool Mmu::PdeMapsPageTable(TPde aPde)
	{
	return (aPde & KDescTableOrPage) != 0;
	}

/** A level-2 descriptor that maps a 2 MB block ("section"). */
FORCE_INLINE TBool Mmu::PdeMapsSection(TPde aPde)
	{
	return (aPde & (KPdePtePresent|KDescTableOrPage)) == KPdePtePresent;
	}
