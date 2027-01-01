// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later
// xa_variant.cpp -- Phorepoc AArch64 (LP64): class A (the ASSP/variant interface) for a generic arm64 board, folded
// into the kernel (no separate variant DLL / Asic object yet). The board (nkern/board) already owns the
// PL011, the GICv3 and the generic timer; this file routes the kernel's A:: calls to it.
// Provenance: basis: kernel/x86/cinit.cpp, cutils.cpp, cexec.cpp (EPL-1.0: A::Init1 startup-reason logic,
//   DebugPrint shape, InitDummyMsgQ). derived: adapted. not-read: n/a. TODO = honest first cut.
#include <kern_priv.h>

extern "C" void kputs(const char*);
extern "C" void Sop64IpcRingDump();	// xa_exec.cpp: the last 32-bit IPC requests
void Sop64ThreadsDump();	// xa_exec.cpp: every 32-bit thread's wait object + user pc
static const TInt KVirtTickPeriodUs = 1000;		// the board's generic-timer tick: 1 ms

// The variant is folded into the kernel image: its ROM record (built by ekern/board/aboot.cpp) points here.
static SVariantInterfaceBlock TheVib;
extern "C" TInt Arm64VariantEntry(TInt) { return 1; }		// bit 0: call CreateVariant with mode 1 -> the VIB
extern "C" TInt Arm64ExtensionEntry(TInt) { return KErrNone; }
// exstart.cpp is linked into the kernel image (EXSTART=1), so its StartSecondaryDfc is constructed with the
// kernel's static constructors, when Kern::SvMsgQue() is still NULL (a real ROM loads exstart as an extension DLL,
// whose constructors run later). Give the DFC its queue, then run exstart's entry.
extern TDfc StartSecondaryDfc __attribute__((weak));		// weak: the kernel recipe links no exstart
extern "C" TInt ExStartModuleEntry(TInt) __attribute__((weak));
// A process dies (DProcess::Die, or its last thread's exit) just AFTER the EEventKillThread dispatch, in the dying
// thread, and its object may be freed at the last close straight after (found in bring-up: the "%O on a dead process
// crashes" was this log reading a FREED DProcess, iName = a heap cell header). So the kill event takes a reference
// and arms a one-shot 10 ms timer whose DFC prints the process state and drops the reference.
// a few slots (two processes may die within the 10 ms), taken and emptied under the system lock.
const TInt KDeathSlots = 8;
static DProcess* DeathProcess[KDeathSlots];
static void DeathDfcFn(TAny*)
	{
	for (TInt i = 0; i < KDeathSlots; ++i)
		{
		NKern::LockSystem();
		DProcess* p = DeathProcess[i];
		DeathProcess[i] = NULL;
		NKern::UnlockSystem();
		if (!p)
			continue;
		if (p->iExitType != EExitPending)
			Kern::Printf("[death] process %O dead: exit type %d reason %d %S", p, p->iExitType, p->iExitReason, &p->iExitCategory);
		else
			Kern::Printf("[death] process %O still running", p);
		p->Close(NULL);
		}
	}
static TDfc DeathDfc(DeathDfcFn, NULL, 1);
static void DeathTimerFn(TAny*) { DeathDfc.Add(); }
static NTimer DeathTimer(DeathTimerFn, NULL);

