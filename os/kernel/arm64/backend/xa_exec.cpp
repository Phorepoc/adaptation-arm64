// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later
// xa_exec.cpp -- Phorepoc AArch64 (LP64), slice 3: the user-mode side of the kernel.
//   - the executive tables (the generated exec_kernel.h through execs.h, LP64 form: TUintPtr words);
//   - el0_sync: the svc exec dispatcher (the SVC ABI: svc #0, call number in w8, bit 31 = slow exec,
//     arguments x0-x3, EF_A extra arguments = a block the third argument points at, result in x0) and the
//     EL0 FP-access trap;
//   - Arm64_EnterUser: a user thread's first entry to EL0 (kernel/x86/ckernel.cia EpocThreadFunction shape);
//   - board_switch_as: the address-space switch the scheduler makes (TTBR0 + ASID; the flexible model's
//     DoProcessSwitch, memmodel/epoc/flexible/x86/xsched.cia shape).
// Provenance: basis: kernel/x86/ckernel.cia + cexec.cia, memmodel/epoc/flexible/x86/xsched.cia (EPL-1.0: the
//   create-info copy, entry reason, first-thread/reentry choice, the exec-table walk and flag meanings from
//   nkern.h); Arm ARM the LP64 layout.10/the LP64 layout (ESR EC 0x15, TTBR0 ASID field, SPSR EL0t). derived: adapted (Phorepoc).
//   not-read: Linux arch/arm64 (GPL). TODO = honest first cut.
#define INCLUDED_FROM_ASM		// memmodel.h: DMemModelProcess::iOsAsid readable by the scheduler hook
#include <memmodel.h>
#include <kernel/cache.h>
#include <u32std.h>
#include "mmu.h"

extern "C" void kputs(const char*);
extern "C" void fpu_trap(void);

/******************************************************************************
 * Executive tables (kernel/x86/cexec.cia: plain C arrays from the generated exec_kernel.h)
 ******************************************************************************/
GLREF_C TInt CalcKernelHeapUsed();
void GetLatencyValues(TInt aMode, TInt& aCount, TInt* aDest);
void KernMsgTest();
void InvalidExecHandler();
void InvalidFastExec();
void PreprocessHandler();

#define __GEN_KERNEL_EXEC_CODE__
#include "execs.h"

void InvalidFastExec() { InvalidExecHandler(); }
// The exec table's PreprocessHandler slot: never called through the table; el0_sync does EF_P itself
// (Arm64Preprocess).
void PreprocessHandler() { NKFault("TODO PreprocessHandler", 0); }

// kernel/win32/cexec.cpp + kernel/x86/cexec.cia arch handlers
void InvalidExecHandler() { K::PanicKernExec(EInvalidSystemCall); }
void KernMsgTest() {}
void GetLatencyValues(TInt, TInt& aCount, TInt*) { aCount = 0; }	// no latency instrumentation
TInt ExecHandler::SetFloatingPointMode(TFloatingPointMode, TFloatingPointRoundingMode) { return KErrNotSupported; }	// TODO FPCR
TInt ExecHandler::BreakPoint() { return 0; }
TInt ExecHandler::ProfileStart(TInt) { return 0; }
TInt ExecHandler::ProfileEnd(TInt) { return 0; }

/******************************************************************************
 * The svc dispatcher
 ******************************************************************************/
struct SA64UserFrame		// vectors.S SAVE_EL0 (288 bytes)
	{
	TUint64 iX[31];
	TUint64 iElr;
	TUint64 iSpsr;
	TUint64 iSpEl0;
	TUint64 iTpidrEl0;
	TUint64 iPad;
	};
__ASSERT_COMPILE(sizeof(SA64UserFrame) == 288);

typedef TUintPtr (*TA64Exec)(TUintPtr, TUintPtr, TUintPtr, TUintPtr, TUintPtr, TUintPtr, TUintPtr, TUintPtr);

extern "C" TBool Arm64_CallerIsUser()
	{
	DThread* t = TheCurrentThread;
	return t && t->iThreadType == EThreadUser;
	}

/******************************************************************************
 * Exceptions (kernel/x86/ckernel.cpp Exc::Dispatch / Exc::Fault shape, EPL-1.0). The arch exception record is
 * TArm64ExcInfo: the EL0 frame + ESR/FAR. A user thread that faults is panicked KERN-EXEC 3 (ECausedException);
 * a system-critical/permanent one, or one holding a fast mutex, faults the kernel.
 * User exception handlers: IsExceptionHandled -> the reentry point with KModuleEntryReasonException.
 * TODO: kernel-mode (EL1) aborts through here (today vectors.S exc_fatal), demand paging.
 ******************************************************************************/
struct TArm64ExcInfo
	{
	SA64UserFrame* iFrame;
	TUint64 iEsr;
	TUint64 iFar;
	};

// The user-visible exception record (the AArch64 sibling of x86's pushed TX86ExcInfo): the first word is the
// TExcType, as User::HandleException reads it; then the full EL0 register state, so euser can resume.
struct SA64UserExcInfo
	{
	TUint32 iType;
	TUint32 iPad;
	TUint64 iEsr;
	TUint64 iFar;
	TUint64 iX[31];
	TUint64 iSp;
	TUint64 iPc;
	TUint64 iSpsr;
	};

static void PrintRomAddr(const char* aWhat, TLinAddr aAddr);
extern "C" void Lp64RomWhere(const char* aWhat, TUint64 aAddr) __attribute__((weak));
extern "C" TUint32 Sop64XlateGuestOf(TUint64 aHostPc) __attribute__((weak));
static void DumpExcInfo(const TArm64ExcInfo& aX)
	{
	Kern::Printf("arm64 exception: ESR %lx (EC %x) PC %lx FAR %lx SP_EL0 %lx LR %lx", aX.iEsr,
		(TUint)(aX.iEsr >> 26) & 0x3f, aX.iFrame->iElr, aX.iFar, aX.iFrame->iSpEl0, aX.iFrame->iX[30]);
	PrintRomAddr("PC", aX.iFrame->iElr);		// the image + offset: an address maps only within its build
	PrintRomAddr("LR", aX.iFrame->iX[30]);
	// the thread + the argument registers: enough to tell which caller passed what
	Kern::Printf("  thread %O x0 %lx x1 %lx x2 %lx x3 %lx x19 %lx x20 %lx x29 %lx", TheCurrentThread,
		aX.iFrame->iX[0], aX.iFrame->iX[1], aX.iFrame->iX[2], aX.iFrame->iX[3], aX.iFrame->iX[19], aX.iFrame->iX[20],
		aX.iFrame->iX[29]);
	if (TheCurrentThread->iOwningProcess->iAttributes & DProcess::ESop64)
		{
		// SoP64 translated code: x0-x14 = the guest r0-r14 (r13 = sp, r14 = lr), then the code addresses above the
		// guest sp (EXE 0x00400000+, DLLs 0x7e000000+): the caller chain the translated frames do not record
		const TUint64* r = aX.iFrame->iX;
		Kern::Printf("  guest r4 %x r5 %x r6 %x r7 %x r8 %x r9 %x r10 %x r11 %x r12 %x sp %x lr %x", (TUint)r[4], (TUint)r[5],
			(TUint)r[6], (TUint)r[7], (TUint)r[8], (TUint)r[9], (TUint)r[10], (TUint)r[11], (TUint)r[12], (TUint)r[13], (TUint)r[14]);
		TUint32 c[8] = {0, 0, 0, 0, 0, 0, 0, 0}, w[128];
		TInt n = 0;
		const TUint64 sp = KUserWindowBase + (TUint32)r[13];
		TInt words = (TInt)((((sp | (KPageSize - 1)) + 1) - sp) / 4);		// to the page end (one safe read)
		if (words > 128) words = 128;
		if (!(sp & 3) && Kern::SafeRead((const TAny*)sp, w, words * 4) == NULL)
			for (TInt k = 0; k < words && n < 8; ++k)
				if ((w[k] >= 0x00400000u && w[k] < 0x01000000u) || (w[k] >= 0x7e000000u && w[k] < 0x80000000u))
					c[n++] = w[k];
		Kern::Printf("  guest stack code %x %x %x %x %x %x %x %x", c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7]);
		// the guest instruction the faulting host code translates (the SoP64 translator addon; weak = absent)
		if (Sop64XlateGuestOf)
			{
			const TUint32 g = Sop64XlateGuestOf(aX.iFrame->iElr);
			if (g)
				Kern::Printf("  guest pc %x", g);
			}
		}
	{	// the caller chain: the frame records (x29 -> {fp, lr}) of the faulting thread, each address first
		// translated by the MMU as an EL0 read (AT S1E0R; PAR bit 0 = would fault -> stop): which caller passed
		// matrixmenu's vfprintf its bad %s
	TUint64 fp = aX.iFrame->iX[29];
	Kern::Printf("  frames:");
	for (TInt i = 0; i < 8 && fp && !(fp & 7); ++i)
		{
		TUint64 par;
		__asm__ __volatile__("at s1e0r, %1; isb; mrs %0, par_el1" : "=r"(par) : "r"(fp));
		if (par & 1)
			break;
		const TUint64 nfp = ((const volatile TUint64*)fp)[0], lr = ((const volatile TUint64*)fp)[1];
		Kern::Printf("   #%d lr %lx", i, lr);
		if (nfp <= fp)
			break;
		fp = nfp;
		}
	// and a stack scan (frame pointers are omitted at -O2): the first 24 words above SP_EL0 that point into the
	// ROM's code (0x180000000..0x190000000) -- return addresses, outermost last
	TUint64 sp = aX.iFrame->iSpEl0 & ~7ull;
	TInt found = 0;
	for (TInt w = 0; w < 1024 && found < 24; ++w, sp += 8)
		{
		if ((sp & 0xfff) == 0 || w == 0)
			{
			TUint64 par;
			__asm__ __volatile__("at s1e0r, %1; isb; mrs %0, par_el1" : "=r"(par) : "r"(sp));
			if (par & 1)
				break;
			}
		const TUint64 v = *(const volatile TUint64*)sp;
		if (v >= 0x180000000ull && v < 0x190000000ull)
			{
			Kern::Printf("   sp+%x: %lx", (TUint)(w * 8), v);
			PrintRomAddr("  ", v);
			++found;
			}
		}
	}
	{	// the faulting address walked again by the MMU in this thread's address space (PAR_EL1 bit 0 = still a fault;
		// else the PA + attributes): tells a missing mapping from an ordering/TLB problem
	TUint64 par;
	__asm__ __volatile__("at s1e0w, %1; isb; mrs %0, par_el1" : "=r"(par) : "r"(aX.iFar));
	TUint64 ttbr0; __asm__ __volatile__("mrs %0, ttbr0_el1" : "=r"(ttbr0));
	Kern::Printf("  AT S1E0W(FAR) PAR %lx TTBR0 %lx", par, ttbr0);
	if (IsUserRange(aX.iFar, aX.iFar + 1))
		{
		const TInt asid = ((DMemModelProcess*)TheCurrentThread->iOwningProcess)->OsAsid();
		const TPde pde = *Mmu::PageDirectoryEntry(asid, aX.iFar);
		Kern::Printf("  PDE(FAR) kernel %lx this process (asid %d) %lx", (TUint64)*Mmu::PageDirectoryEntry(KKernelOsAsid, aX.iFar),
			asid, (TUint64)pde);
		const TPhysAddr ptPa = pde & KPdePtePhysAddrMask;
		SPageInfo* ppi = SPageInfo::SafeFromPhysAddr(ptPa);
		const TUint slot = ppi ? ppi->Index() : 0;
		// the slot's window address was unmapped, and the bootstrap linear map does not reach the
		// PT's PA. PT0 maps itself at KPageTableBase: its entry `slot` (only slots of the first 2 MB) = the window's own
		// mapping of that PT; plus the page's type / owner (a page-table page from the allocator, or something else?)
		const TPte winPte = slot < (KChunkSize >> KPageShift) ? ((const TPte*)KPageTableBase)[slot] : 0;
		Kern::Printf("  PT pa %lx: SPageInfo %s type %d paged %d owner %lx index %x; PT0[slot] %lx", (TUint64)ptPa,
			ppi ? "ok" : "NONE", ppi ? (TInt)ppi->Type() : -1, ppi ? (TInt)ppi->PagedState() : -1,
			ppi ? (TUint64)(TLinAddr)ppi->Owner() : 0, slot, (TUint64)winPte);
		{	//: PT0[0xE1] = 0 for an EManaged PT page. One hole or a range? populated slots, and slot-4..slot+4
		const TPte* pt0 = (const TPte*)KPageTableBase;
		TInt used = 0, last = -1;
		for (TInt j = 0; j < (TInt)(KChunkSize >> KPageShift); ++j)
			if (pt0[j] & 1) { ++used; last = j; }
		Kern::Printf("  PT0: %d slots mapped, highest %x", used, last);
		// (D107): this PT was committed as slot 0xAC (PT0[0xAC] maps it) but reads index 0xE1 here. Each
		// post-boot slot's page: does its SPageInfo index still equal its slot?
		for (TInt j = 0xa8; j <= last && j < 0xbc; ++j)
			if (pt0[j] & 1)
				{
				SPageInfo* q = SPageInfo::SafeFromPhysAddr(pt0[j] & KPdePtePhysAddrMask);
				Kern::Printf("  slot %x -> pa %lx: type %d index %x owner %lx", j, (TUint64)(pt0[j] & KPdePtePhysAddrMask),
					q ? (TInt)q->Type() : -1, q ? q->Index() : 0, q ? (TUint64)(TLinAddr)q->Owner() : 0);
				}
		//: only the bootstrap's 0..0xBB. Does the kernel write the table the MMU walks? the kernel PD's
		// window PDE (what Map() follows) vs the PT0 page the window's own slots point at
		Kern::Printf("  window PDE (kernel PD) %lx; PT0[0] %lx PT0[1] %lx; TTBR1 %lx", (TUint64)*Mmu::PageDirectoryEntry(KKernelOsAsid, KPageTableBase),
			(TUint64)pt0[0], (TUint64)pt0[1], ({ TUint64 t; __asm__ __volatile__("mrs %0, ttbr1_el1" : "=r"(t)); t; }));
		for (TInt j = (TInt)slot - 4; j <= (TInt)slot + 4; ++j)
			if (j >= 0 && j < (TInt)(KChunkSize >> KPageShift))
				Kern::Printf("  PT0[%x] %lx", j, (TUint64)pt0[j]);
		}
		TPte* pt = (pde & 3) == 3 && (winPte & 1) ?(TPte*)(KPageTableBase + ((TLinAddr)slot << KPageShift)) : NULL;
		if (pt)
			{	// FAR's PTE, and the first populated entries of that table (which part of its 2 MB is mapped)
			const TUint i = (aX.iFar & KChunkMask) >> KPageShift;
			Kern::Printf("  PT %lx: PTE[%d] %lx", (TUint64)(TLinAddr)pt, i, (TUint64)pt[i]);
			TInt shown = 0;
			for (TUint j = 0; j < (KChunkSize >> KPageShift) && shown < 4; ++j)
				if (pt[j]) { Kern::Printf("  PTE[%d] %lx", j, (TUint64)pt[j]); ++shown; }
			}
		}
	}
	// + the ROM-code words on the user stack (a backtrace without frame pointers; addr2line against the ROM map)
	TUint64 w[96];
	const TUint64 sp = aX.iFrame->iSpEl0;
	TInt n = (TInt)((((sp | (KPageSize - 1)) + 1) - sp) / 8);
	if (n > 96) n = 96;
	if (sp >= KUserWindowBase && sp < KRomLinearBase && !(sp & 7)
			&& Kern::SafeRead((const TAny*)sp, w, n * 8) == NULL)
		for (TInt i = 0; i < n; ++i)
			if (w[i] >= KRomLinearBase && w[i] < KRomLinearBase + 0x4000000)
				Kern::Printf("  ustack +%x: %lx", i * 8, w[i]);
	}

