// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

/* board_smp.cpp -- Phorepoc AArch64 rung L4: the SMP board for the REAL 2010 nkernsmp (LP64).
 * PL011 console (with a spin lock), an FDT reader (GICv3 + the PSCI method), GICv3 (distributor once, one
 * redistributor + ICC per CPU, SGIs 0-15 and the CNTV PPI), PSCI CPU_ON for CPUs 1-3, the per-CPU 100 Hz generic
 * timer tick, the IRQ entry (nest count, EOI, the interrupt-exit reschedule), and the L4 proof: two worker
 * NThreads per CPU, a periodic NTimer completing through a DFC queue thread on CPU 1, and a TDfc added from CPU 2's
 * tick and run on CPU 1 (a cross-CPU wake = a reschedule SGI). Adapted from tools/phorepoc-x86/board_sched_smp.cpp
 * + kmain_smp.c (graph_add_ready, the NTimer/DFC demo), without the ring-3 parts.
 * Provenance:
 *   basis:   our board_sched_smp.cpp / kmain_smp.c; nkernsmp headers (2010, EPL-1.0); spec: GICv3 (IHI 0069),
 *            PSCI (DEN0022: CPU_ON = 0xC4000003, conduit from the DT "method"), Arm ARM (generic timer, MPIDR,
 *            TPIDR_EL1), devicetree spec v0.4, PL011 TRM
 *   derived: adapted (our own)
 *   not-read: Linux irq-gic-v3.c / psci.c / arm_arch_timer.c (GPL)
 */
#define __INCLUDE_NTHREADBASE_DEFINES__ 1
#include <e32def.h>
#include <nkern.h>
#include <nk_priv.h>

typedef unsigned long u64; typedef unsigned int u32; typedef unsigned char u8;
#define KVA_OFF 0xFFFFFF8000000000UL
#define PA2VA(p) ((u64)(p) + KVA_OFF)
#define NCPU 4
#define NWORK 2
#define STKW 2048

extern "C" TSubScheduler& SubScheduler();
extern "C" void __phore_board_trampoline(void);
extern "C" TAny* memclr(TAny*, unsigned int);
extern "C" void send_ipi(TUint32 aCpuId, TUint32 aVector);

/* ---- console ---- */
static volatile u32* const uart = (volatile u32*)PA2VA(0x09000000UL);
static volatile TUint64 gPrintLock;
extern "C" void kputs(const char* s)
	{
	for (; *s; s++) { if (*s == '\n') { while (uart[0x18/4] & (1<<5)) {} uart[0] = '\r'; } while (uart[0x18/4] & (1<<5)) {} uart[0] = (u32)*s; }
	}
extern "C" void kputdec(unsigned long long v) { char b[21]; int i = 20; b[i] = 0; do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v); kputs(b + i); }
static void kputhex(u64 v) { char b[19]; b[0]='0'; b[1]='x'; for (int i = 0; i < 16; i++) b[2+i] = "0123456789ABCDEF"[(v >> (60-4*i)) & 15]; b[18]=0; kputs(b); }
static TInt klock() { TInt s = NKern::DisableAllInterrupts(); while (__atomic_exchange_n(&gPrintLock, 1, __ATOMIC_ACQUIRE)) __asm__ __volatile__("yield"); return s; }
static void kunlock(TInt s) { __atomic_store_n(&gPrintLock, 0, __ATOMIC_RELEASE); NKern::RestoreInterrupts(s); }

