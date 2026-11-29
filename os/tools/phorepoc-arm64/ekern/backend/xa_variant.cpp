// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// xa_variant.cpp -- Phorepoc AArch64 (LP64): class A (the ASSP/variant interface) for QEMU `virt`, folded
// into the kernel (no separate variant DLL / Asic object yet). The board (nkern/board) already owns the
// PL011, the GICv3 and the generic timer; this file routes the kernel's A:: calls to it.
// Provenance: basis: kernel/x86/cinit.cpp, cutils.cpp, cexec.cpp (EPL-1.0: A::Init1 startup-reason logic,
//   DebugPrint shape, InitDummyMsgQ). derived: adapted. not-read: n/a. A64_TODO = honest first cut.
#include <kern_priv.h>

extern "C" void kputs(const char*);
static const TInt KVirtTickPeriodUs = 1000;		// the board's generic-timer tick: 1 ms

// The variant is folded into the kernel image: its ROM record (built by ekern/board/aboot.cpp) points here.
static SVariantInterfaceBlock TheVib;
extern "C" TInt Arm64VariantEntry(TInt) { return 1; }		// bit 0: call CreateVariant with mode 1 -> the VIB
extern "C" TInt Arm64ExtensionEntry(TInt) { return KErrNone; }
// L6: exstart.cpp is linked into the kernel image (EXSTART=1), so its StartSecondaryDfc is constructed with the
// kernel's static constructors, when Kern::SvMsgQue() is still NULL (a real ROM loads exstart as an extension DLL,
// whose constructors run later). Give the DFC its queue, then run exstart's entry.
extern TDfc StartSecondaryDfc __attribute__((weak));		// weak: run_l5.sh links no exstart
extern "C" TInt ExStartModuleEntry(TInt) __attribute__((weak));
// A process dies (DProcess::Die, or its last thread's exit) just AFTER the EEventKillThread dispatch, in the dying
// thread, and its object may be freed at the last close straight after (L8 finding: the L7 "%O on a dead process
// crashes" was this log reading a FREED DProcess, iName = a heap cell header). So the kill event takes a reference
// and arms a one-shot 10 ms timer whose DFC prints the process state and drops the reference.
// L8: a few slots (two processes may die within the 10 ms), taken and emptied under the system lock.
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

// The bring-up death log (L7): a DKernelEventHandler (the kernel's own debug-agent hook, kernel.h) that prints
// every thread and process death -- exit type, reason, category -- as the serial marker for the exit path.
static TUint Arm64DeathLog(TKernelEvent aEvent, TAny* a1, TAny*, TAny*)
	{
	if (aEvent == EEventKillThread)
		{
		DThread* t = (DThread*)a1;
		Kern::Printf("[death] thread %O exit type %d reason %d %S", t, t->iExitType, t->iExitReason, &t->iExitCategory);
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
	else if (aEvent == EEventAddProcess)		// (P64-13) which process an action starts (a launcher tap)
		Kern::Printf("[proc] new %O", (DProcess*)a1);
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
extern "C" TInt Arm64ExStartEntry(TInt aReason)
	{
	if (!&ExStartModuleEntry)
		return aReason==KModuleEntryReasonExtensionInit0 ? 0 : KErrNone;
	StartSecondaryDfc.SetDfcQ(Kern::SvMsgQue());
	if (aReason == KModuleEntryReasonExtensionInit1 && &Arm64StartMediaExtensions)
		Arm64StartMediaExtensions();	// plan L7: the local-media stack (board/am_media.cpp, MEDIA=1)
	if (aReason == KModuleEntryReasonExtensionInit1 && &Arm64StartDisplay)
		Arm64StartDisplay();			// plan L9: ramfb + the display HAL (board/am_display.cpp)
	if (aReason == KModuleEntryReasonExtensionInit1 && &Arm64StartPower)
		Arm64StartPower();				// round 7: the power controller (board/am_power.cpp, PSCI off/reset)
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

void A::Init1()
	{
	TheSuperPage().iStartupReason = EStartupColdReset;	// A64_TODO: warm-reset detection (superpage signature)
	K::ColdStart = ETrue;
	NTimerQ::Init1(KVirtTickPeriodUs);
	Arm64_StartTick(KVirtTickPeriodUs);
	}
void A::Init2() {}

#ifdef __SMP__
void A::InitAPs() {}		// A64_TODO: K::InitAP per DTB cpu node (the L4 board brings APs up itself today)
void A::Init2AP() {}
#endif

// kernel/x86/cexec.cpp: the dummy message queue KernMsgTest uses
void dummyMsg(TAny*);
TMessageQue DummyMsgQ(dummyMsg, NULL, NULL, 1);
void dummyMsg(TAny*) { DummyMsgQ.iMessage->Complete(KErrNone, ETrue); }
void A::Init3()
	{
	extern void Arm64_RamAbove4GCheck();
	Arm64_RamAbove4GCheck();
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
// (plan L9: the L8 stand-in EVariantHalSerialPoll is removed -- the serial console is ECOMM over the PL011, board/am_comm.cpp)
// plan L9: EVariantHalVariantInfo is the one UserHal::MachineInfo() requires ("must always be implemented!",
// us_exec.cpp) -- fntstore's CFontStore::ConstructL, i.e. FBSERV, leaves -5 without it (the x86 port's X4.19 finding,
// phorepoc-x86/ekern/xk_entry.cpp; same shape: the Syborg ASSP's machine UID, our clock values)
TInt A::VariantHal(TInt aFunction, TAny* a1, TAny*)
	{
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
	const TUint clockKHz = 2000000;					// A64_TODO: CNTFRQ-calibrated
	info.iRomVersion = Epoc::RomHeader().iVersion;
	info.iMachineUniqueId = TInt64(0x10005152) << 32;
	info.iLedCapabilities = 0;
	info.iProcessorClockInKHz = clockKHz;
	info.iSpeedFactor = clockKHz / 25;
	Kern::InfoCopy(*(TDes8*)a1, infoBuf);
	return KErrNone;
	}

// A64_TODO: the PL031 RTC (virt: 0x09010000, seconds since 1970) once the IO window maps it.
TInt A::SystemTimeInSecondsFrom2000(TInt& aTime) { aTime = 0; return KErrNone; }
TInt A::SetSystemTimeInSecondsFrom2000(TInt) { return KErrNone; }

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
