// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0
//
// am_idle.cpp -- idle tick suppression for a headless image (recipes/kernel.sh TICKLESS), through the nanokernel's idle
// hook (NKern::CpuIdleHandler), without the interrupt controller: any board can use it. A board that brings its own idle
// handler keeps it (Arm64StartTickless leaves an installed handler alone).
//
// CPU 0's generic physical timer is the system tick, compare value CVAL += TheTickReload each millisecond (aboot.cpp);
// the other CPUs have no periodic interrupt. When CPU 0 goes idle and every other CPU sleeps in this handler, CPU 0 asks
// NTimerQ::IdleTime() for the number of empty ticks and moves CVAL to the first one with work. After the wake-up it runs
// the ticks that went by and leaves the last of them to the tick interrupt itself: CVAL is put on that tick's time, which
// lies in the past, so the interrupt is pending and re-arms on the old phase. CNTPCT never stops, so no time is lost.
//
// Another CPU can wake first and start a timer relative to the standing millisecond count. So a CPU that leaves its sleep
// while the tick is suppressed wakes CPU 0 and waits until it has caught up. The two sides cannot miss each other: CPU 0
// raises Suppressed and then reads Asleep, the other CPU clears its Asleep and then reads Suppressed.
// Provenance: basis: the x86-64 port's X64_IdleTickStop / Cpu0WakeTicks (Phorepoc's), NTimerQ::IdleTime (2010 nk_timer.cpp).
#include <nk_priv.h>
#include <nk_plat.h>

extern "C" TUint32 TheTickReload;				// aboot.cpp Arm64_StartTick: the counter's ticks per millisecond
extern "C" void send_resched_ipis(TUint32 aMask);

static volatile TUint32 Asleep;					// CPUs waiting for an interrupt in this handler
static volatile TUint32 Suppressed;				// CPU 0's tick is moved
const TInt KMinIdleTicks = 2;
const TInt KMaxIdleTicks = 1000;

static inline TUint64 CntPct() { TUint64 v; __asm__ __volatile__("isb; mrs %0, cntpct_el0" : "=r"(v) : : "memory"); return v; }
static inline TUint64 CntpCval() { TUint64 v; __asm__ __volatile__("mrs %0, cntp_cval_el0" : "=r"(v)); return v; }
static inline void SetCntpCval(TUint64 v) { __asm__ __volatile__("msr cntp_cval_el0, %0; isb" : : "r"(v) : "memory"); }
static inline void Wfi() { __asm__ __volatile__("dsb sy; wfi" : : : "memory"); }

static void IdleCpu0(TSubScheduler& aSS)
	{
	const TUint32 others = ((1u << TheScheduler.iNumCpus) - 1) & ~1u;
	TInt n = NTimerQ::IdleTime();				// ticks before the first one with work (may be pessimistic)
	if (n > KMaxIdleTicks)
		n = KMaxIdleTicks;
	const TUint64 t0 = CntpCval();				// the next tick
	const TUint64 reload = TheTickReload;
	if (n < KMinIdleTicks || CntPct() >= t0)
		{ Wfi(); return; }
	__atomic_store_n(&Suppressed, 1, __ATOMIC_SEQ_CST);
	if ((__atomic_load_n(&Asleep, __ATOMIC_SEQ_CST) & others) != others)
		{	// another CPU is awake: the tick goes on for it
		__atomic_store_n(&Suppressed, 0, __ATOMIC_SEQ_CST);
		Wfi();
		return;
		}
	SetCntpCval(t0 + (TUint64)n * reload);
	Wfi();
	const TUint64 now = CntPct();
	const TUint64 due = now >= t0 ? (now - t0) / reload + 1 : 0;	// ticks whose time has come
	SetCntpCval(due ? t0 + (due - 1) * reload : t0);
	if (due > 1)
		{
		++aSS.iSSX.iIrqNestCount;				// as the tick interrupt: timers run and DFCs are queued from an ISR
		for (TUint64 i = 1; i < due; ++i)
			TheTimerQ.Tick();
		--aSS.iSSX.iIrqNestCount;				// a DFC queued here runs at the end of the pending tick interrupt
		}
	__atomic_store_n(&Suppressed, 0, __ATOMIC_SEQ_CST);
	}

static void IdleHandler(TAny*, TUint32 aStage, volatile TAny*)		// interrupts off on entry and exit
	{
	if (aStage & SCpuIdleHandler::EPostamble)
		return;
	TSubScheduler& ss = SubScheduler();
	if (ss.iCpuNum == 0)
		{ IdleCpu0(ss); return; }
	__atomic_or_fetch(&Asleep, ss.iCpuMask, __ATOMIC_SEQ_CST);
	Wfi();
	__atomic_and_fetch(&Asleep, ~ss.iCpuMask, __ATOMIC_SEQ_CST);
	if (__atomic_load_n(&Suppressed, __ATOMIC_SEQ_CST))
		{
		send_resched_ipis(1u);
		while (__atomic_load_n(&Suppressed, __ATOMIC_SEQ_CST))
			__asm__ __volatile__("yield");
		}
	}

// The other CPUs run already (the drivers start after them) and may be waiting in the default idle path, where they do not
// count as asleep here -- for good, on a quiet machine. Each is woken once and comes back through the handler. The interrupt
// ends its wait even when it is sent between its look at iHandler and its wfi: interrupts are masked there, it stays pending.
void Arm64StartTickless()						// am_headless.cpp
	{
	SCpuIdleHandler* h = NKern::CpuIdleHandler();
	if (h->iHandler)
		return;
	h->iHandler = IdleHandler;
	__asm__ __volatile__("dsb ish" : : : "memory");
	const TInt irq = NKern::DisableAllInterrupts();
	const TUint32 others = ((1u << TheScheduler.iNumCpus) - 1) & ~SubScheduler().iCpuMask;
	if (others)
		send_resched_ipis(others);
	NKern::RestoreInterrupts(irq);
	}
