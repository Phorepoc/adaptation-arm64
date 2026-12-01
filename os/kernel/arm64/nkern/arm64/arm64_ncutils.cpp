// Portions Copyright (c) Nokia Corporation and/or its subsidiary(-ies)
// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later
/* arm64_ncutils.cpp -- Phorepoc AArch64 backend: interrupt masking (DAIF.I) and the kernel's memclr/memset/memcpy.
 * Sibling of the x86 port
 * Provenance: basis: Arm ARM (DAIF, DAIFSet/DAIFClr); nkern.h (2010, EPL-1.0) signatures.
 *   derived: new code (Phorepoc). not-read: n/a. */
#include <e32def.h>
#include <nkern.h>

extern "C" {
EXPORT_C TAny* memclr(TAny* aTrg, TSizeT aLength)
	{ volatile TUint8* d = (volatile TUint8*)aTrg; while (aLength--) *d++ = 0; return aTrg; }
void* memset(void* d, int c, unsigned long n) { volatile TUint8* p = (volatile TUint8*)d; while (n--) *p++ = (TUint8)c; return d; }
void* memcpy(void* d, const void* s, unsigned long n)
	{ volatile TUint8* p = (volatile TUint8*)d; const TUint8* q = (const TUint8*)s; while (n--) *p++ = *q++; return d; }
}

/* The token is DAIF (bit 7 = I). */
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
