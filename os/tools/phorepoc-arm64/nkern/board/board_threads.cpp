// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

/* board_threads.cpp -- Phorepoc AArch64 rung L3: two REAL EKA2 NThreads (2010 neutral nkern, LP64) that never
 * yield, preempted on the generic-timer tick through the real TScheduler (RotateReadyList + Reschedule).
 * Adapted from tools/phorepoc-x86/board_sched.cpp (timer_tick, make_thread), minus the ring-3/FPU parts.
 * Provenance: basis: our board_sched.cpp; nkern.h / nk_priv.h (2010, EPL-1.0). derived: adapted (our own).
 *   not-read: n/a. */
#define __INCLUDE_NTHREADBASE_DEFINES__ 1
#include <e32def.h>
#include <nkern.h>
#include <nk_priv.h>

extern "C" void kputs(const char*);
extern "C" TAny* memclr(TAny*, unsigned int);
extern "C" void kputdec(unsigned long long);
extern "C" void __phore_board_trampoline(void);

static NThread thrIdle, thrA, thrB, thrC, thrD;
static TUint64 stackA[2048], stackB[2048], stackC[2048], stackD[2048];

/* ---- L3b: lazy FP. CPACR_EL1.FPEN traps FP/SIMD use; the trap (vectors.S sync_el1h, EC 0x07) saves the previous
   owner's V0-V31 + FPCR/FPSR into its NThread::iCoprocessorState and loads the current thread's. A switch to a
   thread that is not the owner turns the trap back on. ---- */
extern "C" void fp_save(TUint64*);
extern "C" void fp_restore(const TUint64*);
extern "C" void fp_worker(TInt, volatile TUint64*, volatile TUint64*);
static NThread* gFpOwner;
static volatile TUint64 gFpTraps, gFpSwaps, gFpIters[2], gFpErrs[2];
static inline void fpen(TBool on)
	{ TUint64 v = on ? (3u << 20) : 0; __asm__ __volatile__("msr cpacr_el1, %0; isb" : : "r"(v)); }
extern "C" void board_fpu_switch(NThreadBase* aNext) { fpen((NThread*)aNext == gFpOwner); }
extern "C" void fpu_trap(void)
	{
	NThread* cur = (NThread*)TheScheduler.iCurrentThread;
	fpen(ETrue);
	gFpTraps++;
	if (gFpOwner != cur)
		{
		if (gFpOwner) { fp_save(gFpOwner->iCoprocessorState); gFpSwaps++; }
		fp_restore(cur->iCoprocessorState);         // a new thread's area is zero: V = 0, FPCR/FPSR = 0
		gFpOwner = cur;
		}
	}
static void fp_entry(TAny* aArg)
	{ TInt id = (TInt)(TIntPtr)aArg; fp_worker(id, &gFpIters[id], &gFpErrs[id]); }
static volatile TUint64 gTicks;
static volatile TUint64 gIters[2], gRuns[2];
static volatile TInt gLast = -1;
static volatile TBool gDone;

static void worker(TAny* aArg)
	{
	TInt me = (TInt)(TIntPtr)aArg;
	for (;;)
		{
		if (gLast != me) { gLast = me; gRuns[me]++; }   // a new run of this thread = it was switched back in
		gIters[me]++;
		}
	}

static void make_thread(NThread& t, TUint64* stk, TInt words, TInt pri, TInt slice, void (*entry)(TAny*), TAny* arg)
	{
	t.iPriority = (TUint8)pri;
	t.iStackBase = (TLinAddr)stk;
	t.iStackSize = words * (TInt)sizeof(TUint64);
	t.iTimeslice = slice;
	t.iTime = slice;
	t.iSuspendCount = 0;
	t.iNState = NThreadBase::EReady;
	TLinAddr sp = (((TLinAddr)stk + t.iStackSize) & ~(TLinAddr)0xF) - sizeof(SThreadStack);
	SThreadStack* f = (SThreadStack*)sp;
	memclr(f, sizeof(*f));
	f->iX19 = (TLinAddr)entry;
	f->iX20 = (TLinAddr)arg;
	f->iLr = (TLinAddr)__phore_board_trampoline;
	t.iSavedSP = sp;
	TheScheduler.Add(&t);
	}

extern "C" void board_threads_setup(void)
	{
	thrIdle.iPriority = 1; thrIdle.iTimeslice = 1; thrIdle.iTime = 1;
	thrIdle.iNState = NThreadBase::EReady; thrIdle.iSuspendCount = 0;
	TheScheduler.iCurrentThread = &thrIdle;
	TheScheduler.iKernCSLocked = 0;
	TheScheduler.Add(&thrIdle);
	make_thread(thrA, stackA, 2048, 10, 2, worker, (TAny*)0);
	make_thread(thrB, stackB, 2048, 10, 2, worker, (TAny*)1);
	make_thread(thrC, stackC, 2048, 10, 2, fp_entry, (TAny*)0);
	make_thread(thrD, stackD, 2048, 10, 2, fp_entry, (TAny*)1);
	fpen(EFalse);                                   // L3b: from here on FP use traps (lazy switching)
	kputs("  [L3b] FP threads C, D (priority 10): all 32 V registers + FPCR hold a per-thread pattern, lazy FP\n");
	kputs("  [L3] idle + threads A, B (priority 10, 2-tick timeslices, busy loops that never yield)\n");
	}

static void resched_if_needed()
	{
	while (TheScheduler.iKernCSLocked == 0 && TheScheduler.iRescheduleNeededFlag)
		{
		TheScheduler.iKernCSLocked = 1;
		TScheduler::Reschedule();
		}
	}

/* From irq_dispatch, IRQs masked, GIC already EOI'd. */
extern "C" void timer_tick(void)
	{
	gTicks++;
	if (gTicks == 300 && !gDone)
		{
		gDone = ETrue;
		TBool ok = gRuns[0] >= 10 && gRuns[1] >= 10 && gIters[0] && gIters[1];
		TBool fok = gFpErrs[0] == 0 && gFpErrs[1] == 0 && gFpIters[0] && gFpIters[1] && gFpSwaps >= 10;
		kputs(fok ? "L3b LAZY FP PASS: " : "L3b LAZY FP FAIL: ");
		kputs("FP traps "); kputdec(gFpTraps); kputs(", owner swaps "); kputdec(gFpSwaps);
		kputs(", C checks "); kputdec(gFpIters[0]); kputs(" errors "); kputdec(gFpErrs[0]);
		kputs(", D checks "); kputdec(gFpIters[1]); kputs(" errors "); kputdec(gFpErrs[1]); kputs("\n");
		kputs(ok ? "L3 PREEMPT PASS: " : "L3 PREEMPT FAIL: ");
		kputs("ticks "); kputdec(gTicks);
		kputs(", A runs "); kputdec(gRuns[0]); kputs(" iters "); kputdec(gIters[0]);
		kputs(", B runs "); kputdec(gRuns[1]); kputs(" iters "); kputdec(gIters[1]); kputs("\n");
		}
	NThreadBase* cur = TheScheduler.iCurrentThread;
	NThreadBase* top = (NThreadBase*)TheScheduler.First();
	if (top && top != cur && top->iPriority > cur->iPriority)
		RescheduleNeeded();
	else if (cur->iTime > 0 && --cur->iTime == 0)
		{
		cur->iTime = cur->iTimeslice > 0 ? cur->iTimeslice : 1;
		TheScheduler.RotateReadyList(cur->iPriority);
		RescheduleNeeded();
		}
	resched_if_needed();
	}