// The bring-up death log: a DKernelEventHandler (the kernel's own debug-agent hook, kernel.h) that prints
// every thread and process death -- exit type, reason, category -- as the serial marker for the exit path.
static TUint Arm64DeathLog(TKernelEvent aEvent, TAny* a1, TAny*, TAny*)
	{
	if (aEvent == EEventKillThread)
		{
		DThread* t = (DThread*)a1;
		Kern::Printf("[death] thread %O exit type %d reason %d %S", t, t->iExitType, t->iExitReason, &t->iExitCategory);
		// SoP64: the first panic of a 32-bit thread prints the 32-bit code segment map (name, run address, size), so a
		// user-side "PH: PANIC ... lr=" address resolves offline (once per boot: bounded)
		static TBool sop64IpcDone;	// the last 32-bit IPC requests (xa_exec.cpp), at the first 32-bit death per boot
		if (!sop64IpcDone && (t->iOwningProcess->iAttributes & DProcess::ESop64))
			{
			sop64IpcDone = ETrue;
			Sop64IpcRingDump();
			}
		static TInt sop64MapDone;	// (the first death, then up to 2 panics: DLLs loaded later appear)
		if ((!sop64MapDone || (t->iExitType == EExitPanic && sop64MapDone < 3)) && (t->iOwningProcess->iAttributes & DProcess::ESop64))
			{
			++sop64MapDone;
			Kern::AccessCode();
			SDblQueLink* anchor = &DCodeSeg::GlobalList.iA;
			for (SDblQueLink* l = anchor->iNext; l != anchor; l = l->iNext)
				{
				DCodeSeg* s = _LOFF(l, DCodeSeg, iLink);
				if (s->iAttr & KCodeSegAttSop64)
					Kern::Printf("[sop64map] %08x %06x %S", (TUint)s->iRunAddress, (TUint)s->iSize, &s->iRootName);
				}
			Kern::EndAccessCode();
			}
		if (!DeathDfc.iDfcQ)
			DeathDfc.SetDfcQ(Kern::SvMsgQue());
		DProcess* p = t->iOwningProcess;
		p->Open();				// hold the object until the DFC has printed it (its last close may come first)
		NKern::LockSystem();
		TInt i = 0;
		while (i < KDeathSlots && DeathProcess[i] && DeathProcess[i] != p) ++i;
		const TBool take = i < KDeathSlots && !DeathProcess[i];
		if (take) DeathProcess[i] = p;
		NKern::UnlockSystem();
		if (!take)
			p->Close(NULL);		// already queued (another of its threads), or no slot
		DeathTimer.Cancel();
		DeathTimer.OneShot(10);
		}
	else if (aEvent == EEventAddProcess)		// which process an action starts (a launcher tap)
		{
		Kern::Printf("[proc] new %O", (DProcess*)a1);
		// SoP64: a new process also prints the last 32-bit IPC requests (a silent 32-bit app's pending one): start
		// any EXE to see them (bounded: 3 per boot)
		static TInt ipcDumps;
		extern TInt Sop64IpcCount();
		if (ipcDumps < 3 && Sop64IpcCount())
			{
			++ipcDumps;
			Sop64IpcRingDump();
			}
		}
	else if (aEvent == EEventRemoveProcess)
		{
		DProcess* p = (DProcess*)a1;
		Kern::Printf("[death] process %O exit type %d reason %d %S", p, p->iExitType, p->iExitReason, &p->iExitCategory);
		}
	return DKernelEventHandler::ERunNext;
	}
// Installed by Arm64_EnterUser on the first user thread (thread context, kernel up; the extension entry is too
// early for DKernelEventHandler::Add). Static storage: no heap dependence.
extern "C" void Arm64_InstallDeathLog()
	{
	static TUint64 store[(sizeof(DKernelEventHandler) + 7) / 8];
	static TBool done;
	if (done)
		return;
	done = ETrue;
	(new (store) DKernelEventHandler(Arm64DeathLog, NULL))->Add();
	}

void Arm64StartMediaExtensions() __attribute__((weak));
void Arm64StartDisplay() __attribute__((weak));
void Arm64StartPower() __attribute__((weak));
#ifdef ARM64_HEADLESS
void Arm64StartHeadless();
#endif
extern "C" TInt Arm64ExStartEntry(TInt aReason)
	{
	if (!&ExStartModuleEntry)
		return aReason==KModuleEntryReasonExtensionInit0 ? 0 : KErrNone;
	StartSecondaryDfc.SetDfcQ(Kern::SvMsgQue());
	if (aReason == KModuleEntryReasonExtensionInit1 && &Arm64StartMediaExtensions)
		Arm64StartMediaExtensions();	// plan the local-media stack (board/am_media.cpp, MEDIA=1)
	if (aReason == KModuleEntryReasonExtensionInit1 && &Arm64StartDisplay)
		Arm64StartDisplay();			// the board's display stack (weak hook)
	if (aReason == KModuleEntryReasonExtensionInit1 && &Arm64StartPower)
		Arm64StartPower();				// the power controller (board/am_power.cpp, PSCI off/reset)
#ifdef ARM64_HEADLESS
	if (aReason == KModuleEntryReasonExtensionInit1)
		Arm64StartHeadless();			// board/am_headless.cpp: the serial port and the monitor's kernel half
#endif
	return ExStartModuleEntry(aReason);
	}
