// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// xa_sop64.cpp -- SoP64 rung S2 (docs/phorepoc/sop64.md "Decision and plan"): the AArch32 EL0 entry and exit, tested
// before any 32-bit process exists. A32 code in one page at 0x8000 (a stack page at 0x9000), mapped by a private
// translation table in the low 4 GB (the window the LP64 layout keeps free for SoP64), runs at EL0 in AArch32 state:
// 1000 fast execs (svc #0x80000a = EFastExecDebugMask, the 32-bit EKA2 encoding), then svc #0xff0000 ends the test.
// The whole run has IRQ/FIQ masked (also in the SPSR the code runs with), so no reschedule sees the private TTBR0;
// the TLB is flushed on the way in and out. Runs once from A::Init3.
// Provenance: basis: Arm ARM (AArch32 EL0 under an AArch64 EL1: SPSR.M[4], ESR EC 0x11, A32 SVC encoding, the
//   VMSAv8-64 4 KB granule descriptors), u32exec.h (EXECUTIVE_FAST). derived: new code (Phorepoc).
#include <memmodel.h>
#include <kernel/cache.h>
#include "mmu.h"

extern "C" void kputs(const char*);
extern "C" TUint64 sop64_enter(TUint64* aJmp, TUint64 aTtbr0);			// vectors.S
extern "C" void sop64_leave(TUint64* aJmp, TUint64 aRet) __attribute__((noreturn));

const TUint64 KSop64ImageVaOffset = 0xFFFFFF8000000000ul;	// the kernel image runs at K + PA (xa_exec.cpp KImageVaOffset)
static inline TUint64 ImagePa(const TAny* aVa) { return (TUint64)aVa - KSop64ImageVaOffset; }

static __attribute__((aligned(4096))) TUint64 S2L1[512];		// T0SZ 25: the walk starts at level 1 (1 GB entries)
static __attribute__((aligned(4096))) TUint64 S2L2[512];
static __attribute__((aligned(4096))) TUint64 S2L3[512];
static __attribute__((aligned(4096))) TUint32 S2Code[1024];
static __attribute__((aligned(4096))) TUint8 S2Stack[4096];
static TUint64 S2Jmp[16];
static volatile TBool S2Active;
static TUint32 S2Svcs;
static TUint64 S2Esr;

const TUint32 KS2Loops = 1000;
const TUint32 KS2End = 0xff0000u;

// el0_sync32 (xa_exec.cpp) asks this first for every svc from AArch32 (aImm) or any other exception (0xffffffff).
// While the test runs it counts the fast execs and returns EFalse (el0_sync32 serves them); the end svc or anything
// unexpected goes back to Sop64S2Test (sop64_leave does not return).
extern "C" TBool Sop64TestSvc(TUint32 aImm, TUint64 aEsr)
	{
	if (!S2Active)
		return EFalse;
	if (aImm == KS2End)
		sop64_leave(S2Jmp, S2Svcs == KS2Loops ? 1 : 2);
	if (aImm == 0xffffffffu || !(aImm & 0x800000u))
		{
		S2Esr = aEsr;
		sop64_leave(S2Jmp, 3);
		}
	++S2Svcs;
	return EFalse;		// el0_sync32 serves the fast exec
	}