static TExcType EsrToType(TUint64 aEsr)
	{
	switch ((aEsr >> 26) & 0x3f)
		{
	// instruction / data abort = EExcPageFault: kernel/arm/ckernel.cpp hands EVERY user exception to the handler as
	// type 12 (EExcPageFault), and kernel/x86/ckernel.cpp VectorToType maps vector 14 (page fault) to it as well
	// (2026-11-28: was EExcAccessViolation, x86 vector 13's; pheexctest expects the page fault)
	case 0x20: case 0x21: return EExcPageFault;		// instruction abort
	case 0x24: case 0x25: return EExcPageFault;		// data abort
	case 0x22: case 0x26: return EExcAlignment;		// PC / SP alignment
	case 0x00: return EExcInvalidOpCode;			// unknown (undefined instruction)
	case 0x3c: return EExcBreakPoint;				// brk
	default: return EExcGeneral;
		}
	}

// an EL0 write to aAddr would translate (AT S1E0W, PAR_EL1.F = bit 0 clear)
static TBool UserWritable(TLinAddr aAddr)
	{
	TUint64 par;
	asm volatile("at s1e0w, %1\n\tisb\n\tmrs %0, par_el1" : "=r"(par) : "r"(aAddr) : "memory");
	return !(par & 1);
	}

TInt Arm64_PageFault(TLinAddr aPc, TUint64 aEsr, TLinAddr aAddr, TAny* aContext);		// xa_mmu.cpp

TInt M::DemandPagingFault(TAny* aExceptionInfo)
	{
	const TArm64ExcInfo& x = *(const TArm64ExcInfo*)aExceptionInfo;
	return Arm64_PageFault((TLinAddr)x.iFrame->iElr, x.iEsr, (TLinAddr)x.iFar, aExceptionInfo);
	}

// An abort of a program, before anything else is done about it: ETrue = its page is back, repeat the instruction.
// A 32-bit program (SoP64) sees its memory at the addresses below 4 GB.
static TBool UserPageFault(SA64UserFrame* aF, TUint64 aEsr)
	{
	TArm64ExcInfo x;
	x.iFrame = aF;
	x.iEsr = aEsr;
	__asm__ __volatile__("mrs %0, far_el1" : "=r"(x.iFar));
	if (x.iFar < KUserWindowBase && (TheCurrentThread->iOwningProcess->iAttributes & DProcess::ESop64))
		x.iFar += KUserWindowBase;
	__asm__ __volatile__("msr daifclr, #2" : : : "memory");
	const TBool back = M::DemandPagingFault(&x) == KErrNone;
	__asm__ __volatile__("msr daifset, #2" : : : "memory");
	return back;
	}

// the same for memory that may be away for a moment, its page being moved (ESR as of a write from EL0 that met no page)
static TBool UserStackWritable(TLinAddr aAddr)
	{
	return UserWritable(aAddr) || Arm64_PageFault(0, (0x24ul << 26) | 0x47, aAddr, NULL) == KErrNone;
	}

void Exc::Dispatch(TAny* aPtr, NThread*)
	{
	TArm64ExcInfo& x = *(TArm64ExcInfo*)aPtr;
	DThread* pT = TheCurrentThread;
	TExcTrap* xt = pT->iExcTrap;
	if (xt)
		(*xt->iHandler)(xt, pT, aPtr);		// the thread handles exceptions (e.g. the IPC copy traps)
	if (NKern::HeldFastMutex())				// held a fast mutex when the exception occurred
		Exc::Fault(aPtr);
	NKern::LockSystem();
	const TBool fromUser = x.iFrame && !(x.iFrame->iSpsr & 0xf);	// EL0 (either state); else el1_abort's frame
	if (pT->iThreadType == EThreadUser && fromUser)
		{
		const TExcType type = EsrToType(x.iEsr);
		if (pT->IsExceptionHandled(type))
			{
			// the thread's own handler (User::SetExceptionHandler; x86 PushExcInfoOnUserStack + the reentry with
			// KModuleEntryReasonException): an SA64UserExcInfo block below the user sp, then the process's
			// reentry point (_E32Startup) runs User::HandleException(block) and resumes from the block
			pT->iFlags |= KThreadFlagLastChance;
			NKern::UnlockSystem();
			SA64UserFrame& f = *x.iFrame;
			SA64UserExcInfo info;
			info.iType = (TUint32)type;
			info.iPad = 0;
			info.iEsr = x.iEsr;
			info.iFar = x.iFar;
			memcpy(info.iX, f.iX, sizeof(info.iX));
			info.iSp = f.iSpEl0;
			info.iPc = f.iElr;
			info.iSpsr = f.iSpsr;
			const TLinAddr block = (f.iSpEl0 - sizeof(SA64UserExcInfo)) & ~(TLinAddr)15;
			// the record goes below the user sp; after a stack overflow (the usual fault) that page is not
			// mapped. Probe both ends as EL0 writes first; unwritable -> as the real kernel ends up: the thread
			// gets no handler call, and the exception takes the unhandled path below
			if (!UserStackWritable(block) || !UserStackWritable(block + sizeof(info) - 1))
				{
				NKern::LockSystem();
				goto unhandled;
				}
			kumemput((TAny*)block, &info, sizeof(info));
			f.iSpEl0 = block;
			f.iElr = (TUint64)pT->iOwningProcess->iReentryPoint;
			f.iX[0] = KModuleEntryReasonException;
			f.iX[1] = block;
			return;
			}
		}
unhandled:
	if (pT->iFlags & (KThreadFlagSystemCritical|KThreadFlagSystemPermanent))
		Exc::Fault(aPtr);
	NKern::UnlockSystem();
	TUint m = DKernelEventHandler::Dispatch(EEventHwExc, aPtr, NULL);
	if (m & DKernelEventHandler::EExcHandled)
		return;
	if (fromUser)
		DumpExcInfo(x);
	else
		Kern::Printf("arm64 bad user address %lx in a kernel call: ESR %lx PC %lx LR %lx thread %O", x.iFar, x.iEsr,
			x.iFrame->iElr, x.iFrame->iX[30], pT);
	K::PanicKernExec(ECausedException);		// KERN-EXEC 3
	}

TLinAddr Arm64_ExcFaultAddress(TAny* aContext)
	{
	return (TLinAddr)((TArm64ExcInfo*)aContext)->iFar;
	}