/* ---- FDT ---- */
static u32 be32(const u8* p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static int streq(const char* a, const char* b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int prefixeq(const char* a, const char* pre) { while (*pre && *a == *pre) { a++; pre++; } return !*pre; }
/* First node whose "compatible" has an entry starting with `compat`: return property `prop` (value, length). */
static const u8* fdt_prop(const u8* fdt, const char* compat, const char* prop, u32* len)
	{
	if (be32(fdt) != 0xd00dfeed) return 0;
	const u8* p = fdt + be32(fdt + 8); const char* strs = (const char*)fdt + be32(fdt + 12);
	int match = 0; const u8* val = 0; u32 vlen = 0;
	for (;;)
		{
		u32 tok = be32(p); p += 4;
		if (tok == 1) { while (*p) p++; p = (const u8*)(((u64)p + 4) & ~3UL); match = 0; val = 0; }
		else if (tok == 2) { match = 0; val = 0; }
		else if (tok == 3)
			{
			u32 l = be32(p); const char* name = strs + be32(p + 4); const u8* v = p + 8;
			if (streq(name, "compatible"))
				for (u32 o = 0; o < l; ) { if (prefixeq((const char*)v + o, compat)) match = 1; while (o < l && v[o]) o++; o++; }
			if (streq(name, prop)) { val = v; vlen = l; }
			p = (const u8*)(((u64)(v + l) + 3) & ~3UL);
			if (match && val) { *len = vlen; return val; }
			}
		else if (tok == 4) {}
		else return 0;
		}
	}

/* ---- GICv3 ---- */
static volatile u8 *gicd, *gicr;
#define R32(b, o) (*(volatile u32*)((b) + (o)))
#define TIMER_INTID 27
static void gic_init_cpu(TInt cpu)
	{
	volatile u8* rd = gicr + (u64)cpu * 0x20000;             /* one 128 KB RD+SGI frame pair per CPU */
	R32(rd, 0x14) &= ~(1u << 1);
	while (R32(rd, 0x14) & (1u << 2)) {}
	volatile u8* sgi = rd + 0x10000;
	R32(sgi, 0x80) = 0xffffffffu;                             /* all SGIs/PPIs group 1 */
	for (int i = 0; i < 32; i++) *(volatile u8*)(sgi + 0x400 + i) = 0x80;
	R32(sgi, 0x100) = (1u << TIMER_INTID) | 0xffffu;          /* enable SGI 0-15 + the CNTV PPI */
	u64 v;
	__asm__ __volatile__("mrs %0, S3_0_C12_C12_5" : "=r"(v));
	__asm__ __volatile__("msr S3_0_C12_C12_5, %0; isb" : : "r"(v | 1));
	__asm__ __volatile__("msr S3_0_C4_C6_0, %0" : : "r"(0xffUL));
	__asm__ __volatile__("msr S3_0_C12_C12_7, %0; isb" : : "r"(1UL));
	}

/* ---- timer ---- */
static u64 gTval;
static void timer_arm() { __asm__ __volatile__("msr cntv_tval_el0, %0; msr cntv_ctl_el0, %1; isb" : : "r"(gTval), "r"(1UL)); }

/* ---- the L4 proof ---- */
static NThread gIdle[NCPU], gWork[NCPU][NWORK], gDfcThread;
static TUint64 gStack[NCPU][NWORK][STKW], gDfcStack[STKW];
static volatile TUint64 gRuns[NCPU][NWORK], gIters[NCPU][NWORK], gTicks[NCPU];
static volatile TInt gLast[NCPU];
static volatile TBool gDone;
static TDfcQue gDfcQ;
static void dfc_fn(TAny*);
static TDfc gDfc(dfc_fn, 0, &gDfcQ, 1);
static volatile TUint gDfcAdded, gDfcRun; static volatile TInt gDfcCpu = -1;
static void periodic_fn(TAny*);
static NTimer gPeriodic(periodic_fn, 0);
static volatile TUint gTimerFires; static volatile TInt gTimerCpu = -1;

static void dfc_fn(TAny*) { gDfcRun++; gDfcCpu = (TInt)SubScheduler().iCpuNum; }
static void periodic_fn(TAny*)
	{
	gTimerFires++; gTimerCpu = (TInt)SubScheduler().iCpuNum;
	gPeriodic.OneShot(10, ETrue);                             /* re-arm: periodic, DFC completion */
	}
static void dfc_thread(TAny*) { TDfcQue::ThreadFunction(&gDfcQ); }
static void worker(TAny* aArg)
	{
	TInt id = (TInt)(TIntPtr)aArg;
	for (;;)
		{
		TInt cpu = NKern::CurrentCpu();
		TInt me = cpu * NWORK + id;
		if (gLast[cpu] != me) { gLast[cpu] = me; gRuns[cpu][id]++; }
		gIters[cpu][id]++;
		}
	}

static void prime(NThread& t, TUint64* stk, TInt pri, void (*entry)(TAny*), TAny* arg)
	{
	t.iPriority = (TUint8)pri;
	t.iStackBase = (TLinAddr)stk;
	t.iStackSize = STKW * (TInt)sizeof(TUint64);
	TLinAddr sp = (((TLinAddr)stk + t.iStackSize) & ~(TLinAddr)0xF) - sizeof(SThreadStack);
	SThreadStack* f = (SThreadStack*)sp;
	memclr(f, sizeof(*f));
	f->iX19 = (TLinAddr)entry; f->iX20 = (TLinAddr)arg; f->iLr = (TLinAddr)__phore_board_trampoline;
	t.iSavedSP = sp;
	}

static void graph_add_ready(TSubScheduler& ss, NThread& t, TInt cpu, TInt pri, TBool initial)
	{
	NSchedulable& s = t;
	s.iParent = &s;
	t.iPriority = (TUint8)pri; t.iBasePri = (TUint8)pri; t.iNominalPri = (TUint8)pri;
	t.iReady = (TUint8)((cpu & NSchedulable::EReadyCpuMask) | NSchedulable::EReadyOffset);
	t.iCurrent = 0; t.iLastCpu = (TUint8)cpu; t.iActiveState = 1;
	t.iSuspended = 0; t.iSuspendCount = 0; t.iPauseCount = 0; t.iCpuChange = 0; t.iNewParent = 0; t.iCsFunction = 0;
	t.iTimeslice = 1; t.iTime = 1;
	t.i_NThread_Initial = initial ? TRUE : FALSE;
	t.iCpuAffinity = cpu;
	t.iLbLink.iNext = &t.iLbLink;
	ss.SSAddEntry(&s);
	}

extern "C" void __phore_thread_unlock(void)
	{
	TSubScheduler& ss = SubScheduler();
	TUint32 ipis = __atomic_exchange_n(&ss.iReschedIPIs, 0, __ATOMIC_SEQ_CST);
	if (ipis) send_resched_ipis(ipis);
	ss.iKernLockCount = 0;
	}

static void init_cpu(TInt cpu)
	{
	TSubScheduler& ss = TheSubSchedulers[cpu];
	u64 mpidr; __asm__ __volatile__("mrs %0, mpidr_el1" : "=r"(mpidr));
	ss.iCpuNum = cpu; ss.iCpuMask = 1u << cpu; ss.iScheduler = &TheScheduler;
	ss.iSSX.iCpuId = (TUint32)(mpidr & 0xff);
	ss.iSSX.iIrqNestCount = -1;
	ss.iInitialThread = &gIdle[cpu];
	ss.iKernLockCount = 0;
	SubSchedulerLookupTable[mpidr & 0xff] = &ss;
	__asm__ __volatile__("msr tpidr_el1, %0" : : "r"(&ss));    /* SubScheduler() from here on */
	__atomic_or_fetch(&TheScheduler.iThreadAcceptCpus, 1u << cpu, __ATOMIC_SEQ_CST);
	__atomic_or_fetch(&TheScheduler.iIpiAcceptCpus, 1u << cpu, __ATOMIC_SEQ_CST);
	TInt n = cpu + 1;
	TInt cur = TheScheduler.iNumCpus;
	while (cur < n && !__atomic_compare_exchange_n(&TheScheduler.iNumCpus, &cur, n, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {}
	graph_add_ready(ss, gIdle[cpu], cpu, 0, ETrue);
	gIdle[cpu].iCurrent = gIdle[cpu].iReady;
	ss.iCurrentThread = &gIdle[cpu];
	gLast[cpu] = -1;
	for (TInt i = 0; i < NWORK; i++)
		{
		prime(gWork[cpu][i], gStack[cpu][i], 10, worker, (TAny*)(TIntPtr)i);
		graph_add_ready(ss, gWork[cpu][i], cpu, 10, EFalse);
		}
	if (cpu == 1)
		{
		prime(gDfcThread, gDfcStack, 12, dfc_thread, 0);
		graph_add_ready(ss, gDfcThread, cpu, 12, EFalse);
		gDfcQ.iThread = &gDfcThread;
		}
	gic_init_cpu(cpu);
	}

static void report()
	{
	TBool ok = ETrue; TUint64 ipis = 0;
	TInt s = klock();
	kputs("  [L4] per CPU: worker runs (switch-ins) / reschedule SGIs taken\n");
	for (TInt c = 0; c < NCPU; c++)
		{
		TSubScheduler& ss = TheSubSchedulers[c];
		kputs("    cpu"); kputdec(c); kputs(": w0 runs "); kputdec(gRuns[c][0]); kputs(" w1 runs "); kputdec(gRuns[c][1]);
		kputs(", ticks "); kputdec(gTicks[c]); kputs(", resched SGIs "); kputdec(ss.iSSX.iIpiCount); kputs("\n");
		if (gRuns[c][0] < 5 || gRuns[c][1] < 5) ok = EFalse;
		ipis += ss.iSSX.iIpiCount;
		}
	kputs("  [L4] NTimer fires "); kputdec(gTimerFires); kputs(" (callback on cpu"); kputdec(gTimerCpu);
	kputs("), TDfc added on cpu2 "); kputdec(gDfcAdded); kputs(" ran "); kputdec(gDfcRun); kputs(" (on cpu"); kputdec(gDfcCpu); kputs(")\n");
	if (!ipis || gTimerFires < 5 || gDfcRun < 3) ok = EFalse;
	kputs(ok ? "L4 SMP PASS" : "L4 SMP FAIL"); kputs(": 4 CPUs, "); kputdec(ipis); kputs(" cross-CPU reschedule SGIs\n");
	kunlock(s);
	}

/* ---- IRQ entry (vectors.S) ---- */
extern "C" void irq_dispatch(void)
	{
	u64 iar;
	__asm__ __volatile__("mrs %0, S3_0_C12_C12_0" : "=r"(iar));
	u32 id = (u32)iar & 0xffffff;
	if (id >= 1020) return;
	TSubScheduler& ss = SubScheduler();
	++ss.iSSX.iIrqNestCount; ++ss.iSSX.iIrqCount;
	if (id == TIMER_INTID) timer_arm();
	__asm__ __volatile__("msr S3_0_C12_C12_1, %0; isb" : : "r"(iar));      /* EOI */
	if (id == RESCHED_IPI_VECTOR)
		++ss.iSSX.iIpiCount;                                   /* the neutral side already flagged the reschedule */
	else if (id == TIMER_INTID)
		{
		TInt cpu = ss.iCpuNum;
		gTicks[cpu]++;
		if (cpu == 0)
			{
			TheTimerQ.Tick();
			if (gTicks[0] == 400 && !gDone) { gDone = ETrue; report(); }
			}
		if (cpu == 2 && (gTicks[2] % 20) == 0 && gDfc.Add())  /* TDfc::Add from an ISR; it runs on cpu1 */
			gDfcAdded++;
		NThreadBase* cur = ss.iCurrentThread;
		if (cur) cur->iTime = 0;                               /* timeslice over: round-robin at this priority */
		ss.iRescheduleNeededFlag = TRUE;
		}
	--ss.iSSX.iIrqNestCount;
	if (ss.iKernLockCount == 0 && (ss.iRescheduleNeededFlag || ss.iDfcPendingFlag || ss.iExIDfcPendingFlag))
		{
		ss.iKernLockCount = 1;
		TScheduler::Reschedule();                              /* returns unlocked, IRQs masked, maybe much later */
		}
	/* The interrupt-exit tail of the x86 .cia: kick the CPUs this CPU owes a reschedule (a thread the IDFCs above
	   made ready on another CPU, e.g. the DFC queue thread on cpu1 woken by cpu2's TDfc::Add). */
	TSubScheduler& ss2 = SubScheduler();
	if (ss2.iKernLockCount == 0)
		{
		TUint32 ipis = __atomic_exchange_n(&ss2.iReschedIPIs, 0, __ATOMIC_SEQ_CST);
		if (ipis) send_resched_ipis(ipis);
		}
	}

extern "C" void exc_fatal(u64 kind, u64 esr, u64 elr, u64 far)
	{
	kputs("\nFATAL exception kind "); kputdec(kind); kputs(" ESR "); kputhex(esr); kputs(" ELR "); kputhex(elr);
	kputs(" FAR "); kputhex(far); kputs("\n");
	for (;;) __asm__ __volatile__("wfe");
	}

extern "C" char vectors_el1[];
extern "C" char secondary_entry[];
static volatile TInt gApUp;

extern "C" void ap_main(u64 cpu)
	{
	__asm__ __volatile__("msr vbar_el1, %0; isb" : : "r"(vectors_el1));
	init_cpu((TInt)cpu);
	TInt s = klock(); kputs("  cpu"); kputdec(cpu); kputs(" up (PSCI CPU_ON), GIC redistributor + timer on\n"); kunlock(s);
	__atomic_add_fetch(&gApUp, 1, __ATOMIC_SEQ_CST);
	timer_arm();
	__asm__ __volatile__("msr daifclr, #2");
	for (;;) __asm__ __volatile__("wfi");                      /* this CPU's idle thread */
	}

static u64 psci_call(TBool hvc, u64 fn, u64 a1, u64 a2, u64 a3)
	{
	register u64 x0 __asm__("x0") = fn; register u64 x1 __asm__("x1") = a1;
	register u64 x2 __asm__("x2") = a2; register u64 x3 __asm__("x3") = a3;
	if (hvc) __asm__ __volatile__("hvc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3) : "memory");
	else     __asm__ __volatile__("smc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3) : "memory");
	return x0;
	}

extern "C" void kmain_high(u64 dtb_pa, u64 entry_el)
	{
	extern void (*__init_array_start[])(void), (*__init_array_end[])(void);
	for (void (**c)(void) = __init_array_start; c < __init_array_end; c++) (*c)();
	kputs("\nBOOTSTRAP MMU ON (entered at EL"); kputdec(entry_el); kputs(")\n");
	__asm__ __volatile__("msr vbar_el1, %0; isb" : : "r"(vectors_el1));
	const u8* fdt = (const u8*)PA2VA(dtb_pa);
	u32 len = 0;
	const u8* reg = fdt_prop(fdt, "arm,gic-v3", "reg", &len);
	const u8* meth = fdt_prop(fdt, "arm,psci", "method", &len);
	if (!reg || !meth) { kputs("L4: no GICv3 or PSCI node in the DTB\n"); for (;;) {} }
	u64 dist = (u64)be32(reg) << 32 | be32(reg + 4), redist = (u64)be32(reg + 16) << 32 | be32(reg + 20);
	TBool hvc = streq((const char*)meth, "hvc");
	kputs("  DTB: GICD "); kputhex(dist); kputs(" GICR "); kputhex(redist); kputs(", PSCI method "); kputs((const char*)meth); kputs("\n");
	kputs("  sizes: TSubScheduler "); kputdec(sizeof(TSubScheduler)); kputs(", TScheduler "); kputdec(sizeof(TScheduler));
	kputs(", NThread "); kputdec(sizeof(NThread)); kputs(" bytes (LP64)\n");
	gicd = (volatile u8*)PA2VA(dist); gicr = (volatile u8*)PA2VA(redist);
	R32(gicd, 0x0) = (1 << 4) | (1 << 1) | 1;
	u64 frq; __asm__ __volatile__("mrs %0, cntfrq_el0" : "=r"(frq));
	gTval = frq / 100;
	init_cpu(0);
	NTimerQ::Init1(10000);                                   /* 10 ms nanokernel tick (microseconds) */
	NTimerQ::Init3(&gDfcQ);                                  /* the timer queue's DFC runs on gDfcQ (cpu1) */
	gPeriodic.OneShot(10, ETrue);
	for (u64 c = 1; c < NCPU; c++)
		{
		u64 r = psci_call(hvc, 0xC4000003UL, c, (u64)secondary_entry - KVA_OFF, c);
		if (r) { kputs("  PSCI CPU_ON cpu"); kputdec(c); kputs(" failed "); kputhex(r); kputs("\n"); }
		}
	while (gApUp < NCPU - 1) __asm__ __volatile__("yield");
	kputs("  [L4] all 4 CPUs up: 2 workers each (never yield) + a DFC queue thread on cpu1\n");
	timer_arm();
	__asm__ __volatile__("msr daifclr, #2");
	for (;;) __asm__ __volatile__("wfi");                      /* cpu0's idle thread */
	}

/* L3b's vectors.S routes the FP-access trap here. The SMP board keeps CPACR_EL1.FPEN open (no lazy switching yet,
   and the kernel is -mgeneral-regs-only), so a trap means FPEN was closed by mistake: reopen it. */
extern "C" void fpu_trap(void)
	{
	TUint64 v = 3u << 20;
	__asm__ __volatile__("msr cpacr_el1, %0; isb" : : "r"(v));
	}
