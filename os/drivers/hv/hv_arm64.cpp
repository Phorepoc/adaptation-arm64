// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0
// hv_arm64.cpp -- phehv_arm64.pdd, "PheHv.Arm64": the arm64 back end of the virtual machine driver (kernel-lp64
// os/drivers/hv/phehv_arch.h): everything of a virtual machine that is Arm and can run at EL1. The world switch itself is
// the resident EL2 part (os/kernel/arm64/hyp/el2.S), which only the bootstrap can install. Target: ARMv8.0 (no VHE), GICv2
// with the virtualization extensions. A driver file, loaded on demand: the kernel does not know it.
//
// One Run = a loop in the caller's thread: put the pending interrupts into the list registers, switch to the guest with
// interrupts masked, come back (a physical interrupt always ends the run; it is taken here as soon as interrupts are
// open again, and the scheduler preempts here), then answer the exit in the kernel or hand it to the monitor.
// Answered here: the interrupt controller (vgic2.h), PSCI, WFI, trapped system registers. The virtual timer is the
// hardware's: the guest owns CNTV; while its interrupt is with the guest the physical PPI is masked.
// Provenance: basis: Arm ARM (DDI 0487: HCR_EL2, ESR_EL2 encodings, the generic timer); GICv2 (IHI 0048B) ch. 5;
//   PSCI (DEN0022). derived: new code (Phorepoc); the shape of the exits after FreeBSD's vmm (BSD-2-Clause, read, not
//   copied). not-read: KVM (GPL).
#include "phehv_arch.h"
#include "hyp_ctx.h"
#include "stage2.h"
#include "vgic2.h"
#include <platform.h>

extern "C" {			// what the kernel exports for this driver (os/kernel/arm64/ekern_additions.txt)
void send_resched_ipi(TInt aCpu);
TBool Arm64GicVirt(TLinAddr& aGich, TPhysAddr& aGicv);	// FALSE = this board's interrupt controller has no such registers
void Arm64PpiEnable(TInt aIntId, TBool aOn);			// on this CPU
}

const TInt KPpiMaintenance = 25, KPpiHypTimer = 26, KPpiVirtTimer = 27;
const TUint KHostCtx = 0x800;		// the kernel's context in the vCPU's page, after the guest's
const TUint32 KGuestGicd = (TUint32)KHvArm64Gicd, KGuestGicc = (TUint32)KHvArm64Gicc;

#define RD(reg) ({ TUint64 v_; __asm__ __volatile__("mrs %0, " reg : "=r"(v_)); v_; })
static inline TUint64 Now() { __asm__ __volatile__("isb"); return RD("cntpct_el0"); }

static volatile TUint32* Gich;
static TPhysAddr GicvPa;
static TInt NumLr;
static TUint32 PpiOn;				// a bit per CPU: the PPIs that end a run are enabled
static TUint32 VmidsUsed;			// 1..31 (0 = the kernel)
static class DArmVcpu* LastVcpu[KMaxCpus];		// the vCPU each CPU ran last (its address only)

class DArmMachine;
class DArmVcpu : public DHvVcpu
	{
public:
	DArmVcpu(DArmMachine* aVm, TInt aIndex);
	~DArmVcpu();
	TInt Construct();
	TInt Run(THvExit& aExit);
	void Kick() { __atomic_store_n(&iKick, 1, __ATOMIC_SEQ_CST); Poke(); }
	TInt SetReg(TUint aReg, TUint64 aValue);
	TInt GetReg(TUint aReg, TUint64& aValue);
	void Stats(THvStats& aStats) { aStats = iStats; }
	void Poke();					// something changed for this vCPU: make it look
	void PowerOn(TUint64 aEntry, TUint64 aArg);
	void ResetRegs();
private:
	TUint64* Reg(TUint aReg);
	TInt Enter();					// one world switch -> HYP_EXIT_x
	TBool TimerDue();
	void Idle();
	TBool Sync(THvExit& aExit);		// a synchronous exit; TRUE = for the monitor
	TBool DataAbort(THvExit& aExit);
	TBool Call(THvExit& aExit);		// PSCI
	void PutLoad(TUint64 aValue);
	TBool Fail(THvExit& aExit, TUint64 aAddr);
public:
	DArmMachine* iVm;
	TInt iIndex;
	SHypCtx* iG;					// the guest's context; the kernel's follows it in the same page
	TPhysAddr iGPa;
	volatile TUint32 iOn;			// powered (PSCI)
private:
	TAny* iMem;
	DSemaphore* iSem;
	volatile TUint32 iKick;
	volatile TUint32 iWaiting;
	volatile TInt iRunningCpu;
	TUint32 iVmcr, iApr;
	TUint32 iLoadIss;				// a device read the monitor is answering (its ISS), 0 = none
	TUint32 iCallPending;			// a hypercall the monitor is answering
	THvStats iStats;
	};