// A data abort of the kernel itself (vectors.S el1_abort_entry), as kernel/arm/ckernel.cpp Exc::Dispatch (EPL-1.0) treats it: a
// safe copy returns the address; a thread with an exception trap leaves through it (an IPC copy with a bad client
// descriptor: KErrBadDescriptor); a user thread whose call touched a bad address of its own is panicked KERN-EXEC 3. Everything
// else is a fault of the kernel. Returns 1 = go on at aF->iElr, 0 = fatal (interrupts not touched).
extern "C" TInt el1_abort(SA64UserFrame* aF)
	{
	extern char a64_safe_copy_start[] __asm__("a64_safe_copy"), a64_safe_copy_fault[];
	TArm64ExcInfo x;
	x.iFrame = aF;
	__asm__ __volatile__("mrs %0, esr_el1" : "=r"(x.iEsr));
	__asm__ __volatile__("mrs %0, far_el1" : "=r"(x.iFar));
	// the kernel copies from or to a program whose page is being moved: wait for the page and repeat the access
	if (!K::Initialising && !(aF->iSpsr & 0x80) && NKern::CurrentContext() == NKern::EThread && !NKern::KernelLocked()
			&& (!NKern::HeldFastMutex() || TheCurrentThread->iPagingExcTrap))
		{
		__asm__ __volatile__("msr daifclr, #2" : : : "memory");
		const TInt r = M::DemandPagingFault(&x);
		__asm__ __volatile__("msr daifset, #2" : : : "memory");		// the way back loads ELR_EL1 and SPSR_EL1
		if (r == KErrNone)
			return 1;
		}
	if (aF->iElr >= (TUint64)a64_safe_copy_start && aF->iElr < (TUint64)a64_safe_copy_fault)
		{
		aF->iX[0] = x.iFar ? x.iFar : 1;		// NULL would mean "copied"
		aF->iElr = (TUint64)a64_safe_copy_fault;
		return 1;
		}
	// the rest needs a thread that can leave its call: no interrupts off, no handler, no kernel lock, no fast mutex
	if (K::Initialising || (aF->iSpsr & 0x80) || NKern::CurrentContext() != NKern::EThread || NKern::KernelLocked()
			|| NKern::HeldFastMutex())
		return 0;
	DThread* t = TheCurrentThread;
	const TBool user = IsUserRange(x.iFar, x.iFar + 1);
	if (!t->iExcTrap && (t->iThreadType != EThreadUser || !user || t->iNThread.iCsCount || t->iExitType != EExitPending))
		return 0;
	aF->iSpEl0 = 0;		// the live SP_EL0 may be another thread's by now
	__asm__ __volatile__("msr daifclr, #2" : : : "memory");
	Exc::Dispatch(&x, NULL);
	Exc::Fault(&x);		// a trap handler or an event handler returned: the access cannot be repeated
	return 0;
	}

EXPORT_C void Exc::Fault(TAny* aPtr)
	{
	TArm64ExcInfo& x = *(TArm64ExcInfo*)aPtr;
	DumpExcInfo(x);
	TheSuperPage().iKernelExcId = (TInt)EsrToType(x.iEsr);
	Kern::Fault("Exception", K::ESystemException);
	}

static void UserFault(SA64UserFrame* aF, TUint64 aEsr)
	{
	TArm64ExcInfo x;
	x.iFrame = aF;
	x.iEsr = aEsr;
	__asm__ __volatile__("mrs %0, far_el1" : "=r"(x.iFar));
	__asm__ __volatile__("msr daifclr, #2" : : : "memory");	// thread context, interrupts on (as an exec)
	Exc::Dispatch(&x, NULL);
	__asm__ __volatile__("msr daifset, #2" : : : "memory");
	}

// EF_P (kernel/win32/cexec.cpp Win32PreprocessHandler shape): with the system lock held, turn the handle in the
// first argument into the kernel object (flags' low 6 bits = object type + 1, or an IPC message kind).
static void Arm64Preprocess(TUintPtr* aArgs, TUint32 aFlags)
	{
	DThread* t = TheCurrentThread;
	aFlags &= 0x3f;
	if (aFlags >= EIpcMessageD)
		{
		RMessageK* m = RMessageK::MessageK((TInt)aArgs[0], t);
		if (m == NULL || (aFlags != EIpcMessageD && m->iFunction == RMessage2::EDisConnect))
			K::PanicCurrentThread(EBadMessageHandle);
		// LP64: the handle is the RMessageK's 32-bit offset in the kernel window (LP64 KPack32), not its address as on
		// the 32-bit ports, so the handler gets the unpacked pointer (MessageComplete faulted on the raw handle)
		aArgs[0] = (aFlags == EIpcClient) ? (TUintPtr)m->iClient : (TUintPtr)m;
		return;
		}
	DObject* obj = Kern::ObjectFromHandle(t, (TInt)aArgs[0], TObjectType(TInt(aFlags) - 1));
	if (obj)
		aArgs[0] = (TUintPtr)obj;
	else
		K::PanicCurrentThread(EBadHandle);
	}

// run the current thread's queued TUserModeCallbacks on the way back to EL0 (nkernsmp/x86/vectors.cia
// run_user_mode_callbacks: the TClientRequest completions -- Kern::QueueRequestComplete signals the thread and
// queues the callback that writes the TRequestStatus; without this a completed request stays KRequestPending).
// Entered and left with interrupts off; runs the callbacks in a critical section with interrupts on.
// vectors.S sync_el0's lean fast-exec path (n != 0, interrupts off): the handler, and whether completions are queued
extern "C" TUintPtr el0_fast_exec(TUintPtr a0, TUintPtr a1, TUintPtr a2, TUintPtr a3, TUint32 n)
	{
	TA64Exec f = (n < (TUint32)EpocFastExecTable[0]) ? (TA64Exec)EpocFastExecTable[n] : (TA64Exec)&InvalidFastExec;
	return (*f)(a0, a1, a2, a3, 0, 0, 0, 0);
	}

extern "C" TBool el0_callbacks_pending()
	{
	return (TLinAddr)NKern::CurrentThread()->iUserModeCallbacks >= 4;	// el0_user_callbacks' test
	}

extern "C" void el0_user_callbacks()
	{
	NThreadBase* t = NKern::CurrentThread();
	while ((TLinAddr)t->iUserModeCallbacks >= 4)	// 1 = the thread is exiting (callbacks moved / cancelled)
		{
		__asm__ __volatile__("msr daifclr, #2" : : : "memory");
		NKern::ThreadEnterCS();
		TUserModeCallback* l = (TUserModeCallback*)__e32_atomic_swp_ord_ptr(&t->iUserModeCallbacks, NULL);
		while (l)
			{
			TUserModeCallback* cb = l;
			l = l->iNext;
			cb->iNext = KUserModeCallbackUnqueued;
			__e32_memory_barrier();
			cb->iFunc(cb, EUserModeCallbackRun);
			}
		NKern::ThreadLeaveCS();
		__asm__ __volatile__("msr daifset, #2" : : : "memory");
		}
	}

// the code segment holding aAddr, named: "libc.dll+48be0" -- an address alone only maps within the very build
// that printed it (the kernel's size moves every ROM image). The kernel's own lookup (Kern::CodeSegFromAddress under
// the code-seg mutex; callers run in thread context without the system lock). A first cut walked aboot's ROM
// directory tree and faulted / hung on it; called from the exit dump too, the mutex wait
// hung the panic path: the exception dump only.
static void PrintRomAddr(const char* aWhat, TLinAddr aAddr)
	{
	if (NKern::HeldFastMutex() || NKern::KernelLocked())
		return;
	Kern::AccessCode();
	DCodeSeg* s = Kern::CodeSegFromAddress(aAddr, TheCurrentThread->iOwningProcess);
	const TBool named = s && aAddr >= s->iRunAddress;
	if (named)
		Kern::Printf("  [addr] %s = %S+%x", aWhat, &s->iRootName, (TUint)(aAddr - s->iRunAddress));
	Kern::EndAccessCode();
	// no code seg holds it (an XIP image this process reached without a code seg of its own: the DownloadMgrServer
	// fault, PC unnamed, 2026-12-18): the ROM builder's table of every XIP image's code range
	if (!named && Lp64RomWhere)
		Lp64RomWhere(aWhat, aAddr);
	}

// bring-up: the last EL0 entry frame per CPU, for the exit print (LP64): where a panicking thread called from
// (2026-11-27) per CPU: one shared slot lost a self-panicking thread's frame to another CPU's entry (efile.exe::Main
// USER 0: the slot held efile's LoaderThread, entered on another CPU in between)
static SA64UserFrame* volatile LastEl0FrameC[KMaxCpus];
static NThread* volatile LastEl0ThreadC[KMaxCpus];
static TUint64 LastEl0PcC[KMaxCpus], LastEl0LrC[KMaxCpus];	// copied at entry: the exit dump never reads another thread's frame/DThread (review 2026-11-27)
extern "C" void Lp64RomWhere(const char* aWhat, TUint64 aAddr) __attribute__((weak));
// SoP64: the last 32-bit slow execs (thread, exec number, r0, r1), for the exit print: a 32-bit thread panicked
// KERN-EXEC 0 (a bad handle) inside an exec has no LP64 EL0 frame to show
struct SSop64ExecRec { NThread* iThread; TUint32 iExec; TUint32 iA0; TUint32 iA1; TUint32 iPc; TUint32 iLr; };
static const TInt KSop64ExecRing = 2048;
static SSop64ExecRec Sop64ExecRing[KSop64ExecRing];
static TUint32 Sop64ExecNext;
static void Sop64ExecRecord(TUint32 aExec, TUint32 aA0, TUint32 aA1, TUint32 aPc = 0, TUint32 aLr = 0)
	{
	const TUint32 n = __e32_atomic_add_ord32(&Sop64ExecNext, 1) % KSop64ExecRing;
	SSop64ExecRec& r = Sop64ExecRing[n];
	r.iThread = NKern::CurrentThread(); r.iExec = aExec; r.iA0 = aA0; r.iA1 = aA1; r.iPc = aPc; r.iLr = aLr;
	}
// SoP64: UserSvr::RomHeaderAddress for a 32-bit process. Its C++ runtime (drtaeabi) reads TRomHeader+188, the ROM
// exception search table, to unwind ROM code; the ROM here is the 64-bit one (other layout, no 32-bit code), so a 32-bit
// process gets a header whose fields are all zero: a 256-byte zero run in the ROM header's own page, which every process
// can read (found once, checked by probing). 0 when none is found (the unwinder then faults as before).
static TUint32 Sop64RomHeader32Va;
static TBool Sop64RomHeader32Done;
static TUint32 Sop64RomHeader32()
	{
	if (Sop64RomHeader32Done)
		return Sop64RomHeader32Va;
	Sop64RomHeader32Done = ETrue;
	typedef TLinAddr (*TRomHdrFn)();
	const TLinAddr hdr = ((TRomHdrFn)EpocFastExecTable[17])();
	const TLinAddr page = hdr & ~(TLinAddr)0xFFF;
	TUint64 par;
	__asm__ __volatile__("at s1e0r, %1; isb; mrs %0, par_el1" : "=r"(par) : "r"(page));
	if (!(par & 1) && page >= KUserWindowBase && page < KUserWindowBase + 0x100000000ul)
		{
		const TUint32* w = (const TUint32*)page;
		for (TInt start = (TInt)((hdr - page) / 4) + 64; start + 64 <= 1024; start += 64)
			{
			TInt k = 0;
			while (k < 64 && !w[start + k])
				++k;
			if (k == 64)
				{
				Sop64RomHeader32Va = (TUint32)(page + start * 4 - KUserWindowBase);
				break;
				}
			}
		}
	Kern::Printf("[sop64] RomHeaderAddress for 32-bit processes: %08x (64-bit header %lx)", Sop64RomHeader32Va, (unsigned long)hdr);
	return Sop64RomHeader32Va;
	}

static void Sop64ExecDump()
	{
	NThread* me = NKern::CurrentThread();
	const TUint32 end = Sop64ExecNext;
	TInt shown = 0;
	for (TUint32 k = 1; k <= (TUint32)KSop64ExecRing && shown < 48; ++k)
		{
		const SSop64ExecRec& r = Sop64ExecRing[(end - k) % KSop64ExecRing];
		if (r.iThread == me)
			{
			Kern::Printf("  [exit] 32-bit exec %d (%08x %08x) pc %08x lr %08x", r.iExec, r.iA0, r.iA1, r.iPc, r.iLr);
			++shown;
			}
		}
	}
