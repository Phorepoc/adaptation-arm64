// Copyright (c) 1994-2009 Nokia Corporation and/or its subsidiary(-ies).
// All rights reserved.
// This component and the accompanying materials are made available
// under the terms of the License "Eclipse Public License v1.0"
// which accompanies this distribution, and is available
// at the URL "http://www.eclipse.org/legal/epl-v10.html".
//
// Initial Contributors:
// Nokia Corporation - initial contribution.
//
// Contributors: Phorepoc (AArch64 LP64, a generic arm64 board, 2026-11-16)
//
// Description:
// Phorepoc AArch64 sibling of include/kernel/{arm,x86}/assp.h: the kernel <-> variant (ASSP) contract for the
// a generic arm64 board board. The 2010 arm and x86 versions declare the same API; this is that API (Interrupt, Asic, Arch)
// with the LP64 notes. backend/xa_variant.cpp implements it over the GIC + the generic timer; the board supplies the console.
// Provenance: basis: include/kernel/x86/assp.h + arm/assp.h (EPL-1.0). derived: adapted. not-read: n/a.

/**
 @file
 @internalTechnology
*/

#ifndef __A32STD_H__
#define __A32STD_H__
#include <platform.h>

typedef void (*TIsr)(TAny*);

/** Interrupt API for device drivers (implemented by the variant; AddTimingEntropy by the kernel).
    anId = the GIC INTID; aPtr is a full 64-bit pointer under LP64. */
class Interrupt
	{
public:
	IMPORT_C static TInt Bind(TInt anId, TIsr anIsr, TAny* aPtr);
	IMPORT_C static TInt Unbind(TInt anId);
	IMPORT_C static TInt Enable(TInt anId);
	IMPORT_C static TInt Disable(TInt anId);
	IMPORT_C static TInt Clear(TInt anId);
	IMPORT_C static TInt SetPriority(TInt anId, TInt aPriority);
	IMPORT_C static void AddTimingEntropy();
	};

struct SInterruptHandler
	{
	TAny* iPtr;
	TIsr iIsr;
	};

#ifdef __SMP__
struct SCpuBootData;
#endif

/** Hardware-dependent services the kernel calls (the variant's Asic object). */
class Asic
	{
public:
	// initialisation
	virtual TMachineStartupType StartupReason()=0;
	virtual void Init1()=0;
#ifdef __SMP__
	virtual void GetCpuBootData(SCpuBootData* aInfo)=0;
	virtual void Init2AP()=0;
#endif
	virtual void Init3()=0;

	// debug
	virtual void DebugOutput(TUint aChar)=0;

	// power management
	virtual void Idle()=0;

	// timing
	virtual TInt MsTickPeriod()=0;
	virtual TInt SystemTimeInSecondsFrom2000(TInt& aTime)=0;
	virtual TInt SetSystemTimeInSecondsFrom2000(TInt aTime)=0;
	virtual TUint32 NanoWaitCalibration()=0;

	// HAL
	virtual TInt VariantHal(TInt aFunction, TAny* a1, TAny* a2)=0;

	// Machine configuration
	virtual TPtr8 MachineConfiguration()=0;
	};

typedef Asic* (*TVariantInitialise)(void);
typedef TAny* (*TVariantInitialise2)(TInt);

class Arch
	{
public:
	IMPORT_C static Asic* TheAsic();
	};

#endif