class DArmMachine : public DHvMachine
	{
public:
	DArmMachine() : iLock(TSpinLock::EOrderGenericIrqLow0) {}
	~DArmMachine();
	TInt Construct(TUint64 aRamBytes);
	TInt MapMemory(TUint64 aGpa, const TPhysAddr* aPages, TInt aNumPages, TUint aFlags);
	void SyncMemory(TLinAddr aLin, TUint aSize);
	TInt NewVcpu(TInt aIndex, DHvVcpu*& aVcpu);
	TInt SetIrq(TUint aLine, TBool aLevel);
	void Notify(TUint32 aCpus, DArmVcpu* aSelf);
	static THvU64* AllocTable(void* aCtx, THvU64& aPa);
	static THvU64* TableVa(void* aCtx, THvU64 aPa);
public:
	TSpinLock iLock;				// iVgic
	TVgic2 iVgic;
	THvStage2 iS2;
	TUint64 iVttbr;
	TUint64 iCntvoff;
	DArmVcpu* iVcpus[KHvMaxVcpus];
	TInt iVmid;
private:
	TAny* iPool;
	TLinAddr iPoolLin;
	TPhysAddr* iPoolPa;
	TInt iPoolPages, iPoolUsed;
	};

// ---- the machine

static TInt HvReady()
	{
	if (Gich) return KErrNone;
	const TInt n = NKern::NumberOfCpus();
	TInt present = 0;
	const TUint32 old = NKern::ThreadSetCpuAffinity(NKern::CurrentThread(), 0);
	for (TInt i = 0; i < n; ++i)		// every CPU must have been entered at EL2: a vCPU's thread runs on any
		{
		NKern::ThreadSetCpuAffinity(NKern::CurrentThread(), i);
		if (HypPresent() && HypCall(HYP_VERSION) == HYP_VERSION_VALUE) ++present;
		}
	NKern::ThreadSetCpuAffinity(NKern::CurrentThread(), old);
	if (present != n) return present ? KErrNotReady : KErrNotSupported;
	TLinAddr gich; TPhysAddr gicv;
	if (!Arm64GicVirt(gich, gicv)) return KErrNotSupported;
	GicvPa = gicv;
	volatile TUint32* g = (volatile TUint32*)gich;
	NumLr = Min((TInt)(g[1] & 0x3F) + 1, KVgicMaxLr);		// GICH_VTR
	Gich = g;
	return KErrNone;
	}

class DArmArch : public DHvArch
	{
public:
	void Caps(THvCaps& aCaps);
	DHvMachine* NewMachine(TUint64 aRamBytes, TInt& aError);
	};

void DArmArch::Caps(THvCaps& aCaps)
	{
	memclr(&aCaps, sizeof(aCaps));
	aCaps.iVersion = KHvVersion;
	aCaps.iArch = EHvArchArm64;
	aCaps.iMaxVcpus = KHvMaxVcpus;
	aCaps.iPhysBits = 39;
	aCaps.iIrqLines = KVgicIrqs - 32;
	}

DHvMachine* DArmArch::NewMachine(TUint64 aRamBytes, TInt& aError)
	{
	aError = HvReady();
	if (aError != KErrNone) return NULL;
	DArmMachine* m = new DArmMachine;
	aError = m ? m->Construct(aRamBytes) : KErrNoMemory;
	if (aError != KErrNone) { delete m; m = NULL; }
	return m;
	}