extern "C" void Lp64DumpUserCaller()
	{
	if (TheCurrentThread->iOwningProcess->iAttributes & DProcess::ESop64)
		Sop64ExecDump();
	const TInt c = NKern::CurrentCpu();
	SA64UserFrame* f = LastEl0FrameC[c];
	if (!f) { Kern::Printf("  [exit] no EL0 frame"); return; }
	{	// (2026-11-30) the kernel-side call chain of the exiting thread (it exits in its own context): the kernel-text
		// words on its supervisor stack, newest first -- a thread panicked KERN-EXEC 0 before its first EL0 entry
		// (ewsrv's pthread) has no user frame at all, only this. Bounded by the stack's top and 24 entries.
	extern char _start[] __attribute__((weak)), _etext[] __attribute__((weak));
	DThread* t = TheCurrentThread;
	TUint64 sp; __asm__ __volatile__("mov %0, sp" : "=r"(sp));
	const TUint64 top = (TUint64)t->iSupervisorStack + t->iSupervisorStackSize;
	if (_start && _etext && sp < top && top - sp <= (TUint64)t->iSupervisorStackSize)
		{
		TInt n = 0;
		for (const TUint64* w = (const TUint64*)sp; (TUint64)w < top && n < 24; ++w)
			if (*w >= (TUint64)_start && *w < (TUint64)_etext) { Kern::Printf("  [exit] kstack %08x%08x", (TUint)(*w >> 32), (TUint)*w); ++n; }
		}
	}
	if (LastEl0ThreadC[c] != NKern::CurrentThread())
		{	// another thread's frame: its stack is in ANOTHER process's address space (or gone) -- reading it through
			// kumemget took a kernel data abort (after a WSERV panic). Print nothing.
		Kern::Printf("  [exit] (no EL0 frame of this thread)");
		// (2026-11-27) the last EL0 entry is most often the KILLER (RThread::Panic/Kill on this thread: efile.exe::Main
		// USER 0 on a phone board): its name + PC/LR -- the frame is on its kernel stack (the kernel's
		// address space), only its user stack is out of reach
		Kern::Printf("  [exit] last EL0 entry on this CPU: PC %08x%08x LR %08x%08x", (TUint)(LastEl0PcC[c] >> 32), (TUint)LastEl0PcC[c],
			(TUint)(LastEl0LrC[c] >> 32), (TUint)LastEl0LrC[c]);
		if (Lp64RomWhere) { Lp64RomWhere("PC", LastEl0PcC[c]); Lp64RomWhere("LR", LastEl0LrC[c]); }
		return;
		}
	Kern::Printf("  [exit] user PC %08x%08x LR %08x%08x SP %08x%08x", (TUint)(f->iElr >> 32), (TUint)f->iElr,
		(TUint)(f->iX[30] >> 32), (TUint)f->iX[30], (TUint)(f->iSpEl0 >> 32), (TUint)f->iSpEl0);
	if (Lp64RomWhere) { Lp64RomWhere("PC", f->iElr); Lp64RomWhere("LR", f->iX[30]); }
	const TUint64* sp = (const TUint64*)f->iSpEl0;
	// only up to the end of SP's page: a thread near its stack top (FeatMgrServer's exit at SP ..df80) read past
	// the stack into the unmapped guard -- a kernel data abort in kumemget
	TInt lim = (TInt)((0x1000 - (f->iSpEl0 & 0xfff)) / 8);
	// (2026-11-27) up to the thread's own stack top when SP lies in its user stack (mapped through to the top): the page
	// end alone cut mdsserver's heap panic at euser's frames (SP ..af90: 14 words, the caller beyond)
	const TLinAddr run = TheCurrentThread->iUserStackRunAddress, top = run + TheCurrentThread->iUserStackSize;
	if (run && f->iSpEl0 >= run && f->iSpEl0 < top) lim = (TInt)((top - f->iSpEl0) / 8);
	for (TInt i = 0, n = 0; i < 1024 && i < lim && n < 24; ++i)		// return addresses on the user stack (ROM code)
		{
		TUint64 w = 0;
		if (Kern::SafeRead(sp + i, &w, 8))		// a stack overflow: SP is below the stack
			break;
		if ((w >> 32) == 1 && (TUint32)w >= 0x80000000u)
			{ Kern::Printf("  [exit] stack +%03x: %08x%08x", i * 8, (TUint)(w >> 32), (TUint)w); if (Lp64RomWhere) Lp64RomWhere("  ^", w); ++n; }
		}
	}

const TUint32 KSop64XlateSvc = 0x5A64;	// SoP64: the svc of translated A32 code (= the translator's KSvcMarker)
const TUint32 KSop64XlateMissSvc = 0x5A65;	// SoP64: translated code left its section (w16 = the guest address)
static void Sop64Svc32(SA64UserFrame* aF, TUint32 imm, TUint64 esr);
// SoP64 translation: a kernel addon (recipes/kernel.sh PHOREPOC_KERNEL_ADDONS) defines these; weak = no translator
// in this kernel (32-bit processes then run native AArch32 only).
//   Sop64XlateThreadEntry: a 32-bit process's thread is about to enter user mode at aGuestPc (sp aGuestSp). KErrNone =
//     the process runs translated: enter AArch64 EL0 at *aHostPc with x30 = *aLr. Anything else = native AArch32.
//   Sop64XlateMiss: translated code left its section ("svc #0x5A65", w16 = the guest target): set the frame's ELR
//     (and x30) to the target's translation. KErrNone = done; else the thread faults.
extern "C" TInt Sop64XlateThreadEntry(DThread* aT, TUint32 aGuestPc, TUint32 aGuestSp, TUint64* aHostPc, TUint64* aLr) __attribute__((weak));
extern "C" TInt Sop64XlateMiss(SA64UserFrame* aF) __attribute__((weak));
//   Sop64XlateTrap: translated code reached a word it could not translate ("brk #<word index>"): name the guest address
//     on the debug port (the thread then faults as before).
extern "C" TBool Sop64XlateTrap(SA64UserFrame* aF, TUint64 aEsr) __attribute__((weak));	// ETrue = translated again: resume