extern "C" __attribute__((weak)) void Arm64_StartTick(TInt /*aPeriodUs*/) {}	// board: GIC + generic timer

TInt A::CreateVariant(const TAny*, TInt aMode)
	{
	TheVib.iVer = 0;
	TheVib.iSize = sizeof(SVariantInterfaceBlock);
	TUint64 f; __asm__ __volatile__("mrs %0, cntfrq_el0" : "=r"(f));
	TheVib.iMaxCpuClock = UI64LIT(1000000000);
	TheVib.iTimestampFreq = (TUint32)f;
	TheVib.iMaxTimerClock = 128*1000;		// NKern::Init0 divides by 128 -> 1000 timer ticks/s
	if (aMode & 1)
		K::VariantData[0] = &TheVib;
	return KErrNone;
	}

// The initial time: the kernel's default handler (P::DefaultInitialTime) ignores the hardware clock on a cold start,
// which is every boot here; a battery-backed RTC keeps the time across them, so a board that has one is asked
// regardless (its hook says KErrNotReady when the clock was never set, and the kernel then uses the ROM timestamp).
extern "C" TInt Arm64BoardRtcRead(TInt& aSecondsFrom2000) __attribute__((weak));
static TInt Arm64InitialTime()
	{
	TInt s;
	return Arm64BoardRtcRead(s) == KErrNone ? s : KErrCorrupt;
	}

void PheKLogHook() __attribute__((weak));	// core os/src/pheklog: the kernel's messages, kept for dmesg
void A::Init1()
	{
	if (&PheKLogHook)
		PheKLogHook();
	TheSuperPage().iStartupReason = EStartupColdReset;	// TODO: warm-reset detection (superpage signature)
	K::ColdStart = ETrue;
	if (&Arm64BoardRtcRead)
		Kern::SetInitialTimeHandler(Arm64InitialTime);
	NTimerQ::Init1(KVirtTickPeriodUs);
	Arm64_StartTick(KVirtTickPeriodUs);
	}
void A::Init2() {}

#ifdef __SMP__
// the application processors (kernel/arm/cinit.cpp's shape): one K::InitAP per CPU the board has (Arm64_NumCpus, its
// PSCI CPU_ON in NKern::BootAP); a board without them stays on one CPU
extern "C" __attribute__((weak)) TInt Arm64_NumCpus() { return 1; }
extern "C" __attribute__((weak)) void Arm64_StartTickAP() {}
void A::InitAPs()
	{
	const TInt ncpus = Arm64_NumCpus();
	for (TInt i = 1; i < ncpus; ++i)
		{
		SArm64APBootInfo info;
		memclr(&info, sizeof(info));
		info.iCpu = i;					// the MPIDR affinity-0 number (A53 clusters: CPU i = Aff0 i)
		K::InitAP(i, &info, 500);
		}
	}
void A::Init2AP() { Arm64_StartTickAP(); }	// this AP's own tick (ApMainGeneric, after NKern::Init on it)
#endif

// kernel/x86/cexec.cpp: the dummy message queue KernMsgTest uses
void dummyMsg(TAny*);
TMessageQue DummyMsgQ(dummyMsg, NULL, NULL, 1);
void dummyMsg(TAny*) { DummyMsgQ.iMessage->Complete(KErrNone, ETrue); }
void A::Init3()
	{
	extern void Arm64_RamAbove4GCheck();
	Arm64_RamAbove4GCheck();
	extern void Arm64_TellProtection();
	Arm64_TellProtection();
	extern void Sop64S2Test();		// xa_sop64.cpp: SoP64 rung S2, a loop in AArch32 EL0
	Sop64S2Test();
	extern void Sop64Publish();		// xa_sop64.cpp: what the SoC offers 32-bit apps (P&S, the developer menu)
	Sop64Publish();
	DummyMsgQ.SetDfcQ(K::DfcQ0);
	DummyMsgQ.Receive();
	}