TInt DArmMachine::Construct(TUint64 aRamBytes)
	{
	// the tables: level 1, level 2 for the devices' GB and each GB of RAM (+ 1: unaligned), a level 3 per 2 MB
	iPoolPages = 1 + 1 + (TInt)(aRamBytes >> 30) + 2 + (TInt)(aRamBytes >> 21) + 4;
	iPool = Kern::AllocZ((iPoolPages + 1) << 12);
	iPoolPa = (TPhysAddr*)Kern::AllocZ(iPoolPages * sizeof(TPhysAddr));
	if (!iPool || !iPoolPa) return KErrNoMemory;
	iPoolLin = ((TLinAddr)iPool + 0xFFF) & ~(TLinAddr)0xFFF;
	SHvPages p = { AllocTable, TableVa, this };
	TInt r = iS2.Init(p);
	if (r != KErrNone) return r;
	NKern::LockSystem();
	for (TInt i = 1; i < 32 && !iVmid; ++i)
		if (!(VmidsUsed & (1u << i))) { VmidsUsed |= 1u << i; iVmid = i; }
	NKern::UnlockSystem();
	if (!iVmid) return KErrInUse;
	iVttbr = iS2.RootPa() | ((TUint64)iVmid << 48);
	iCntvoff = Now();
	iVgic.Init(1);
	r = iS2.Map(KGuestGicc, GicvPa, 0x2000, KS2Device);
	HypCall(HYP_TLBI_VM, iVttbr);
	return r;
	}

DArmMachine::~DArmMachine()
	{
	if (iVmid)
		{
		HypCall(HYP_TLBI_VM, iVttbr);		// before its memory and tables are anybody else's
		NKern::LockSystem();
		VmidsUsed &= ~(1u << iVmid);
		NKern::UnlockSystem();
		}
	Kern::Free(iPool);
	Kern::Free(iPoolPa);
	}

THvU64* DArmMachine::AllocTable(void* aCtx, THvU64& aPa)
	{
	DArmMachine* m = (DArmMachine*)aCtx;
	if (m->iPoolUsed == m->iPoolPages) return NULL;
	const TInt i = m->iPoolUsed++;
	const TLinAddr va = m->iPoolLin + ((TLinAddr)i << 12);
	aPa = m->iPoolPa[i] = Epoc::LinearToPhysical(va);
	return (THvU64*)va;
	}

THvU64* DArmMachine::TableVa(void* aCtx, THvU64 aPa)
	{
	DArmMachine* m = (DArmMachine*)aCtx;
	for (TInt i = 0; i < m->iPoolUsed; ++i)
		if (m->iPoolPa[i] == aPa) return (THvU64*)(m->iPoolLin + ((TLinAddr)i << 12));
	return NULL;
	}

TInt DArmMachine::MapMemory(TUint64 aGpa, const TPhysAddr* aPages, TInt aNumPages, TUint aFlags)
	{
	const THvU64 attr = aFlags & EHvMemReadOnly ? KS2RamRo : KS2Ram;
	for (TInt i = 0; i < aNumPages; )
		{
		TInt n = 1;							// physically contiguous runs, for the 2 MB blocks
		while (i + n < aNumPages && aPages[i + n] == aPages[i] + ((TPhysAddr)n << 12)) ++n;
		const TInt r = iS2.Map(aGpa + ((TUint64)i << 12), aPages[i], (TUint64)n << 12, attr);
		if (r != KErrNone) return r;
		i += n;
		}
	__asm__ __volatile__("dsb ish" : : : "memory");
	return KErrNone;
	}

void DArmMachine::SyncMemory(TLinAddr aLin, TUint aSize)
	{
	const TLinAddr end = aLin + aSize;
	const TInt line = 4 << ((RD("ctr_el0") >> 16) & 15);
	for (TLinAddr a = aLin & ~(TLinAddr)(line - 1); a < end; a += line)
		__asm__ __volatile__("dc civac, %0" : : "r"(a) : "memory");
	__asm__ __volatile__("dsb sy; ic ialluis; dsb ish; isb" : : : "memory");
	}