void Sop64S2Test()
	{
	TUint64 pfr0;
	__asm__ __volatile__("mrs %0, id_aa64pfr0_el1" : "=r"(pfr0));
	if ((pfr0 & 0xF) != 2)
		{
		kputs("[sop64] S2: skipped, EL0 is AArch64 only\n");
		return;
		}
	// A32: mov r4,#1000 / L: svc #0x80000a / subs r4,r4,#1 / bne L / svc #0xff0000
	S2Code[0] = 0xE3A04FFAu;
	S2Code[1] = 0xEF80000Au;
	S2Code[2] = 0xE2544001u;
	S2Code[3] = 0x1AFFFFFCu;
	S2Code[4] = 0xEF000000u | KS2End;
	Cache::IMB_Range((TLinAddr)S2Code, sizeof(S2Code));
	const TUint64 KUserRx = KPdePtePresent|KDescTableOrPage|KPdePteAccessed|KDescInnerShareable|KDescAttrNormal
							|KPdePteUser|KDescReadOnly|KDescPXN|KDescNotGlobal;
	const TUint64 KUserRw = KPdePtePresent|KDescTableOrPage|KPdePteAccessed|KDescInnerShareable|KDescAttrNormal
							|KPdePteUser|KPdePteWrite|KDescPXN|KDescUXN|KDescNotGlobal;
	memclr(S2L1, sizeof(S2L1)); memclr(S2L2, sizeof(S2L2)); memclr(S2L3, sizeof(S2L3));
	S2L1[0] = ImagePa(S2L2) | 0x3;
	S2L2[0] = ImagePa(S2L3) | 0x3;
	S2L3[0x8000 >> 12] = ImagePa(S2Code) | KUserRx;
	S2L3[0x9000 >> 12] = ImagePa(S2Stack) | KUserRw;
	__asm__ __volatile__("dsb ishst" : : : "memory");
	S2Svcs = 0;
	S2Esr = 0;
	S2Active = ETrue;
	const TUint64 r = sop64_enter(S2Jmp, ImagePa(S2L1));	// ASID 0, entries non-global, flushed on both sides
	S2Active = EFalse;
	if (r == 1)
		Kern::Printf("[sop64] S2 PASS: %u fast execs from AArch32 EL0 (svc #0x80000a), back at EL1", S2Svcs);
	else
		Kern::Printf("[sop64] S2 FAIL: result %d after %u svcs, ESR %08x%08x", (TInt)r, S2Svcs,
			(TUint)(S2Esr >> 32), (TUint)S2Esr);
	}

// SoP64: what this SoC offers 32-bit apps, published for user side (A::Init3, after the P&S init). Category = the system
// category, keys in Phorepoc's developer-menu range (core src/phedevmenu/phedevmenu.h has the same numbers):
//   KSop64CapsKey  (read-only)  bit 0 = native AArch32 at EL0 (ID_AA64PFR0_EL1.EL0 = 2), bit 1 = translation available
//   KSop64ModeKey  (WriteDeviceData)  0 Auto, 1 Native, 2 Translate -- the developer menu's "32-bit apps" choice, which
//                                     the loader reads per process; set from CenRep at boot (core PowerStatePlugin)
// The probe reads the boot CPU only; Phorepoc's SoCs so far have the same EL0 support on every core.
const TInt KSop64CapsKey = 0xE7015A64;
const TInt KSop64ModeKey = 0xE7015A65;
const TUint KSop64CapNative = 1, KSop64CapTranslate = 2;
// the translator addon (xa_exec.cpp hooks): linked in = translation is offered
extern "C" TInt Sop64XlateThreadEntry(DThread* aT, TUint32 aGuestPc, TUint32 aGuestSp, TUint64* aHostPc, TUint64* aLr) __attribute__((weak));

void Sop64Publish()
	{
	TUint64 pfr0;
	__asm__ __volatile__("mrs %0, id_aa64pfr0_el1" : "=r"(pfr0));
	const TInt caps = (((pfr0 & 0xF) == 2) ? KSop64CapNative : 0) | (Sop64XlateThreadEntry ? KSop64CapTranslate : 0);
	_LIT_SECURITY_POLICY_PASS(KPass);
	_LIT_SECURITY_POLICY_FAIL(KFail);
	_LIT_SECURITY_POLICY_C1(KWriteDev, ECapabilityWriteDeviceData);
	const TUid cat = { KUidSystemCategoryValue };
	RPropertyRef p;
	TInt r = p.Attach(cat, KSop64CapsKey);
	if (r == KErrNone)
		{
		r = p.Define(RProperty::EInt, KPass, KFail);
		if (r == KErrNone || r == KErrAlreadyExists)
			r = p.Set(caps);
		p.Close();
		}
	TInt r2 = p.Attach(cat, KSop64ModeKey);
	if (r2 == KErrNone)
		{
		r2 = p.Define(RProperty::EInt, KPass, KWriteDev);
		p.Close();
		}
	Kern::Printf("[sop64] caps %d (native AArch32 %s), mode property %d %d", caps, caps ? "yes" : "no", r, r2);
	}