static TSpinLock DbgSpinLock(TSpinLock::EOrderBTrace);
void A::DebugPrint(const TText* aPtr, TInt aLen, TBool aNewLine)
	{
	char buf[132];
	TInt irq = DbgSpinLock.LockIrqSave();
	while (aLen > 0)
		{
		TInt n = aLen > 128 ? 128 : aLen;
		for (TInt i=0; i<n; ++i)
			buf[i] = (char)aPtr[i];
		buf[n] = 0;
		kputs(buf);
		aPtr += n; aLen -= n;
		}
	if (aNewLine)
		kputs("\n");
	DbgSpinLock.UnlockIrqRestore(irq);
	}

static TUint8 MachineConfig[64];
TPtr8 A::MachineConfiguration() { return TPtr8(MachineConfig, sizeof(MachineConfig), sizeof(MachineConfig)); }
// 
// plan EVariantHalVariantInfo is the one UserHal::MachineInfo() requires ("must always be implemented!",
// us_exec.cpp) -- fntstore's CFontStore::ConstructL, i.e. FBSERV, leaves -5 without it (the x86 port's X4.19 finding,
// the x86 kernel's xk_entry.cpp; same shape: the Syborg ASSP's machine UID, our clock values)
// PHOREPOC: the user's Restart (SysAp's power menu) says so before it restarts; only that restart arms slot B again
// (board/am_power.cpp). sysmon's restart of a crashed system process takes the same power-model path and must NOT
// re-arm: a crashing slot B image then falls back to golden A (2026-12-13: a crashing slot B re-armed itself ~19 times)
const TInt KPhVariantHalDeliberateRestart = 0x50480001;
TBool Arm64DeliberateRestartRequested = EFalse;

TInt A::VariantHal(TInt aFunction, TAny* a1, TAny*)
	{
	if (aFunction == KPhVariantHalDeliberateRestart)
		{
		if (!Kern::CurrentThreadHasCapability(ECapabilityPowerMgmt, __PLATSEC_DIAGNOSTIC_STRING("Checked by Phorepoc deliberate restart")))
			return KErrPermissionDenied;
		Arm64DeliberateRestartRequested = ETrue;
		return KErrNone;
		}
	if (aFunction == EVariantHalCurrentNumberOfScreens)
		{	// HAL EDisplayNumberOfScreens (WSERV's CWsTop::InitStaticsL): the one ramfb screen (board/am_display.cpp)
		TInt n = 1;
		kumemput32(a1, &n, sizeof(n));
		return KErrNone;
		}
	if (aFunction != EVariantHalVariantInfo)
		return KErrNotSupported;
	TVariantInfoV01Buf infoBuf;
	TVariantInfoV01& info = infoBuf();
	const TUint clockKHz = 2000000;					// TODO: CNTFRQ-calibrated
	info.iRomVersion = Epoc::RomHeader().iVersion;
	info.iMachineUniqueId = TInt64(0x10005152) << 32;
	info.iLedCapabilities = 0;
	info.iProcessorClockInKHz = clockKHz;
	info.iSpeedFactor = clockKHz / 25;
	Kern::InfoCopy(*(TDes8*)a1, infoBuf);
	return KErrNone;
	}

// The hardware clock (the kernel's secure time, UTC): the board's battery-backed RTC through its hooks. A board
// without one says so, and the kernel starts from the ROM's timestamp (P::InitSystemTime).
extern "C" TInt Arm64BoardRtcWrite(TInt aSecondsFrom2000) __attribute__((weak));
TInt A::SystemTimeInSecondsFrom2000(TInt& aTime)
	{
	return &Arm64BoardRtcRead ? Arm64BoardRtcRead(aTime) : KErrNotSupported;
	}
TInt A::SetSystemTimeInSecondsFrom2000(TInt aTime)
	{
	return &Arm64BoardRtcWrite ? Arm64BoardRtcWrite(aTime) : KErrNotSupported;
	}

extern "C" void Arm64BoardFatal(const char* aCat, TInt aCatLen, TInt aFault) __attribute__((weak));
void A::StartCrashDebugger(const TAny* aCat, TInt aFault)
	{
	kputs("\nA::StartCrashDebugger (none)\n");
	if (&Arm64BoardFatal)	// the board's last words: K::DoFault passes the category as a TDesC8
		{
		const TDesC8* cat = (const TDesC8*)aCat;
		Arm64BoardFatal(cat ? (const char*)cat->Ptr() : 0, cat ? cat->Length() : 0, aFault);
		}
	NKern::DisableAllInterrupts();
	for (;;) __asm__ __volatile__("wfe");
	}