TInt DArmMachine::NewVcpu(TInt aIndex, DHvVcpu*& aVcpu)
	{
	if (aIndex < 0 || aIndex >= KHvMaxVcpus) return KErrArgument;
	if (iVcpus[aIndex]) return KErrAlreadyExists;
	if (aIndex && !iVcpus[aIndex - 1]) return KErrArgument;		// in order: the distributor counts them
	DArmVcpu* v = new DArmVcpu(this, aIndex);
	TInt r = v ? v->Construct() : KErrNoMemory;
	if (r != KErrNone) { delete v; return r; }
	iVcpus[aIndex] = v;
	iVgic.Init(aIndex + 1);				// (all vCPUs are made before the first Run)
	aVcpu = v;
	return KErrNone;
	}

void DArmMachine::Notify(TUint32 aCpus, DArmVcpu* aSelf)
	{
	for (TInt i = 0; i < KHvMaxVcpus; ++i)
		if ((aCpus & (1u << i)) && iVcpus[i] && iVcpus[i] != aSelf) iVcpus[i]->Poke();
	}

TInt DArmMachine::SetIrq(TUint aLine, TBool aLevel)
	{
	if (aLine >= (TUint)(KVgicIrqs - 32)) return KErrArgument;
	const TInt irq = __SPIN_LOCK_IRQSAVE(iLock);
	const TUint32 who = iVgic.SetLine(0, 32 + aLine, aLevel != 0);
	__SPIN_UNLOCK_IRQRESTORE(iLock, irq);
	Notify(who, NULL);
	return KErrNone;
	}

// ---- a virtual CPU

DArmVcpu::DArmVcpu(DArmMachine* aVm, TInt aIndex)
	: iVm(aVm), iIndex(aIndex), iRunningCpu(-1)
	{}

TInt DArmVcpu::Construct()
	{
	iMem = Kern::AllocZ(2 << 12);
	if (!iMem) return KErrNoMemory;
	iG = (SHypCtx*)(((TLinAddr)iMem + 0xFFF) & ~(TLinAddr)0xFFF);
	iGPa = Epoc::LinearToPhysical((TLinAddr)iG);
	HypCall(HYP_MAP_RAM, iGPa);
	_LIT(KName, "PheHvVcpu");
	const TInt r = Kern::SemaphoreCreate(iSem, KName, 0);
	ResetRegs();
	iOn = iIndex == 0;
	return r;
	}

DArmVcpu::~DArmVcpu()
	{
	if (iSem) iSem->Close(NULL);
	Kern::Free(iMem);
	}

void DArmVcpu::ResetRegs()
	{
	memclr(iG, sizeof(*iG));
	unsigned long* s = iG->iSys;
	iG->iPstate = 0x3C5;						// EL1h, DAIF masked
	s[HS_SCTLR] = 0x30D00800;					// RES1; MMU and caches off
	s[HE_HCR] = (1ul << 0) | (1ul << 1)			// VM, SWIO
		| (7ul << 3)							// FMO, IMO, AMO: physical interrupts end the run, virtual ones are on
		| (1ul << 9) | (1ul << 10)				// FB, BSU inner shareable: the guest's local maintenance reaches the CPU it moves to
		| (1ul << 13) | (1ul << 19)				// TWI, TSC
		| (1ul << 20) | (1ul << 21)				// TIDCP, TACR
		| (1ul << 31);							// RW
	s[HE_VTTBR] = iVm->iVttbr;
	s[HE_VTCR] = KS2Vtcr;
	s[HE_CPTR] = 0x33FF;
	s[HE_MDCR] = (1ul << 11) | (1ul << 10) | (1ul << 9) | (1ul << 6) | (1ul << 5) | ((RD("pmcr_el0") >> 11) & 31);
	s[HE_CNTHCTL] = 1;							// the counter readable, the physical timer trapped
	s[HE_CNTVOFF] = iVm->iCntvoff;
	s[HE_VMPIDR] = (1ul << 31) | (TUint)iIndex;
	s[HE_VPIDR] = RD("midr_el1");
	iVmcr = iApr = 0;
	iLoadIss = iCallPending = 0;
	}