extern "C" void el0_sync(SA64UserFrame* aF)
	{
	const TInt c = NKern::CurrentCpu(); LastEl0FrameC[c] = aF; LastEl0ThreadC[c] = NKern::CurrentThread(); LastEl0PcC[c] = aF->iElr; LastEl0LrC[c] = aF->iX[30];
	TUint64 esr; __asm__ __volatile__("mrs %0, esr_el1" : "=r"(esr));
	const TUint ec = (TUint)(esr >> 26) & 0x3f;
	if (ec == 0x07)		// FP/SIMD access trapped (lazy FP context)
		{
		fpu_trap();
		return;
		}
	if (ec != 0x15)		// not SVC64
		{
		if (UserPageFault(aF, esr))
			return;
		if (ec == 0x3c && Sop64XlateTrap && (TheCurrentThread->iOwningProcess->iAttributes & DProcess::ESop64))
			{
			__asm__ __volatile__("msr daifclr, #2" : : : "memory");
			const TBool resume = Sop64XlateTrap(aF, esr);
			__asm__ __volatile__("msr daifset, #2" : : : "memory");
			if (resume)
				return;
			}
		UserFault(aF, esr);		// returns when the thread's own exception handler takes it
		return;
		}
	// SoP64 translated code (Phorepoc/SoP64 translator): an A32 "svc #n" became "mov w16, #n; svc #KSop64XlateSvc" -- the
	// 32-bit exec path, the guest registers in x0-x14. Only for a 32-bit process: an LP64 thread's svc #0x5A64 is an
	// ordinary exec call (its number is in x8).
	if ((esr & 0xffffu) == KSop64XlateSvc && (TheCurrentThread->iOwningProcess->iAttributes & DProcess::ESop64))
		{
		Sop64Svc32(aF, (TUint32)aF->iX[16] & 0xffffffu, esr);
		return;
		}
	if ((esr & 0xffffu) == KSop64XlateMissSvc && (TheCurrentThread->iOwningProcess->iAttributes & DProcess::ESop64) && Sop64XlateMiss)
		{
		__asm__ __volatile__("msr daifclr, #2" : : : "memory");
		const TInt r = Sop64XlateMiss(aF);
		__asm__ __volatile__("msr daifset, #2" : : : "memory");
		if (r != KErrNone)
			UserFault(aF, esr);
		return;
		}
	const TUint32 n = (TUint32)aF->iX[8];
	if (!(n & 0x80000000u))
		{
		// fast exec: interrupts stay off (nkern.h SFastExecTable: entry 0 = the implicit WaitForAnyRequest)
		if (n == 0)
			{
			__asm__ __volatile__("msr daifclr, #2" : : : "memory");
			NKern::WaitForAnyRequest();
			__asm__ __volatile__("msr daifset, #2" : : : "memory");
			return;
			}
		TA64Exec f = (n < (TUint32)EpocFastExecTable[0]) ? (TA64Exec)EpocFastExecTable[n] : (TA64Exec)&InvalidFastExec;
		aF->iX[0] = (*f)(aF->iX[0], aF->iX[1], aF->iX[2], aF->iX[3], 0, 0, 0, 0);
		return;
		}
	const TUint32 i = n & 0x7fffffffu;
	TUint32 flags = 0;
	TA64Exec f = (TA64Exec)EpocSlowExecTable[1];				// the invalid-exec handler
	if (i < (TUint32)EpocSlowExecTable[0])
		{
		flags = (TUint32)EpocSlowExecTable[3 + 2*i];
		f = (TA64Exec)EpocSlowExecTable[4 + 2*i];
		}
	TUintPtr a[8] = { aF->iX[0], aF->iX[1], aF->iX[2], aF->iX[3], 0, 0, 0, 0 };
	TUintPtr extraArgs[8];
	__asm__ __volatile__("msr daifclr, #2" : : : "memory");
	if (flags & KExecFlagExtraArgMask)
		{
		// EF_A2..EF_A8 (nkernsmp/x86/vectors.cia slow_exec_extra_args): the THIRD argument points at a block of
		// ((flags >> 26) & 7) + 1 words in user memory (TIpcArgs, SIpcCopyInfo, BTrace::SExecExtension); the
		// dispatcher copies it to the kernel stack and passes the copy's address instead (a NULL pointer = zeros).
		// LP64: the words are TUintPtr (the structs' LP64 layouts: TIpcArgs 5 x 8, SExecExtension 3 x 8, LP64).
		const TInt extra = (TInt)((flags >> 26) & 7) + 1;
		if (a[2])
			kumemget(extraArgs, (const TAny*)a[2], extra * (TInt)sizeof(TUintPtr));
		else
			memclr(extraArgs, extra * sizeof(TUintPtr));
		a[2] = (TUintPtr)extraArgs;
		}
	// (2026-11-27) every PANIC through Exec::ThreadKill (User::Panic = the current-thread handle, RThread::Panic = another
	// thread's): who, on which handle, from where. efile.exe::Main died USER 0 with no EL0 frame of its own
	if (f == (TA64Exec)&ExecHandler::ThreadKill && (TInt)a[1] == EExitPanic)
		{
		TBuf8<KMaxFullName> n; TheCurrentThread->FullName(n);
		Kern::Printf("  [kill] %S: panic handle %08x reason %d, PC %08x%08x LR %08x%08x", &n, (TUint)a[0], (TInt)a[2],
			(TUint)(aF->iElr >> 32), (TUint)aF->iElr, (TUint)(aF->iX[30] >> 32), (TUint)aF->iX[30]);
		if (Lp64RomWhere) { Lp64RomWhere("PC", aF->iElr); Lp64RomWhere("LR", aF->iX[30]); }
		if ((TUint)a[0] == 0xffff8001u)	// a self-panic: this thread's own user stack (the caller of User::Panic)
			{
			Lp64DumpUserCaller();
			// (2026-11-30) this exec's own frame-pointer chain (x29 -> {next x29, x30}): the callers of User::Panic.
			// The per-CPU EL0 frame above is the thread's last EXCEPTION entry, not this exec. Bounded by the
			// thread's user stack and 10 frames.
			DThread* t = TheCurrentThread;
			const TUint64 lo = (TUint64)t->iUserStackRunAddress, hi = lo + (TUint64)t->iUserStackSize;
			TUint64 fp = aF->iX[29];
			Kern::Printf("  [kill] fp %08x%08x sp %08x%08x stack %08x%08x+%x", (TUint)(fp >> 32), (TUint)fp,
				(TUint)(aF->iSpEl0 >> 32), (TUint)aF->iSpEl0, (TUint)(lo >> 32), (TUint)lo, (TUint)(hi - lo));
			for (TInt k = 0; k < 10 && fp >= lo && fp + 16 <= hi && !(fp & 7); ++k)
				{
				TUint64 rec[2];
				if (Kern::SafeRead((const TAny*)fp, rec, sizeof(rec)))
					break;
				Kern::Printf("  [kill] caller %d: %08x%08x", k, (TUint)(rec[1] >> 32), (TUint)rec[1]);
				if (Lp64RomWhere) Lp64RomWhere("caller", rec[1]);
				if (rec[0] <= fp) break;
				fp = rec[0];
				}
			// and the words on the user stack above SP that look like ROM code addresses (frames without records)
			TUint64 sp = aF->iSpEl0;
			for (TInt k = 0, hits = 0; k < 96 && hits < 20 && sp >= lo && sp + 8 <= hi; ++k, sp += 8)
				{
				TUint64 w;
				if (Kern::SafeRead((const TAny*)sp, &w, sizeof(w)))
					break;
				if (w >= 0x180000000ull && w < 0x1a0000000ull)
					{
					Kern::Printf("  [kill] stack +%03x: %08x%08x", (TUint)(sp - aF->iSpEl0), (TUint)(w >> 32), (TUint)w);
					if (Lp64RomWhere) Lp64RomWhere("^", w);
					++hits;
					}
				}
			}
		}
	if (flags & KExecFlagClaim)
		NKern::LockSystem();
	if (flags & KExecFlagPreprocess)
		Arm64Preprocess(a, flags);			// with the system lock held (EF_P always comes with EF_C)
	TUintPtr r = (*f)(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
	if (flags & KExecFlagRelease)
		NKern::UnlockSystem();
	__asm__ __volatile__("msr daifset, #2" : : : "memory");
	aF->iX[0] = r;
	}

/******************************************************************************
 * SoP64 rung S2 (docs: sop64.md): an exception from AArch32 EL0 (vectors.S sync_el0_32). The frame is the AArch64
 * one: r0-r14 in iX[0..14] (their upper halves are not the thread's), ELR = the AArch32 PC. An A32 SVC's 24-bit
 * immediate is the 32-bit EKA2 exec number (u32exec.h: EXECUTIVE_FAST = bit 23); ESR keeps only its low 16 bits,
 * so it is read from the instruction at ELR-4. S2 serves fast execs with the arguments zero-extended and the
 * result cut to 32 bits; slow execs and the per-exec argument shapes are rung S5 (thunks from the exec table).
 ******************************************************************************/
#include <kernel/sop64_execs.h>	// recipes/kernel.sh: sop64_execs.py from execs.txt + exec_enum.h

// SoP64: a ring of the last 32 IPC requests from 32-bit threads (server, function, sync), printed on a 32-bit death
struct SSop64Ipc { TBuf8<32> iServer; TInt iFn; TBool iSync; };
static SSop64Ipc Sop64IpcRing[32];
static TInt Sop64IpcNext;
static TUint32 Sop64WsRing[16];	// the last 16 WSERV messages other than the command buffer
static TInt Sop64WsNext;
static void Sop64IpcRecord(const TDesC8& aServer, TInt aFn, TBool aSync)
	{
	if (aFn != 4 && aServer.Length() > 2 && aServer[1] == 'W' && aServer[2] == 'i')	// WSERV, not a command buffer
		{
		TInt w = __e32_atomic_add_ord32(&Sop64WsNext, 1) & 15;
		Sop64WsRing[w] = aFn | (aSync ? 0x80000000u : 0);
		}
	TInt i = __e32_atomic_add_ord32(&Sop64IpcNext, 1) & 31;
	Sop64IpcRing[i].iServer = aServer;
	Sop64IpcRing[i].iFn = aFn;
	Sop64IpcRing[i].iSync = aSync;
	}
TInt Sop64IpcCount() { return Sop64IpcNext; }

// every 32-bit thread: what it waits on (DThread::iWaitObj) and where its user code stopped (the EL0 frame at the top
// of its supervisor stack: AArch32 pc = ELR, lr = x14, sp = x13) -- a silent 32-bit app's blocking point
void Sop64ThreadsDump()
	{
	DObjectCon* con = Kern::Containers()[EThread];
	NKern::ThreadEnterCS();
	con->Wait();
	for (TInt i = 0; i < con->Count(); ++i)
		{
		DThread* t = (DThread*)(*con)[i];
		if (!(t->iOwningProcess->iAttributes & DProcess::ESop64) || !t->iSupervisorStack)
			continue;
		const TLinAddr top = ((TLinAddr)t->iSupervisorStack + t->iSupervisorStackSize) & ~(TLinAddr)0xF;
		const SA64UserFrame* f = (const SA64UserFrame*)(top - sizeof(SA64UserFrame));
		TBuf<32> wn;
		DObject* w = (DObject*)t->iWaitObj;
		if (w)
			w->Name(wn);
		Kern::Printf("[thr32] %O mstate %d wait %S pc %08x lr %08x sp %08x", t, (TInt)t->iNThread.iSpare1, &wn,
			(TUint)f->iElr, (TUint)f->iX[14], (TUint)f->iX[13]);
		}
	con->Signal();
	NKern::ThreadLeaveCS();
	}
extern "C" void Sop64IpcRingDump()
	{
	for (TInt k = (Sop64WsNext > 16 ? Sop64WsNext - 16 : 0); k < Sop64WsNext; ++k)
		Kern::Printf("[ipc32] ws #%d fn %x%s", k, Sop64WsRing[k & 15] & 0x7fffffff, (Sop64WsRing[k & 15] >> 31) ? " sync" : "");
	const TInt n = Sop64IpcNext;
	for (TInt k = (n > 32 ? n - 32 : 0); k < n; ++k)
		{
		const SSop64Ipc& r = Sop64IpcRing[k & 31];
		Kern::Printf("[ipc32] #%d -> %S fn %d%s", k, &r.iServer, r.iFn, r.iSync ? " sync" : "");
		}
	}
extern "C" TBool Sop64TestSvc(TUint32 aImm, TUint64 aEsr);
// A 32-bit (SoP64) thread's address x is its process's memory at 4 GB + x (the S3 alias): the kernel reads and writes
// it there, where the user-pointer checks (kumemget/kumemput) expect user memory. The S2 boot test (a kernel thread
// with a private table) keeps the raw address.
static inline const TAny* Sop64UserPtr(TUint32 aAddr)
	{
	DProcess* p = TheCurrentThread->iOwningProcess;
	return (const TAny*)(TLinAddr)((p && (p->iAttributes & DProcess::ESop64)) ? (TUint64)aAddr + KUserWindowBase : (TUint64)aAddr);
	}	// xa_sop64.cpp: the S2 test's svc (it may not return)
// SoP64: HAL structures that hold pointers have another layout for a 32-bit caller. UserSvr::ScreenInfo (HAL display group,
// EDisplayHalScreenInfo) fills a TScreenInfoV01 {TBool, TAny*, TBool, TAny*, TSize}: 24 bytes for a 32-bit app, 40 for the
// LP64 kernel, so the cut copy put the upper half of iWindowHandle where the app reads iScreenAddress (SkyForce Reloaded
// blits to the screen memory it names). The HAL fills an LP64 package (an EBuf header is 8 bytes in both layouts) and
// the 32-bit structure is written to the caller's descriptor (TBuf8/TPckgBuf, or a 32-bit TPtr8). A pointer of the user
// window (4 GB + x) is x for the 32-bit process (the S3 alias), so the addresses are cut to 32 bits.
static TInt Sop64HalScreenInfo32(const TUintPtr* a, TUint32 aSp)
	{
	// the HAL writes its package with user-access checks: an LP64 TPckgBuf<TScreenInfoV01> in the caller's memory, below
	// its 32-bit stack pointer (free stack), read back here
	TPckgBuf<TScreenInfoV01> si;
	const TUint32 tmp32 = (aSp - 256) & ~7u;
	TAny* const tmp = (TAny*)Sop64UserPtr(tmp32);
	const TUint32 hdr[2] = { (3u << 28) | 0u, (TUint32)sizeof(TScreenInfoV01) };	// EBuf, length 0, max = the LP64 size
	kumemput(tmp, hdr, sizeof(hdr));
	const TInt r = Kern::HalFunction((TInt)a[0], (TInt)a[1], tmp, (TAny*)a[3]);
	if (r != KErrNone)
		return r;
	kumemget((TAny*)&si, tmp, sizeof(si));
	TUint32 h[3] = {0, 0, 0};
	kumemget(h, (const TAny*)a[2], 8);
	const TUint type = h[0] >> 28;
	TLinAddr data;
	if (type == 3)			// EBuf: [type|length] [max] data
		data = a[2] + 8;
	else if (type == 2)		// EPtr (32-bit): [type|length] [max] [pointer]
		{
		kumemget(&h[2], (const TAny*)(a[2] + 8), 4);
		data = (TLinAddr)Sop64UserPtr(h[2]);
		}
	else
		return KErrBadDescriptor;
	const TUint32 s32[6] = { (TUint32)si().iWindowHandleValid, (TUint32)(TLinAddr)si().iWindowHandle,
		(TUint32)si().iScreenAddressValid, (TUint32)(TLinAddr)si().iScreenAddress,
		(TUint32)si().iScreenSize.iWidth, (TUint32)si().iScreenSize.iHeight };
	const TInt n = Min((TInt)h[1], (TInt)sizeof(s32));
	kumemput((TAny*)data, s32, n);
	h[0] = (type << 28) | (TUint32)n;
	kumemput((TAny*)a[2], h, 4);
	static TInt shown;
	if (shown < 2)
		{
		++shown;
		Kern::Printf("[sop64] ScreenInfo32 address %08x%08x -> %08x (%dx%d)", (TUint)((TUint64)(TLinAddr)si().iScreenAddress >> 32),
			(TUint)(TLinAddr)si().iScreenAddress, s32[3], s32[4], s32[5]);
		}
	return KErrNone;
	}

// A 32-bit exec call: imm = the A32 svc number (native AArch32: from the instruction at ELR-4; translated code: from w16
// of an AArch64 "svc #KSop64XlateSvc", el0_sync). The guest registers are x0-x14 of the frame either way.
static void Sop64Svc32(SA64UserFrame* aF, TUint32 imm, TUint64 esr)
	{
	if (Sop64TestSvc(imm, esr))
		return;
	if ((imm & 0x800000u) ? (imm & 0x7fffffu) >= (TUint32)EpocFastExecTable[0] : imm >= (TUint32)EpocSlowExecTable[0])
		Kern::Printf("[sop64] invalid exec %06x: pc %lx lr %08x sp %08x x16 %lx (esr %lx)", imm, (unsigned long)aF->iElr,
			(TUint)aF->iX[14], (TUint)aF->iX[13], (unsigned long)aF->iX[16], (unsigned long)esr);
	if (imm & 0x800000u)
		{
		const TUint32 n = imm & 0x7fffffu;
		if (n == 0)
			{
			__asm__ __volatile__("msr daifclr, #2" : : : "memory");
			NKern::WaitForAnyRequest();
			__asm__ __volatile__("msr daifset, #2" : : : "memory");
			return;
			}
		if (n == EFastExecPushTrapFrame || n == EFastExecPopTrapFrame)
			{
			// S7: the trap-frame list (sexec.cpp Push/PopTrapFrame) on the 32-bit TTrap: iState[16], iNext @64,
			// iResult @68, iHandler @72 (the LP64 handlers would write the 64-bit layout). DThread::iFrame holds
			// the 32-bit address zero-extended; the frame is read and written through the 4 GB + x alias.
			DThread& t = *TheCurrentThread;
			__asm__ __volatile__("msr daifclr, #2" : : : "memory");
			if (n == EFastExecPushTrapFrame)
				{
				const TUint32 fr = (TUint32)aF->iX[0];
				const TUint32 next = (TUint32)(TLinAddr)t.iFrame, handler = (TUint32)(TLinAddr)t.iTrapHandler;
				kumemput((TAny*)Sop64UserPtr(fr + 64), &next, sizeof(next));
				kumemput((TAny*)Sop64UserPtr(fr + 72), &handler, sizeof(handler));
				t.iFrame = (TTrap*)(TLinAddr)fr;
				aF->iX[0] = handler;
				}
			else
				{
				// a 32-bit User::Leave pops its TRAP frame here with the call chain still live: with KErrNoMemory in
				// a register, the code return addresses above sp name the leave site ([sop64map]). Bounded: 6.
				{
				static TInt nomemDumps;
				TBool nomem = EFalse;
				for (TInt k = 0; k <= 12; ++k)
					if ((TUint32)aF->iX[k] == 0xfffffffcu) nomem = ETrue;
				// every leave: User::Leave's PopTrapFrame returns to euser.dll + 0x472c8 (the 32-bit euser build), and a
				// 32-bit DLL loads 64 KB aligned -- so lr - 0x472c8 is euser's base wherever the closure put it (it was
				// pinned to 0x7fbc72c8 and fell silent when the load order moved euser). One compact line with the first
				// 6 code addresses above sp, euser's own left out. Bounded: 60 per boot.
				static TInt leaveLines;
				const TUint32 euserBase = (TUint32)aF->iX[14] - 0x472c8u;
				if ((euserBase & 0xffffu) == 0 && euserBase >= 0x7e000000u && euserBase < 0x80000000u && leaveLines < 60)
					{
					++leaveLines;
					const TUint32 sp = (TUint32)aF->iX[13];
					TUint32 c[6] = {0, 0, 0, 0, 0, 0};
					TInt n = 0;
					for (TInt k = 0; k < 96 && n < 6; ++k)
						{
						TUint32 v = 0;
						kumemget(&v, Sop64UserPtr(sp + 4 * k), sizeof(v));
						if ((v >= 0x00400000u && v < 0x01000000u) || (v >= 0x7e000000u && v < 0x80000000u && (v < euserBase || v >= euserBase + 0x66000u)))	// EXE or DLL, not euser
							c[n++] = v;
						}
					// the reason: User::Leave keeps it in a register (the first small negative value in r0-r12)
					TInt reason = 0;
					for (TInt k = 0; k <= 12 && !reason; ++k)
						if ((TInt32)aF->iX[k] < 0 && (TInt32)aF->iX[k] >= -100)
							reason = (TInt32)aF->iX[k];
					Kern::Printf("[leave32] %O %d at %08x %08x %08x %08x %08x %08x", &t, reason, c[0], c[1], c[2], c[3], c[4], c[5]);
					}
				if (nomem && nomemDumps < 6)
					{
					++nomemDumps;
					const TUint32 sp = (TUint32)aF->iX[13];
					Kern::Printf("[leave32] %O -4 pop lr %08x sp %08x", &t, (TUint)aF->iX[14], sp);
					for (TInt k = 0; k < 96; ++k)
						{
						TUint32 v = 0;
						kumemget(&v, Sop64UserPtr(sp + 4 * k), sizeof(v));
						if ((v >= 0x00400000u && v < 0x01000000u) || (v >= 0x7e000000u && v < 0x80000000u))
							Kern::Printf("[leave32]   sp+%03x %08x", 4 * k, v);
						}
					}
				}
				const TUint32 fr = (TUint32)(TLinAddr)t.iFrame;
				if (fr)
					{
					TUint32 next = 0;
					kumemget(&next, Sop64UserPtr(fr + 64), sizeof(next));
					t.iFrame = (TTrap*)(TLinAddr)next;
					}
				aF->iX[0] = fr;
				}
			__asm__ __volatile__("msr daifset, #2" : : : "memory");
			return;
			}
		if (n == 17 /* EFastExecRomHeaderAddress */)
			{
			aF->iX[0] = Sop64RomHeader32();
			return;
			}
		TA64Exec f = (n < (TUint32)EpocFastExecTable[0]) ? (TA64Exec)EpocFastExecTable[n] : (TA64Exec)&InvalidFastExec;
		Sop64ExecRecord(0x800000u | n, (TUint32)aF->iX[0], (TUint32)aF->iX[1], (TUint32)aF->iElr, (TUint32)aF->iX[14]);	// (bit 23 = a fast exec)
		aF->iX[0] = (TUint32)(*f)((TUint32)aF->iX[0], (TUint32)aF->iX[1], (TUint32)aF->iX[2], (TUint32)aF->iX[3], 0, 0, 0, 0);
		return;
		}
	// S5: a slow exec. Arguments r0-r3 zero-extended; those execs.txt types as pointers/references (KSop64SlowPtrArgs,
	// generated by sop64_execs.py) move to the 4 GB + x alias. EF_A* blocks are 32-bit words, widened (their
	// pointer members = rung S6). The result is cut to 32 bits.
	const TUint32 i = imm & 0x7fffffu;
	// the locale properties that carry pointers into the (64-bit) locale DLL -- SLocaleLanguage's tables (0x10208903),
	// SLocaleTimeDateFormat's DLL pointer (..907), the two LCharSet pointers (..908 / ..909): a 32-bit process gets
	// KErrNotFound and euser32 its built-in defaults (as GetGlobalUserData's char set, kernel-lp64 6794862). A 32-bit
	// copy of the locale tables is the localised fix.
	if (i == 199 /* EExecPropertyFindGetB */ && (TUint32)aF->iX[0] == 0x101f75b6u /* KUidSystemCategoryValue */)
		{
		const TUint32 key = (TUint32)aF->iX[1];
		if (key == 0x10208903u || key == 0x10208907u || key == 0x10208908u || key == 0x10208909u)
			{
			aF->iX[0] = (TUint32)KErrNotFound;
			return;
			}
		}
	TUint32 flags = 0;
	TA64Exec f = (TA64Exec)EpocSlowExecTable[1];
	if (i < (TUint32)EpocSlowExecTable[0])
		{
		flags = (TUint32)EpocSlowExecTable[3 + 2*i];
		f = (TA64Exec)EpocSlowExecTable[4 + 2*i];
		}
	TUintPtr a[8] = { (TUint32)aF->iX[0], (TUint32)aF->iX[1], (TUint32)aF->iX[2], (TUint32)aF->iX[3], 0, 0, 0, 0 };
	const TUint8 ptrs = (i < (TUint32)KSop64SlowExecCount) ? KSop64SlowPtrArgs[i] : 0;
	for (TInt k = 0; k < 4; ++k)
		if ((ptrs & (1 << k)) && a[k])
			a[k] += KUserWindowBase;
	TUintPtr extraArgs[8];
	__asm__ __volatile__("msr daifclr, #2" : : : "memory");
	if (flags & KExecFlagExtraArgMask)
		{
		const TInt extra = (TInt)((flags >> 26) & 7) + 1;
		// the ARM convention (nkern/arm/vectors.cia slow_swi "addne r2, sp, #4"): the block is the caller's r4 onwards
		// (uc_exec.cia BTrace::OutX loads r4-r6, the TIpcArgs execs ldm their struct into r4-r8), not memory at r2
		TUint32 w[8];
		memclr(w, sizeof(w));
		for (TInt k = 0; k < extra && 4 + k <= 12; ++k) w[k] = (TUint32)aF->iX[4 + k];
		for (TInt k = 0; k < extra; ++k) extraArgs[k] = w[k];
		// S6: the 32-bit pointers inside the block. TIpcArgs (SessionSend*): iArgs[0..3] + iFlags, 3 type bits per
		// argument, bit 2 (TIpcArgs::EFlagDes) = a descriptor pointer. SIpcCopyInfo (MessageIpcCopy): iLocalPtr.
		if (i == KSop64ExecSessionSend || i == KSop64ExecSessionSendSync)
			{
			// which server a 32-bit thread calls, with which function: the last 32 are kept (Sop64IpcRingDump prints
			// them when a 32-bit thread dies) -- the newest one of a silent 32-bit app is the request it waits on
			{
			TBuf<32> srv;
			NKern::LockSystem();
			DSession* s = (DSession*)Kern::ObjectFromHandle(TheCurrentThread, (TInt)a[0], ESession);
			if (s && s->iServer)
				s->iServer->Name(srv);
			NKern::UnlockSystem();
			Sop64IpcRecord(srv, (TInt)a[1], i == KSop64ExecSessionSendSync);
			// the benchmark proxy (native vs translate): a 32-bit app's sends to the window server per second, one line
			// per 10 s while there are any (a frame = one command-buffer flush)
			if (srv.Length() && srv[0] == '!' && srv.Find(_L("Window")) >= 0)
				{
				static TUint32 sends, windowStart;
				const TUint32 now = NKern::TickCount(), period = 10000000 / NKern::TickPeriod();
				if (!windowStart)
					windowStart = now;
				++sends;
				if (now - windowStart >= period)
					{
					Kern::Printf("[sop64rate] %O: %d wserv sends in 10 s (%d.%d/s)", TheCurrentThread, sends, sends / 10, sends % 10);
					sends = 0;
					windowStart = now;
					}
				}
			}
			for (TInt k = 0; k < 4; ++k)
				if (((w[4] >> (3 * k)) & 4) && w[k])
					extraArgs[k] += KUserWindowBase;
			}
		else if (i == KSop64ExecMessageIpcCopy && w[0])
			extraArgs[0] += KUserWindowBase;
		a[2] = (TUintPtr)extraArgs;
		}
	// a 32-bit thread panicking (itself or another: ThreadKill with EExitPanic) -- the panic's lr names only euser's
	// Panic helper; the return addresses on the 32-bit stack (words in 32-bit code: 0x00400000 EXE, 0x7e000000+ DLLs)
	// name the caller chain ([sop64map] resolves them). Bounded: 4 panics per boot, 128 stack words.
	// a 32-bit leave (User::Leave -> Exec::LeaveStart): the registers (the reason is in a callee-saved one) and the
	// code return addresses on the stack, [sop64map] names them. Bounded: 6 per boot, 64 stack words.
	// EABI leaves are C++ throws (__LEAVE_EQUALS_THROW__: no LeaveStart); the catch (XLeaveException::GetReason)
	// calls LeaveEnd -- the reason is the exception's iR (r0 = the exception object), and the thrower's frames lie
	// unwound below sp: their code addresses name the leave site. Bounded: 12 per boot, -4 only after the first 3.
	if (i == KSop64ExecLeaveEnd)
		{
		static TInt ends;
		TInt reason = 0;
		kumemget(&reason, Sop64UserPtr((TUint32)aF->iX[0] + 4), sizeof(reason));	// XLeaveException::iR (after the vptr)
		if (ends < 12 && (reason == KErrNoMemory || ends < 3))
			{
			++ends;
			const TUint32 sp = (TUint32)aF->iX[13];
			Kern::Printf("[leave32] %O caught %d (exc %08x) lr %08x sp %08x", TheCurrentThread, reason,
				(TUint)aF->iX[0], (TUint)aF->iX[14], sp);
			for (TInt k = -256; reason == KErrNoMemory && k < 0; ++k)
				{
				TUint32 v = 0;
				kumemget(&v, Sop64UserPtr(sp + 4 * k), sizeof(v));
				if ((v >= 0x00400000u && v < 0x01000000u) || (v >= 0x7e000000u && v < 0x80000000u))
					Kern::Printf("[leave32]   sp-%03x %08x", -4 * k, v);
				}
			}
		}
	if (i == KSop64ExecLeaveStart)
		{
		static TInt leaves;
		TBool nomem = EFalse;
		for (TInt k = 0; k <= 8; ++k)
			if ((TUint32)aF->iX[k] == 0xfffffffcu) nomem = ETrue;	// KErrNoMemory in a register
		if (leaves < 40 && (nomem || leaves < 4))
			{
			++leaves;
			const TUint32 sp = (TUint32)aF->iX[13];
			Kern::Printf("[leave32] %O r0 %08x r4 %08x r5 %08x r6 %08x r7 %08x lr %08x sp %08x", TheCurrentThread,
				(TUint)aF->iX[0], (TUint)aF->iX[4], (TUint)aF->iX[5], (TUint)aF->iX[6], (TUint)aF->iX[7],
				(TUint)aF->iX[14], sp);
			for (TInt k = 0; nomem && k < 64; ++k)
				{
				TUint32 v = 0;
				kumemget(&v, Sop64UserPtr(sp + 4 * k), sizeof(v));
				if ((v >= 0x00400000u && v < 0x01000000u) || (v >= 0x7e000000u && v < 0x80000000u))
					Kern::Printf("[leave32]   sp+%03x %08x", 4 * k, v);
				}
			}
		}
	if (i == KSop64ExecThreadKill && (TInt)a[1] == EExitPanic)
		{
		static TInt dumps;
		if (dumps < 4)
			{
			++dumps;
			const TUint32 sp = (TUint32)aF->iX[13];
			Kern::Printf("[sop64] panic stack sp %08x lr %08x", sp, (TUint)aF->iX[14]);
			for (TInt k = 0; k < 128; ++k)
				{
				TUint32 v = 0;
				kumemget(&v, Sop64UserPtr(sp + 4 * k), sizeof(v));
				if ((v >= 0x00400000u && v < 0x01000000u) || (v >= 0x7e000000u && v < 0x80000000u))
					Kern::Printf("[sop64]   sp+%03x %08x", 4 * k, v);
				}
			}
		}
	if (i == KSop64ExecHalFunction && ((TInt)a[0] & 0xffff) == EHalGroupDisplay && (TInt)a[1] == EDisplayHalScreenInfo && a[2])
		{
		aF->iX[0] = (TUint32)Sop64HalScreenInfo32(a, (TUint32)aF->iX[13]);
		__asm__ __volatile__("msr daifset, #2" : : : "memory");
		return;
		}
	if (flags & KExecFlagClaim)
		NKern::LockSystem();
	Sop64ExecRecord(i, (TUint32)aF->iX[0], (TUint32)aF->iX[1], (TUint32)aF->iElr, (TUint32)aF->iX[14]);
	if (flags & KExecFlagPreprocess)
		Arm64Preprocess(a, flags);
	TUintPtr r = (*f)(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
	if (flags & KExecFlagRelease)
		NKern::UnlockSystem();
	__asm__ __volatile__("msr daifset, #2" : : : "memory");
	static TInt shown;
	if (shown < 16) { ++shown; Kern::Printf("[sop64] slow exec %d (%08x %08x) -> %08x", i, (TUint)a[0], (TUint)a[1], (TUint)r); }
	aF->iX[0] = (TUint32)r;
	return;
	}

extern "C" void el0_sync32(SA64UserFrame* aF)
	{
	TUint64 esr; __asm__ __volatile__("mrs %0, esr_el1" : "=r"(esr));
	const TUint ec = (TUint)(esr >> 26) & 0x3f;
	if (ec == 0x07)		// FP/SIMD access trapped (lazy FP context), as from AArch64
		{
		fpu_trap();
		return;
		}
	if (ec == 0x11)		// SVC from AArch32 (A32; a Thumb svc carries 8 bits at ELR-2: S5)
		{
		TUint32 insn = 0;
		kumemget(&insn, Sop64UserPtr((TUint32)aF->iElr - 4), sizeof(insn));
		Sop64Svc32(aF, insn & 0xffffffu, esr);
		return;
		}
	if (UserPageFault(aF, esr))
		return;
	if (Sop64TestSvc(0xffffffffu, esr))	// the S2 test ends on anything else (reports it)
		return;
	{
	// S4/S5: what a real 32-bit thread asked for before the fault path takes it (bounded: the first 16 per boot)
	static TInt reported;
	if (reported < 16)
		{
		++reported;
		TUint32 insn = 0;
		if (ec == 0x11) kumemget(&insn, Sop64UserPtr((TUint32)aF->iElr - 4), sizeof(insn));
		else if (ec == 0x00) kumemget(&insn, Sop64UserPtr((TUint32)aF->iElr), sizeof(insn));	// mapped (else an abort)
		Kern::Printf("[sop64] AArch32 EC %02x insn %08x pc %08x r0 %08x r1 %08x lr %08x", ec, insn, (TUint)aF->iElr,
			(TUint)aF->iX[0], (TUint)aF->iX[1], (TUint)aF->iX[14]);
		Kern::Printf("[sop64]   r2 %08x r3 %08x r4 %08x r5 %08x r6 %08x r7 %08x r8 %08x", (TUint)aF->iX[2], (TUint)aF->iX[3],
			(TUint)aF->iX[4], (TUint)aF->iX[5], (TUint)aF->iX[6], (TUint)aF->iX[7], (TUint)aF->iX[8]);
		Kern::Printf("[sop64]   r9 %08x r10 %08x r11 %08x r12 %08x sp %08x cpsr %08x", (TUint)aF->iX[9], (TUint)aF->iX[10],
			(TUint)aF->iX[11], (TUint)aF->iX[12], (TUint)aF->iX[13], (TUint)aF->iSpsr);
		// which 32-bit image holds pc / lr (RAM code has no load map in the log): code segment + offset from its run address
		const TUint32 where[2] = { (TUint32)aF->iElr, (TUint32)aF->iX[14] };
		Kern::AccessCode();
		for (TInt i = 0; i < 2; i++)
			{
			DCodeSeg* s = Kern::CodeSegFromAddress((TLinAddr)where[i], TheCurrentThread->iOwningProcess);
			TLinAddr a = (TLinAddr)where[i];
			if (!s)
				{
				a = (TLinAddr)Sop64UserPtr(where[i]);
				s = Kern::CodeSegFromAddress(a, TheCurrentThread->iOwningProcess);
				}
			if (s)
				Kern::Printf("[sop64]   %s %08x = %S + 0x%x", i ? "lr" : "pc", where[i], &s->iRootName, (TUint)(a - s->iRunAddress));
			else
				Kern::Printf("[sop64]   %s %08x = no code segment", i ? "lr" : "pc", where[i]);
			}
		Kern::EndAccessCode();
		}
	}
	UserFault(aF, esr);
	}

/******************************************************************************
 * First entry to user mode (kernel/x86/ckernel.cia EpocThreadFunction, epoc_user_thread)
 ******************************************************************************/
extern "C" void Arm64_InstallDeathLog();	// xa_variant.cpp: the [death] serial log (a DKernelEventHandler)
void Arm64_EnterUser(DThread* aT, SThreadCreateInfo& aInfo)
	{
#ifndef ARM64_HEADLESS		// (the serial line is the monitor's; an abnormal end is reported by DThread::Exit)
	Arm64_InstallDeathLog();
#endif
	aT->iUserThreadState = DThread::EUserThreadRunning;
	// fill the user stack with 0x29 (stack-usage measurement), then copy the creation info to its top
	TUint8* top = (TUint8*)(aT->iUserStackRunAddress + aT->iUserStackSize);
	memset((TAny*)aT->iUserStackRunAddress, 0x29, aT->iUserStackSize & ~0xF);
	TUint64 tls = 0;
#ifdef __USERSIDE_THREAD_DATA__
	// kernel/arm/ckernel.cia: TLocalThreadData at the very top of the user stack, zeroed, with the thread id; TPIDR_EL0
	// (the ARM build's TPIDRURW) points at it, so euser's LocalThreadData() is one mrs. TLocalThreadData::Close
	// (sthread.cpp) finds it at the same place by KThreadFlagLocalThreadDataValid.
	top -= KLocalThreadDataSize;
	memset(top, 0, KLocalThreadDataSize);
	((TLocalThreadData*)top)->iThreadId = aT->iId;
	aT->iFlags |= KThreadFlagLocalThreadDataValid;
	tls = (TUint64)top;
	// 16 zero bytes below it: euser keeps the head of the thread's chain of trap frames there
	const TInt KTrapFrames = 16;
	memset(top - KTrapFrames, 0, KTrapFrames);
#else
	const TInt KTrapFrames = 0;
#endif
	TUint8* usp = (TUint8*)((TLinAddr)(top - KTrapFrames - aInfo.iTotalSize) & ~(TLinAddr)0xF);
	memcpy(usp, &aInfo, aInfo.iTotalSize);
	DProcess* p = aT->iOwningProcess;
	const TBool first = !!(aT->iFlags & KThreadFlagOriginal);
	TLinAddr pc = first ? p->iCodeSeg->iEntryPtVeneer : p->iReentryPoint;
#ifndef ARM64_HEADLESS		// (the serial line is the monitor's; an abnormal end is reported by DThread::Exit)
	Kern::Printf("[el0] enter %s pc %lx usp %lx", first ? "first" : "other", (unsigned long)pc, (unsigned long)usp);
#endif
	TLinAddr ksp = ((TLinAddr)aT->iSupervisorStack + aT->iSupervisorStackSize) & ~(TLinAddr)0xF;
	// x0 = entry reason (0 = first thread, 1 = another), x1 -> the creation info; the rest zero (no kernel values
	// leak to EL0); SPSR = EL0t with interrupts enabled
	register TUint64 rKsp asm("x19") = ksp;
	register TUint64 rUsp asm("x20") = (TUint64)usp;
	register TUint64 rPc asm("x21") = pc;
	// SoP64 (sop64.md S4): a 32-bit process's thread enters AArch32 usr mode at the low-4 GB view of its entry point and
	// stack (VA 4 GB + x -> x, board_switch_as); Thumb when the entry address has bit 0 set. Its creation info is still
	// the LP64 layout here: the 32-bit SThreadCreateInfo is rung S6.
	TUint64 spsr = 0, lr = 0, sop64 = 0;
	if (p->iAttributes & DProcess::ESop64)
		{
		// S6: the ILP32 forms of what a thread finds at its stack top. TLocalThreadData {iHeap, iScheduler, iTrapHandler,
		// iThreadId, ...}: the thread id at +12, TPIDRURW (= TPIDR_EL0 bits 31:0) -> it. The kernel's LP64 view of it
		// (TLocalThreadData::Close at exit) must not run: no KThreadFlagLocalThreadDataValid. The creation info
		// (SStdEpocThreadCreateInfo, 64 bytes ILP32) is rebuilt field by field below the TLocalThreadData.
#ifdef __USERSIDE_THREAD_DATA__
		memset(top, 0, KLocalThreadDataSize);
		*(TUint32*)(top + 12) = aT->iId;
		aT->iFlags &= ~KThreadFlagLocalThreadDataValid;
		tls = (TUint32)(TLinAddr)top;
#else
		tls = 0;
#endif
		const SStdEpocThreadCreateInfo& s = (const SStdEpocThreadCreateInfo&)aInfo;
		const TBool std = aInfo.iTotalSize >= (TInt)sizeof(SStdEpocThreadCreateInfo);
		TUint32 w[16];
		memclr(w, sizeof(w));
		w[0] = (TUint32)(TLinAddr)aInfo.iHandle;		w[1] = aInfo.iType;
		w[2] = (TUint32)(TLinAddr)aInfo.iFunction;		w[3] = (TUint32)(TLinAddr)aInfo.iPtr;
		w[4] = (TUint32)(TLinAddr)aInfo.iSupervisorStack;	w[5] = aInfo.iSupervisorStackSize;
		w[6] = (TUint32)(TLinAddr)aInfo.iUserStack;		w[7] = aInfo.iUserStackSize;
		w[8] = aInfo.iInitialThreadPriority;
		w[9] = *(const TUint32*)&aInfo.iName;			w[10] = (TUint32)(TLinAddr)aInfo.iName.Ptr();	// TPtrC {hdr, ptr32}
		w[11] = std ? 64 : 48;							// iTotalSize
		if (std)
			{
			w[12] = (TUint32)(TLinAddr)s.iAllocator;	w[13] = s.iHeapInitialSize;
			w[14] = s.iHeapMaxSize;						w[15] = s.iFlags;
			}
		usp = (TUint8*)((TLinAddr)(top - w[11]) & ~(TLinAddr)0xF);
		memcpy(usp, w, w[11]);
		rUsp = (TUint64)usp;
		spsr = 0x10 | ((pc & 1) ? 0x20 : 0);
		pc = (TUint32)pc & ~1u;
		usp = (TUint8*)(TLinAddr)(TUint32)(TLinAddr)usp;
		sop64 = 1;
		TUint64 hpc = 0, hlr = 0;
		if (Sop64XlateThreadEntry && Sop64XlateThreadEntry(aT, (TUint32)pc | ((spsr & 0x20) ? 1u : 0u), (TUint32)(TLinAddr)usp, &hpc, &hlr) == KErrNone)
			{
			// translated: AArch64 EL0 (SPSR 0) in the translation of the entry point; the guest sp stays in x13
			Kern::Printf("[sop64] enter translated pc %08x -> %lx sp %08x", (TUint)pc, (unsigned long)hpc, (TUint)(TLinAddr)usp);
			spsr = 0;
			pc = hpc;
			rPc = hpc;		// (rPc took pc above, before this block)
			lr = hlr;
			}
		else
			Kern::Printf("[sop64] enter AArch32 pc %08x sp %08x%s", (TUint)pc, (TUint)(TLinAddr)usp, (spsr & 0x20) ? " (Thumb)" : "");
		}
	register TUint64 rWhy asm("x22") = first ? 0 : 1;
	register TUint64 rTls asm("x23") = tls;
	register TUint64 rSpsr asm("x24") = spsr;
	register TUint64 rLr asm("x25") = lr;		// SoP64 translated: the section's trampoline
	register TUint64 rSop asm("x26") = sop64;	// a 32-bit process: its sp goes to x13 (r13_usr / the translated guest sp)
	__asm__ __volatile__(
		"msr daifset, #2\n\t"
		"mov sp, x19\n\t"
		"msr sp_el0, x20\n\t"
		"msr elr_el1, x21\n\t"
		"msr spsr_el1, x24\n\t"
		"msr tpidr_el0, x23\n\t"
		"mov x0, x22\n\t"
		"mov x1, x20\n\t"
		// a 32-bit process: the ARM entry reason is R4 (uc_exe.cia _E32Startup: 0 = process init -> E32Main, 1 = thread
		// init -> the thread function); R4 = 0 for every thread ran E32Main again on each new 32-bit thread
		"mov x2, xzr\n\t mov x3, xzr\n\t cmp x26, #0\n\t csel x4, xzr, x22, eq\n\t mov x5, xzr\n\t mov x6, xzr\n\t mov x7, xzr\n\t"
		"mov x8, xzr\n\t mov x9, xzr\n\t mov x10, xzr\n\t mov x11, xzr\n\t mov x12, xzr\n\t"
		// a 32-bit process: r13_usr (native) or the translated guest sp is X13, not SP_EL0 -- the stack pointer goes there
		"cmp x26, #0\n\t csel x13, xzr, x20, eq\n\t"
		"mov x30, x25\n\t"
		"mov x14, xzr\n\t mov x15, xzr\n\t mov x16, xzr\n\t mov x17, xzr\n\t mov x18, xzr\n\t mov x19, xzr\n\t"
		"mov x20, xzr\n\t mov x21, xzr\n\t mov x22, xzr\n\t mov x23, xzr\n\t mov x24, xzr\n\t mov x25, xzr\n\t"
		"mov x26, xzr\n\t mov x27, xzr\n\t mov x28, xzr\n\t mov x29, xzr\n\t"
		"eret"
		: : "r"(rKsp), "r"(rUsp), "r"(rPc), "r"(rWhy), "r"(rTls), "r"(rSpsr), "r"(rLr), "r"(rSop) : "memory");
	__builtin_unreachable();
	}

/******************************************************************************
 * Address-space switch (TTBR0 + ASID). T0SZ = 25 (39-bit, bootstrap): the TTBR0 walk starts at level 1 with 512
 * entries of 1 GB. The user window is [4 GB, 8 GB) (the LP64 layout: the low 4 GB stays unmapped), so a process's
 * level-1 table has entries 4-7 pointing at the 4 pages of its 16 KB page directory (2048 PDEs of 2 MB) and every
 * other entry invalid. One 4 KB table per ASID, in the kernel image (1 MB for 256 ASIDs).
 * the incoming thread's live IPC alias is rewritten first (xsched.cia "check for memory being aliased").
 ******************************************************************************/
static __attribute__((aligned(4096))) TUint64 AsidL1[KNumOsAsids][512];
const TInt KSop64ProcessAttr = DProcess::ESop64;	// a 32-bit (SoP64) process (kern_priv.h, set by DMemModelProcess::DoCreate)
const TUint64 KImageVaOffset = 0xFFFFFF8000000000ul;	// the kernel image runs at K + PA (bootstrap linear map)

// The large region of a program (KUserLargeBase, mmboot.h) is entries 8 to 511 of the same table. They belong to the ASID, not to the switch.
TInt BoardNewLargeRoot(TInt)
	{ return KErrNone; }
void BoardDeleteLargeRoot(TInt)
	{}
void BoardSetLargeDirectory(TInt aOsAsid, TUint aIndex, TPhysAddr aPd)
	{
	AsidL1[aOsAsid][(KUserLargeBase >> 30) + aIndex] = aPd ? (TUint64)aPd | 0x3 : 0;
	__asm__ __volatile__("dsb ishst; isb" ::: "memory");
	}

extern "C" void Arm64_AliasRestore(DMemModelThread* aT);	// xa_mmu.cpp
extern "C" void board_switch_as(NThreadBase* aNext)
	{
	if (aNext->iAddressSpace)	// an EPOC (DThread) thread: pure nkern threads have no address space
		Arm64_AliasRestore((DMemModelThread*)_LOFF(aNext, DThread, iNThread));	// a live IPC alias
	TAny* as = aNext->iAddressSpace;
	TSubScheduler& ss = SubScheduler();
	if (!as)
		return;
	const TInt asid = ((DMemModelProcess*)as)->iOsAsid;
	// the same DProcess pointer is not proof of the same address space: a dead process's object (and ASID) can be
	// reused by the next one, which has its own page directory -- refill unless the ASID's table already maps it
	if (as == ss.iAddressSpace && ((AsidL1[asid][KUserWindowBase >> 30] & ~(TUint64)0xfff) == ((DMemModelProcess*)as)->iPageDir))
		return;
	// The PD's physical pages, as PageDirectoryAllocator::Alloc lays them out (no linear->physical lookup, as the
	// x86 DoProcessSwitch loads iPageDir into CR3): the local part (mpdalloc.cpp KLocalPdPages, the [4 GB, 6 GB) half) is the
	// process's own contiguous iPageDir; the global part (6-8 GB: the ROM, global chunks) is the KERNEL process's
	// PD pages, shared by every process (MemoryAddContiguous of iKernelPageDirectory+KLocalPdSize). Slice 4's
	// "wrong pages" from Mmu::UncheckedLinearToPhysical: the first switches run before Mmu::Init2Common has
	// SetFixed() the boot page tables' SPageInfos, so PageTableFromPde read an uninitialised iIndex (0) and
	// returned page-table slot 0's mapping. Before PageDirectoryAllocator::Init2 sets the kernel process's
	// iPageDir, stay on the bootstrap's ASID 0 table (the same directory) and fill at the next switch.
	const TPhysAddr pdPhys = ((DMemModelProcess*)as)->iPageDir;
	const TPhysAddr kpdPhys = K::TheKernelProcess ? ((DMemModelProcess*)K::TheKernelProcess)->iPageDir : 0;
	if (!pdPhys || !kpdPhys)
		return;
	TUint64* l1 = AsidL1[asid];
	for (TInt i = 0; i < (TInt)(KPageDirectorySize >> KPageShift); ++i)
		l1[(KUserWindowBase >> 30) + i] = ((i < (TInt)(1u << (KPageDirectoryShift - 1 - KPageShift)) ? pdPhys : kpdPhys) + ((TUint64)i << KPageShift)) | 0x3;
	// SoP64 rung S3 (sop64.md): a 32-bit process (KSop64ProcessAttr) sees the same page directory again at [0, 4 GB),
	// so its 32-bit VA x and the kernel's view 4 GB + x are one memory (global part included). Cleared otherwise: an
	// ASID's table is reused by the next process that gets the ASID.
	const TBool sop64 = !!(((DMemModelProcess*)as)->iAttributes & KSop64ProcessAttr);
	for (TInt i = 0; i < (TInt)(KPageDirectorySize >> KPageShift); ++i)
		l1[i] = sop64 ? l1[(KUserWindowBase >> 30) + i] : 0;
	const TUint64 ttbr = ((TUint64)l1 - KImageVaOffset) | ((TUint64)asid << 48);
	// the bootstrap's identity blocks are global TLB entries: flush, or truncated pointers keep "working"
	__asm__ __volatile__("dsb ishst; msr ttbr0_el1, %0; isb; tlbi vmalle1; dsb ish; isb" : : "r"(ttbr) : "memory");
	ss.iAddressSpace = as;
	}

// ---- the local-media stack needs them
// Kern::HalFunction: the kernel-side HAL call (kernel/win32/cexec.cpp's shape; the ARM/x86 ports do the same in
// assembler): straight into the exec handler.
EXPORT_C TInt Kern::HalFunction(TInt aGroup, TInt aFunction, TAny* a1, TAny* a2)
	{
	return ExecHandler::HalFunction(aGroup, aFunction, a1, a2);
	}
EXPORT_C TInt Kern::HalFunction(TInt aGroup, TInt aFunction, TAny* a1, TAny* a2, TInt aDeviceNumber)
	{
	return ExecHandler::HalFunction(aGroup | (aDeviceNumber << 16), aFunction, a1, a2);
	}
// DMA cache maintenance (kernel/arm/cache.cpp's API): xa_mmu.cpp, by cache line.
