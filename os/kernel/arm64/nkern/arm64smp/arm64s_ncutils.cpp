// Portions Copyright (c) Nokia Corporation and/or its subsidiary(-ies)
// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later
/* arm64s_ncutils.cpp -- Phorepoc AArch64 (LP64) SMP backend: per-CPU identity (TPIDR_EL1 = this CPU's
 * TSubScheduler), interrupt masking (DAIF.I), the timestamp (CNTVCT_EL0 / CNTFRQ_EL0), idle, and the kernel's
 * memclr/memset/memcpy. The arm64 sibling of the x86 port
 * Provenance: basis: our x64s_ncutils.cpp; nkern.h (2010, EPL-1.0) signatures; Arm ARM (TPIDR_EL1, DAIF, the
 *   generic timer counter). derived: adapted (Phorepoc). not-read: n/a. */
#include <e32def.h>
#include <nkern.h>
#include <nk_priv.h>

extern "C" {
__attribute__((weak)) EXPORT_C TAny* memclr(TAny* aTrg, TSizeT aLength)
	{ volatile TUint8* d = (volatile TUint8*)aTrg; while (aLength--) *d++ = 0; return aTrg; }
__attribute__((weak)) void* memset(void* d, int c, unsigned long n)
	{ volatile TUint8* p = (volatile TUint8*)d; while (n--) *p++ = (TUint8)c; return d; }
__attribute__((weak)) void* memcpy(void* d, const void* s, unsigned long n)
	{ volatile TUint8* p = (volatile TUint8*)d; const TUint8* q = (const TUint8*)s; while (n--) *p++ = *q++; return d; }
}

EXPORT_C TInt NKern::DisableAllInterrupts()
	{
	TUint64 f;
	__asm__ __volatile__("mrs %0, daif\n\tmsr daifset, #2" : "=r"(f) : : "memory");
	return (TInt)(f & 0x80);
	}
/* The ARM levels (1 = IRQ, 2 = IRQ + FIQ): this kernel takes no FIQs, so every level above 0 masks IRQ; 0 masks
   nothing. The token is the same as DisableAllInterrupts' (RestoreInterrupts takes either). */
EXPORT_C TInt NKern::DisableInterrupts(TInt aLevel)
	{
	TUint64 f;
	__asm__ __volatile__("mrs %0, daif" : "=r"(f) : : "memory");
	if (aLevel > 0)
		__asm__ __volatile__("msr daifset, #2" : : : "memory");
	return (TInt)(f & 0x80);
	}
EXPORT_C void NKern::EnableAllInterrupts() { __asm__ __volatile__("msr daifclr, #2" : : : "memory"); }
EXPORT_C void NKern::RestoreInterrupts(TInt aRestoreData)
	{
	if (aRestoreData & 0x80) __asm__ __volatile__("msr daifset, #2" : : : "memory");
	else __asm__ __volatile__("msr daifclr, #2" : : : "memory");
	}

/* TPIDR_EL1 holds this CPU's TSubScheduler (set by the board when the CPU joins). One mrs: the cheap answer the
 * x64 port had to get from STR / the LAPIC. */
extern "C" TSubScheduler& SubScheduler()
	{
	TSubScheduler* ss;
	__asm__ __volatile__("mrs %0, tpidr_el1" : "=r"(ss));
	return *ss;
	}
EXPORT_C TInt NKern::CurrentCpu() { return (TInt)SubScheduler().iCpuNum; }

EXPORT_C TUint64 NKern::Timestamp()
	{
	TUint64 v;
	__asm__ __volatile__("isb; mrs %0, cntvct_el0" : "=r"(v));
	return v;
	}
EXPORT_C TUint32 NKern::TimestampFrequency()
	{
	TUint64 f;
	__asm__ __volatile__("mrs %0, cntfrq_el0" : "=r"(f));
	return (TUint32)f;
	}
EXPORT_C TUint32 NKern::CpuTimeMeasFreq() { return NKern::TimestampFrequency(); }
EXPORT_C void NKern::DoIdle() { __asm__ __volatile__("msr daifclr, #2; wfi" : : : "memory"); }