TUint64* DArmVcpu::Reg(TUint aReg)
	{
	if (aReg <= 30) return (TUint64*)&iG->iX[aReg];
	switch (aReg)
		{
		case EHvArm64Pc: return (TUint64*)&iG->iPc;
		case EHvArm64Pstate: return (TUint64*)&iG->iPstate;
		case EHvArm64SpEl1: return (TUint64*)&iG->iSys[HS_SP_EL1];
		case EHvArm64SctlrEl1: return (TUint64*)&iG->iSys[HS_SCTLR];
		case EHvArm64ElrEl1: return (TUint64*)&iG->iSys[HS_ELR];
		case EHvArm64EsrEl1: return (TUint64*)&iG->iSys[HS_ESR];
		case EHvArm64FarEl1: return (TUint64*)&iG->iSys[HS_FAR];
		case EHvArm64VbarEl1: return (TUint64*)&iG->iSys[HS_VBAR];
		default: return NULL;
		}
	}

TInt DArmVcpu::SetReg(TUint aReg, TUint64 aValue)
	{
	TUint64* r = Reg(aReg);
	if (!r) return KErrArgument;
	if (aReg == EHvArm64Pstate && ((aValue & 0x10) || ((aValue >> 2) & 3) > 1)) return KErrArgument;	// AArch64, EL0 or EL1
	*r = aValue;
	return KErrNone;
	}

TInt DArmVcpu::GetReg(TUint aReg, TUint64& aValue)
	{
	TUint64* r = Reg(aReg);
	if (!r) return KErrArgument;
	aValue = *r;
	return KErrNone;
	}

void DArmVcpu::Poke()
	{
	const TInt cpu = __atomic_load_n(&iRunningCpu, __ATOMIC_SEQ_CST);
	if (cpu >= 0) send_resched_ipi(cpu);		// any physical interrupt ends the run
	if (__atomic_exchange_n(&iWaiting, 0, __ATOMIC_SEQ_CST)) Kern::SemaphoreSignal(*iSem);
	}

void DArmVcpu::PowerOn(TUint64 aEntry, TUint64 aArg)
	{
	ResetRegs();
	iG->iPc = aEntry;
	iG->iX[0] = aArg;
	__atomic_store_n(&iOn, 1, __ATOMIC_SEQ_CST);
	Poke();
	}

// is the guest's virtual timer asserting its interrupt? (from the saved registers)
TBool DArmVcpu::TimerDue()
	{
	const unsigned long* s = iG->iSys;
	return (s[HS_CNTV_CTL] & 3) == 1 && (TInt64)(Now() - s[HE_CNTVOFF] - s[HS_CNTV_CVAL]) >= 0;
	}

