/* Portions Copyright (c) Nokia Corporation and/or its subsidiary(-ies)
 * Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

// tools/phorepoc-arm64/nkern/arm64smp/ncern.h -- Phorepoc AArch64 (LP64) SMP nanokernel arch header: the arm64
// sibling of tools/phorepoc-x86/port/x64smp/ncern.h (itself from the 2010 nkernsmp/x86/ncern.h).
// Provenance: basis: our x64smp/ncern.h; 2010 nkernsmp/x86/ncern.h (EPL-1.0). derived: adapted. not-read: n/a.
#ifndef __NCERN_ARM64_H__
#define __NCERN_ARM64_H__
struct SArm64APBootInfo : public SAPBootInfo
	{
	};
struct SVariantInterfaceBlock : public SInterfaceBlockBase
	{
	TUint64		iMaxCpuClock;
	TUint32		iTimestampFreq;
	TUint32		iMaxTimerClock;
	SRatio*		iTimerFreqR[KMaxCpus];
	SRatio*		iCpuFreqR[KMaxCpus];
	SRatio*		iTimestampFreqR;
	};
#endif