TInt DArmVcpu::Enter()
	{
	THvU32 lr[KVgicMaxLr];
	bool more;
	const TInt irq = NKern::DisableAllInterrupts();
	const TInt cpu = NKern::CurrentCpu();
	__atomic_store_n(&iRunningCpu, cpu, __ATOMIC_SEQ_CST);		// from here on Poke sends an IPI, which ends the run at once
	if (__atomic_load_n(&iKick, __ATOMIC_SEQ_CST))
		{
		iRunningCpu = -1;
		NKern::RestoreInterrupts(irq);
		return HYP_EXIT_IRQ;
		}
	if (!(PpiOn & (1u << cpu)))
		{
		Arm64PpiEnable(KPpiMaintenance, TRUE);
		Arm64PpiEnable(KPpiHypTimer, TRUE);
		__atomic_or_fetch(&PpiOn, 1u << cpu, __ATOMIC_SEQ_CST);
		}
	const TBool due = TimerDue();
	__SPIN_LOCK(iVm->iLock);
	iVm->iVgic.SetLine(iIndex, KPpiVirtTimer, due != 0);
	const TInt n = iVm->iVgic.Flush(iIndex, lr, NumLr, more);
	__SPIN_UNLOCK(iVm->iLock);
	if (due) Arm64PpiEnable(KPpiVirtTimer, FALSE);		// asserted until the guest serves it: it would end every run
	for (TInt i = 0; i < n; ++i) Gich[0x40 + i] = lr[i];
	Gich[2] = iVmcr;
	Gich[0x3C] = iApr;
	Gich[0] = 1 | (more ? 1u << 3 : 0);					// En, NPIE
	__asm__ __volatile__("dsb sy" : : : "memory");
	if (LastVcpu[cpu] != this)
		{	// another vCPU of the same machine may have left per-CPU translations under the shared VMID
		LastVcpu[cpu] = this;
		HypCall(HYP_TLBI_VM_LOCAL, iVm->iVttbr);
		}
	const TInt why = (TInt)HypCall(HYP_RUN, iGPa, iGPa + KHostCtx);
	for (TInt i = 0; i < n; ++i) { lr[i] = Gich[0x40 + i]; Gich[0x40 + i] = 0; }
	iVmcr = Gich[2];
	iApr = Gich[0x3C];
	Gich[0] = 0;
	__asm__ __volatile__("dsb sy" : : : "memory");
	if (due) Arm64PpiEnable(KPpiVirtTimer, TRUE);		// the kernel's timeslice timer again
	__SPIN_LOCK(iVm->iLock);
	iVm->iVgic.Sync(iIndex, lr, n);
	__SPIN_UNLOCK(iVm->iLock);
	__atomic_store_n(&iRunningCpu, -1, __ATOMIC_SEQ_CST);
	NKern::RestoreInterrupts(irq);						// the interrupt that ended the run is taken here
	++iStats.iRuns;
	return why;
	}

// wait until the guest has something to do: an interrupt, its timer, a kick, power
void DArmVcpu::Idle()
	{
	__atomic_store_n(&iWaiting, 1, __ATOMIC_SEQ_CST);
	TInt ticks = 0;							// for ever
	TBool wait = !__atomic_load_n(&iKick, __ATOMIC_SEQ_CST);
	if (wait && iOn)
		{
		const unsigned long* s = iG->iSys;
		const TInt irq = __SPIN_LOCK_IRQSAVE(iVm->iLock);
		wait = !iVm->iVgic.HasPending(iIndex);
		__SPIN_UNLOCK_IRQRESTORE(iVm->iLock, irq);
		if (wait && (s[HS_CNTV_CTL] & 3) == 1)
			{
			const TInt64 left = (TInt64)(s[HS_CNTV_CVAL] + s[HE_CNTVOFF] - Now());
			if (left <= 0) wait = FALSE;
			else
				{
				const TInt64 us = left / (TInt64)Max((TInt)(RD("cntfrq_el0") / 1000000), 1);
				ticks = us > 1000000000 ? 0 : (TInt)(us / NKern::TickPeriod()) + 1;
				}
			}
		}
	if (wait)
		{
		++iStats.iIdles;
		if (Kern::SemaphoreWait(*iSem, ticks) == KErrNone) return;		// Poke took iWaiting
		}
	if (!__atomic_exchange_n(&iWaiting, 0, __ATOMIC_SEQ_CST))
		Kern::SemaphoreWait(*iSem, 0);		// a Poke crossed: its signal is there or on its way
	}

void DArmVcpu::PutLoad(TUint64 aValue)
	{
	const TUint32 iss = iLoadIss;
	const TInt bits = 8 << ((iss >> 22) & 3), rt = (iss >> 16) & 31;
	iLoadIss = 0;
	if (bits < 64) aValue &= (1ull << bits) - 1;
	if ((iss & (1u << 21)) && bits < 64)		// sign extend
		{
		aValue = (TUint64)((TInt64)(aValue << (64 - bits)) >> (64 - bits));
		if (!(iss & (1u << 15))) aValue &= 0xFFFFFFFFull;
		}
	if (rt != 31) iG->iX[rt] = aValue;
	}

TBool DArmVcpu::Fail(THvExit& aExit, TUint64 aAddr)
	{
	aExit.iReason = EHvExitFail;
	aExit.iAddr = aAddr;
	aExit.iData = iG->iEsr;
	return TRUE;
	}

TBool DArmVcpu::DataAbort(THvExit& aExit)
	{
	const TUint32 esr = (TUint32)iG->iEsr;
	const TUint64 ipa = ((iG->iHpfar & 0xFFFFFFFFF0ull) << 8) | (iG->iFar & 0xFFF);
	if (!(esr & (1u << 24)) || (esr & (1u << 7))) return Fail(aExit, ipa);	// no syndrome (a pair, a write-back), or a table walk
	const TInt size = 1 << ((esr >> 22) & 3), rt = (esr >> 16) & 31;
	const TBool write = (esr >> 6) & 1;
	TUint64 v = write && rt != 31 ? iG->iX[rt] : 0;
	if (size < 8) v &= (1ull << (8 * size)) - 1;
	iG->iPc += 4;
	if (!write) iLoadIss = esr | 1u;		// (never 0; DFSC is not looked at again)
	if (ipa >= KGuestGicd && ipa < KGuestGicd + 0x1000)
		{
		++iStats.iMmioKernel;
		TUint32 kick = 0, r = 0;
		if (size > 4) return Fail(aExit, ipa);
		const TBool due = TimerDue();		// reads of the pending registers show the line as it is
		const TInt irq = __SPIN_LOCK_IRQSAVE(iVm->iLock);
		iVm->iVgic.SetLine(iIndex, KPpiVirtTimer, due != 0);
		if (write) kick = iVm->iVgic.Write(iIndex, (TUint32)(ipa - KGuestGicd), size, (TUint32)v);
		else r = iVm->iVgic.Read(iIndex, (TUint32)(ipa - KGuestGicd), size);
		__SPIN_UNLOCK_IRQRESTORE(iVm->iLock, irq);
		if (!write) PutLoad(r);
		iVm->Notify(kick, this);
		return FALSE;
		}
	++iStats.iMmioUser;
	aExit.iReason = EHvExitMmio;
	aExit.iAddr = ipa;
	aExit.iData = v;
	aExit.iSize = (TUint8)size;
	aExit.iWrite = (TUint8)write;
	return TRUE;
	}

// PSCI 1.0 by HVC or SMC, 32- and 64-bit calling convention
TBool DArmVcpu::Call(THvExit& aExit)
	{
	unsigned long* x = iG->iX;
	const TInt64 KPsciNotSupported = -1, KPsciInvalid = -2, KPsciAlreadyOn = -4;
	const TUint32 fn = (TUint32)x[0];
	TInt64 r;
	switch (fn)
		{
		case 0x84000000: r = 0x10000; break;					// PSCI_VERSION
		case 0x8400000A:										// PSCI_FEATURES
			switch ((TUint32)x[1])
				{
				case 0x84000000: case 0x8400000A: case 0x84000002: case 0x84000003: case 0xC4000003: case 0x84000004:
				case 0xC4000004: case 0x84000006: case 0x84000008: case 0x84000009: r = 0; break;
				default: r = KPsciNotSupported;
				}
			break;
		case 0x84000006: r = 2; break;							// MIGRATE_INFO_TYPE: no trusted OS
		case 0x84000002:										// CPU_OFF
			__atomic_store_n(&iOn, 0, __ATOMIC_SEQ_CST);
			return FALSE;
		case 0x84000003: case 0xC4000003:						// CPU_ON
			{
			const TUint64 t = x[1] & 0xFF00FFFFFFull;
			DArmVcpu* v = t < (TUint64)KHvMaxVcpus ? iVm->iVcpus[t] : NULL;
			if (!v) r = KPsciInvalid;
			else if (v->iOn) r = KPsciAlreadyOn;
			else { v->PowerOn(x[2], x[3]); r = 0; }
			break;
			}
		case 0x84000004: case 0xC4000004:						// AFFINITY_INFO: 0 on, 1 off
			{
			const TUint64 t = x[1] & 0xFF00FFFFFFull;
			DArmVcpu* v = t < (TUint64)KHvMaxVcpus ? iVm->iVcpus[t] : NULL;
			r = !v ? KPsciInvalid : v->iOn ? 0 : 1;
			break;
			}
		case 0x84000008: aExit.iReason = EHvExitPowerOff; return TRUE;
		case 0x84000009: aExit.iReason = EHvExitReset; return TRUE;
		default:
			// the ranges of the SMC calling convention a guest probes: not supported. A vendor hypervisor call: the monitor's
			if ((fn >> 24 & 0x3F) != 6) { r = KPsciNotSupported; break; }
			iCallPending = 1;
			aExit.iReason = EHvExitUnknownCall;
			aExit.iAddr = fn;
			aExit.iData = x[1];
			return TRUE;
		}
	x[0] = (unsigned long)r;
	return FALSE;
	}

TBool DArmVcpu::Sync(THvExit& aExit)
	{
	const TUint32 esr = (TUint32)iG->iEsr;
	switch (esr >> 26)
		{
		case 0x01:									// WFI
			iG->iPc += 4;
			Idle();
			return FALSE;
		case 0x16: return Call(aExit);				// HVC: the return address is past it already
		case 0x17: iG->iPc += 4; return Call(aExit);	// SMC, trapped at the instruction
		case 0x18:									// a system register: debug, PMU, the physical timer, implementation defined
			++iStats.iSysregs;
			iG->iPc += 4;
			if ((esr & 1) && ((esr >> 5) & 31) != 31) iG->iX[(esr >> 5) & 31] = 0;		// reads as zero, writes ignored
			return FALSE;
		case 0x24: return DataAbort(aExit);
		default: return Fail(aExit, ((iG->iHpfar & 0xFFFFFFFFF0ull) << 8) | (iG->iFar & 0xFFF));
		}
	}

TInt DArmVcpu::Run(THvExit& aExit)
	{
	if (iLoadIss) PutLoad(aExit.iData);
	if (iCallPending) { iCallPending = 0; iG->iX[0] = aExit.iData; }
	aExit.iVcpu = iIndex;
	for (;;)
		{
		if (__atomic_exchange_n(&iKick, 0, __ATOMIC_SEQ_CST))
			{
			aExit.iReason = EHvExitKicked;
			break;
			}
		if (!iOn) { Idle(); continue; }
		const TInt why = Enter();
		if (why == HYP_EXIT_IRQ || why == HYP_EXIT_FIQ) { ++iStats.iIrqExits; continue; }
		if (why == HYP_EXIT_SYNC ? Sync(aExit) : Fail(aExit, 0)) break;
		}
	aExit.iPc = iG->iPc;
	return KErrNone;
	}

// ---- the driver

class DHvArmDevice : public DPhysicalDevice
	{
public:
	DHvArmDevice() { iVersion = TVersion(KHvVersion, 0, 0); }
	~DHvArmDevice();
	TInt Install() { _LIT(KName, "PheHv.Arm64"); return SetName(&KName); }
	void GetCaps(TDes8& aDes) const { TPckgBuf<TVersion> b(iVersion); Kern::InfoCopy(aDes, b); }
	TInt Create(DBase*& aChannel, TInt, const TDesC8*, const TVersion&) { aChannel = new DArmArch; return aChannel ? KErrNone : KErrNoMemory; }
	TInt Validate(TInt, const TDesC8*, const TVersion&) { return HvReady(); }
	};

DHvArmDevice::~DHvArmDevice()
	{	// no channel is left. The interrupts that ended runs go quiet before the code does
	const TInt n = NKern::NumberOfCpus();
	const TUint32 old = NKern::ThreadSetCpuAffinity(NKern::CurrentThread(), 0);
	for (TInt i = 0; i < n; ++i)
		{
		if (!(PpiOn & (1u << i))) continue;
		NKern::ThreadSetCpuAffinity(NKern::CurrentThread(), i);
		Arm64PpiEnable(KPpiMaintenance, FALSE);
		Arm64PpiEnable(KPpiHypTimer, FALSE);
		}
	NKern::ThreadSetCpuAffinity(NKern::CurrentThread(), old);
	}

DECLARE_STANDARD_PDD() { return new DHvArmDevice; }
