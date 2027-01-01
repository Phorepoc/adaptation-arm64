// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later
// aboot.cpp -- Phorepoc AArch64 (LP64): the ekern board for a generic arm64 board = the bootstrap hand-off to EKA2 + the
// minimal board services the kernel needs (console, GICv3, generic-timer tick, IRQ entry, fatal exceptions).
// Replaces the nanokernel test main (nkern/board/board_smp.cpp) in the ekern image.
//
// Runs once from the bootstrap (bootstrap/boot.S -> kmain_high) in the high half with the bootstrap's 1 GB
// blocks (K+0 = PA 0..1 GB device, K+1 GB = PA 1..2 GB normal). It leaves the machine as EKA2's kernel entry
// expects (the contract of kernel/x86/bootmain.asm steps 3-5, done in C++ the way our amd64 xboot.cpp does it):
//   - the kernel address space in the ekern/mm/mmboot.h layout: the kernel page directory (PageDirectory(
//     KNumOsAsids), 4 x 4 KB L2 tables = the 4 GB kernel window) hung off a new TTBR1 L1 table, page tables mapped
//     contiguously at KPageTableBase through PT0, everything mapped with 4 KB pages (the kernel inventories RAM
//     by WALKING these tables, Mmu::Init2Common);
//   - super page + CPU pages (RAM/ROM bank lists), page-table-info page, page-array segment, KPageInfoMap + the
//     SPageInfo array, kernel data/initial stack/initial heap at KKernelDataBase;
//   - a ROM header (v64 layout, LP64) + image records: the primary (ekern), the folded variant, one no-op
//     extension, an empty root directory -- written by this file (Phorepoc);
// then switches TTBR1, moves to the initial thread stack and calls KernelMain().
// Provenance: basis: our the x86 port + xk_entry.cpp (_E32Startup), kernel/x86/k_entry.cpp
//   (EPL-1.0: PP::InitSuperPageFromRom before KernelMain); Arm ARM the LP64 layout (VMSAv8-64), GICv3 spec (IHI 0069), the
//   devicetree spec (FDT format). derived: adapted (Phorepoc). not-read: Linux, U-Boot, TF-A (GPL / not consulted).
#define __INCLUDE_NTHREADBASE_DEFINES__ 1
#include <memmodel.h>
#include <e32rom.h>
#include <kernel/kernboot.h>
#include <mmboot.h>
#include <assp.h>		// Interrupt (device SPIs)

typedef unsigned long u64; typedef unsigned int u32; typedef unsigned char u8;
#define KVA_OFF 0xFFFFFF8000000000UL
#define PA2VA(p) ((u64)(p) + KVA_OFF)

extern "C" TSubScheduler& SubScheduler();
extern "C" void send_ipi(TUint32 aCpuId, TUint32 aVector);
extern "C" void KernelMain();
extern "C" TInt Arm64VariantEntry(TInt);
extern "C" TInt Arm64ExtensionEntry(TInt);
extern "C" TInt Arm64ExStartEntry(TInt);		// xa_variant.cpp: exstart.cpp KernelModuleEntry (renamed at link, the kernel recipe)
extern "C" const TUint8 _binary_hello_exe_start[] __attribute__((weak)), _binary_hello_exe_end[] __attribute__((weak));
extern "C" const TUint8 _binary_second_exe_start[] __attribute__((weak)), _binary_second_exe_end[] __attribute__((weak));	// l8srv.exe
extern "C" const TUint8 _binary_euser_dll_start[] __attribute__((weak)), _binary_euser_dll_end[] __attribute__((weak));	// euser.dll (the kernel recipe)	// the hello P64Image (objcopy -I binary; the kernel recipe only)
#include "p64loader.h"		// kernel-lp64 os/kernel/lp64
#include "psci.h"			// the PSCI conduit (gPsciConduit: the board's, below; the device tree's in kmain_high)
extern "C" char _start[], _end[], vectors_el1[];

/* ---- the board: PHE_ABOOT_BOARD names its header (-I its folder; the board layer provides it). It
   supplies kputc, BoardPrintEnter/Leave, Flush, EarlyFlush, BoardSafeReset, BoardStartTick, BoardTickEarly/Note/Late,
   BoardEarlyInit, BoardPlatform (RAM + GIC bases), KBoardMaps (its devices), BoardOnKernelTables, BoardEnterKernel;
   optionally ap_main (BOARD_HAS_AP_MAIN), BoardTickAp(TSubScheduler&) (BOARD_HAS_TICK_AP: called from every tick of
   CPUs 1..3) and BOARD_ROM_LIST_MAX. ---- */
static volatile TUint64 gPrintLock;
static volatile TUint32 gPrintDropped;	// lines an interrupts-off caller dropped (kputs: the print lock stayed held)
static volatile u64 gTicks;
static volatile u64 gTickPc[4], gTickLr[4], gTickThread[4];	// each CPU's interrupted pc / lr / thread at its last tick
static u64 gPdPhysDbg;
static volatile u8 *gicd, *gicr, *gicc;
typedef TUint64 TEntry;
struct SBoardMap { u64 iVa, iPa, iSize; TUint iNormal; };	// iNormal: kernel RAM (else device memory)
extern "C" void kputs(const char* s);
static void kputdec(u64 v); static void kputhex(u64 v); static void Trace(const char* aWhat, u64 aVal);
static void Die(const char* aWhy);
static u64 be64(const u8* p);
static const u8* fdt_find(const u8* fdt, const char* aNode, const char* aCompat, const char* aProp, u32* aLen);
#define PHE_STR2(x) #x
#define PHE_STR(x) PHE_STR2(x)
#ifdef PHE_ABOOT_BOARD
#define ARM64_AP_WATCH_MS 100		// CPU 1's watch tick (the board's BoardTickAp), see the tick model below
#include PHE_STR(PHE_ABOOT_BOARD)
#else
#error "PHE_ABOOT_BOARD: the board layer names its board header (see the README)"
#endif
#ifdef BOARD_PSCI_CONDUIT
extern "C" { volatile TUint32 gPsciConduit = BOARD_PSCI_CONDUIT; }	// from the first instruction (an early reset)
#else
extern "C" { volatile TUint32 gPsciConduit; }
#endif
static void EarlyFlushLine();
// the CPU (1 + MPIDR Aff0) that took a fatal exception owns the console from then on: exc_fatal clears gPrintLock
// (the fault may have hit inside kputs), so without this every other CPU's output interleaved with the fatal report
// character by character (2026-12-01: the ELR of a WLAN-scan abort was unreadable). Any other CPU parks here.
static volatile TUint32 gFatalOwner;
static inline TUint32 ThisCpuTag() { u64 m; __asm__ __volatile__("mrs %0, mpidr_el1" : "=r"(m)); return (TUint32)(m & 0xff) + 1; }
static void ParkIfNotFatalOwner()
	{
	const TUint32 o = __atomic_load_n(&gFatalOwner, __ATOMIC_ACQUIRE);
	if (o && o != ThisCpuTag())
		for (;;) __asm__ __volatile__("msr daifset, #3; wfe");
	}
extern "C" void kputs(const char* s)
	{
	TUint64 d; __asm__ __volatile__("mrs %0, daif; msr daifset, #2" : "=r"(d));
	ParkIfNotFatalOwner();
	// A caller that already had interrupts masked (an ISR -- CPU 0's tick prints [spin] / [busy] / the tick lines -- or
	// a spin-lock holder) waits a BOUNDED time (~4 ms at the 24 MHz counter) and drops its line when the lock stays held:
	// CPU 0's tick ISR spinning here with interrupts off stopped the tick for good 2 s into slot B boots (boots 4507,
	// 4522, 4643, 4653: "[wdog64] CPU 0's tick stopped ... tick stage 1"), and the trial watchdog reset the phone.
	// A thread with interrupts on waits as before (it cannot stop the tick).
	const TBool bounded = (d & (1u << 7)) != 0;
	u64 t0 = 0;
	if (bounded) __asm__ __volatile__("isb; mrs %0, cntpct_el0" : "=r"(t0));
	while (__atomic_exchange_n(&gPrintLock, 1, __ATOMIC_ACQUIRE))	// test-and-test-and-set, as TSpinLock (an exchange
		while (__atomic_load_n(&gPrintLock, __ATOMIC_RELAXED))		// loop starves LL/SC atomics in the lock's cache line)
			{
			ParkIfNotFatalOwner();
			if (bounded)
				{
				u64 t; __asm__ __volatile__("isb; mrs %0, cntpct_el0" : "=r"(t));
				if (t - t0 > 96000)
					{
					__atomic_add_fetch(&gPrintDropped, 1, __ATOMIC_RELAXED);
					__asm__ __volatile__("msr daif, %0" : : "r"(d));
					return;
					}
				}
			}
	BoardPrintEnter(s, (u64)__builtin_return_address(0));
	TBool nl = FALSE;
	for (; *s; s++) { if (*s == '\n') { kputc('\r'); nl = TRUE; } kputc(*s); }
	BoardPrintLeave();
	__atomic_store_n(&gPrintLock, 0, __ATOMIC_RELEASE);
	__asm__ __volatile__("msr daif, %0" : : "r"(d));
	if (nl) EarlyFlushLine();
	}
static void kputdec(u64 v) { char b[21]; int i = 20; b[i] = 0; do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v); kputs(b + i); }
static void kputhex(u64 v) { char b[19]; b[0]='0'; b[1]='x'; for (int i = 0; i < 16; i++) b[2+i] = "0123456789ABCDEF"[(v >> (60-4*i)) & 15]; b[18]=0; kputs(b); }
static void Trace(const char* aWhat, u64 aVal) { kputs("  [aboot] "); kputs(aWhat); kputs(" = "); kputhex(aVal); kputs("\n"); }
static void EarlyFlushLine() { EarlyFlush(); }
static void Die(const char* aWhy) { kputs("  [aboot] FATAL: "); kputs(aWhy); kputs("\n"); Flush(); BoardSafeReset(); for (;;) __asm__ __volatile__("wfe"); }

/* ---- FDT ---- */
static u32 be32(const u8* p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u64 be64(const u8* p) { return (u64)be32(p) << 32 | be32(p + 4); }
static int streq(const char* a, const char* b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int prefixeq(const char* a, const char* pre) { while (*pre && *a == *pre) { a++; pre++; } return !*pre; }
// a property of the first node whose name starts with aNode (aNode != 0) or whose "compatible" starts with aCompat
static const u8* fdt_find(const u8* fdt, const char* aNode, const char* aCompat, const char* aProp, u32* aLen)
	{
	if (be32(fdt) != 0xd00dfeed) return 0;
	const u8* p = fdt + be32(fdt + 8); const char* strs = (const char*)fdt + be32(fdt + 12);
	int match = 0; const u8* val = 0; u32 vlen = 0;
	for (;;)
		{
		u32 tok = be32(p); p += 4;
		if (tok == 1)
			{
			match = aNode && prefixeq((const char*)p, aNode); val = 0;
			while (*p) p++;
			p = (const u8*)(((u64)p + 4) & ~3UL);
			}
		else if (tok == 2) { match = 0; val = 0; }
		else if (tok == 3)
			{
			u32 l = be32(p); const char* name = strs + be32(p + 4); const u8* v = p + 8;
			if (aCompat && streq(name, "compatible"))
				for (u32 o = 0; o < l; ) { if (prefixeq((const char*)v + o, aCompat)) match = 1; while (o < l && v[o]) o++; o++; }
			if (streq(name, aProp)) { val = v; vlen = l; }
			p = (const u8*)(((u64)(v + l) + 3) & ~3UL);
			if (match && val) { *aLen = vlen; return val; }
			}
		else if (tok == 4) {}
		else return 0;
		}
	}

/* ---- GICv3 + the generic timer tick ---- */
#define R32(b, o) (*(volatile u32*)((b) + (o)))
/* The 2010 nkernsmp timer model (2026-12-01; until then every CPU's CNTV was a periodic 1 ms tick that also ended the
 * running thread's timeslice -- 1 ms slices, and no CPU could sleep through an idle period):
 *   CNTP (PPI 30) of CPU 0 = the system tick: NTimerQ, gTicks, the board's tick hooks; compare value on a fixed phase
 *     (CVAL += reload, a 32-bit board's periodic tick on the generic timer), so tick suppression can move it and back.
 *   CNTV (PPI 27) of every CPU = the 2010 per-CPU local timer: a one-shot timeslice timer, loaded with the incoming
 *     thread's iTime by TSubScheduler::UpdateThreadTimes and read back by SaveTimesliceTimer (arm64s_ncsched.cpp).
 *   CNTP of CPU 1 (BOARD_HAS_TICK_AP only) = a 100 ms watch tick for the board's CPU-0-stall reporter. */
#define TIMESLICE_INTID 27
#define SYSTICK_INTID 30
static u64 gTval;
extern "C" { TUint32 TheTickReload; }	// CNTFRQ / 1000: the system tick's compare increment (a board's tick suppression)
static void systick_start()
	{
	u64 now; __asm__ __volatile__("isb; mrs %0, cntpct_el0" : "=r"(now));
	__asm__ __volatile__("msr cntp_cval_el0, %0; msr cntp_ctl_el0, %1; isb" : : "r"(now + gTval), "r"(1UL));
	}
// from the compare value itself, never a copy: a board's tick suppression moves CVAL over idle ticks and puts it back
// on the phase
static void systick_rearm()
	{
	u64 cval; __asm__ __volatile__("mrs %0, cntp_cval_el0" : "=r"(cval));
	__asm__ __volatile__("msr cntp_cval_el0, %0; isb" : : "r"(cval + gTval));
	}
static void watch_arm()
	{
	__asm__ __volatile__("msr cntp_tval_el0, %0; msr cntp_ctl_el0, %1; isb" : : "r"(gTval * ARM64_AP_WATCH_MS), "r"(1UL));
	}
static void slice_off() { __asm__ __volatile__("msr cntv_ctl_el0, %0; isb" : : "r"(0UL)); }
#ifdef PHE_GICV2
// GICv2 (GIC-400): the distributor + CPU interface at the board's addresses (BoardPlatform)
static void gic_init_cpu(TInt)
	{
	R32(gicd, 0x100) = (1u << TIMESLICE_INTID) | (1u << SYSTICK_INTID) | 0xffffu;	// GICD_ISENABLER0 (banked): SGIs, CNTV, CNTP
	for (int i = 0; i < 32; i++) *(volatile u8*)(gicd + 0x400 + i) = 0x80;
	R32(gicc, 0x04) = 0xff;										// GICC_PMR
	R32(gicc, 0x00) = 1;										// GICC_CTLR
	}
extern "C" void board_sgi(TUint32 aCpuId, TUint32 aVector)
	{
	__asm__ __volatile__("dsb ishst" : : : "memory");
	R32(gicd, 0xF00) = ((1u << (aCpuId & 7)) << 16) | (aVector & 0xf);	// GICD_SGIR
	}
#else
static void gic_init_cpu(TInt cpu)
	{
	volatile u8* rd = gicr + (u64)cpu * 0x20000;
	R32(rd, 0x14) &= ~(1u << 1);
	while (R32(rd, 0x14) & (1u << 2)) {}
	volatile u8* sgi = rd + 0x10000;
	R32(sgi, 0x80) = 0xffffffffu;
	for (int i = 0; i < 32; i++) *(volatile u8*)(sgi + 0x400 + i) = 0x80;
	R32(sgi, 0x100) = (1u << TIMESLICE_INTID) | (1u << SYSTICK_INTID) | 0xffffu;
	u64 v;
	__asm__ __volatile__("mrs %0, S3_0_C12_C12_5" : "=r"(v));
	__asm__ __volatile__("msr S3_0_C12_C12_5, %0; isb" : : "r"(v | 1));
	__asm__ __volatile__("msr S3_0_C4_C6_0, %0" : : "r"(0xffUL));
	__asm__ __volatile__("msr S3_0_C12_C12_7, %0; isb" : : "r"(1UL));
	}
#endif
// the virtual machine back end (hyp/hv_arm64.cpp): a private interrupt on or off on this CPU, and where the interrupt
// controller's virtualization extensions are (a board header with a GICv2 that has them defines BOARD_GICH_PA and
// BOARD_GICV_PA and maps GICH in KBoardMaps)
extern "C" void Arm64PpiEnable(TInt aIntId, TBool aOn)
	{
#ifdef PHE_GICV2
	R32(gicd, aOn ? 0x100 : 0x180) = 1u << aIntId;			// GICD_ISENABLER0 / ICENABLER0 (banked)
#endif
	__asm__ __volatile__("dsb sy" : : : "memory");
	}
extern "C" TBool Arm64GicVirt(TLinAddr& aGich, TPhysAddr& aGicv)
	{
#ifdef BOARD_GICH_PA
	aGich = PA2VA(BOARD_GICH_PA); aGicv = BOARD_GICV_PA;
	return TRUE;
#else
	return FALSE;
#endif
	}
// xa_variant.cpp A::Init1 -> here, after NTimerQ::Init1: the tick starts; IRQs stay masked until the kernel opens them
extern "C" void Arm64_StartTick(TInt aPeriodUs)
	{
	u64 frq; __asm__ __volatile__("mrs %0, cntfrq_el0" : "=r"(frq));
	gTval = frq * (u64)aPeriodUs / 1000000u;
	TheTickReload = (TUint32)gTval;
#ifdef PHE_GICV2
	R32(gicd, 0x0) = 1;
#else
	R32(gicd, 0x0) = (1 << 4) | (1 << 1) | 1;
#endif
	gic_init_cpu(0);
	slice_off();
	systick_start();
	kputs("[aboot] A::Init1: GICv3 + generic timer, tick "); kputdec((u64)aPeriodUs); kputs(" us\n");
	// SoP64 rung S1 (docs: sop64.md): can EL0 run AArch32 code? ID_AA64PFR0_EL1.EL0 [3:0] = 1 AArch64 only, 2 also AArch32
	u64 pfr0;
	__asm__ __volatile__("mrs %0, id_aa64pfr0_el1" : "=r"(pfr0));
	kputs("[aboot] SoP64: EL0 "); kputs((pfr0 & 0xF) == 2 ? "AArch64 + AArch32" : "AArch64 only");
	kputs(", ID_AA64PFR0_EL1 "); kputhex(pfr0); kputs("\n");
	BoardStartTick();
	}

extern "C" void __phore_thread_unlock(void)
	{
	TSubScheduler& ss = SubScheduler();
	TUint32 ipis = __atomic_exchange_n(&ss.iReschedIPIs, 0, __ATOMIC_SEQ_CST);
	if (ipis) send_resched_ipis(ipis);
	ss.iKernLockCount = 0;
	}
// an application processor's tick (A::Init2AP, on that CPU once its subscheduler is live): its own generic timer
extern "C" void generic_ipi_isr(TSubScheduler* aS);
extern "C" void Arm64_StartTickAP()
	{	// an AP: no system tick; its timeslice timer starts off (the null thread does not timeslice)
	slice_off();
#ifdef BOARD_HAS_TICK_AP
	if (SubScheduler().iCpuNum == 1)
		watch_arm();
#endif
	}

/* ---- device interrupts (GICv3 SPIs): the kernel's Interrupt class (ekern/kernel/assp.h). anId = the GIC INTID
 * (a board's device interrupts). SPIs are routed to CPU 0, group 1, priority 0x80. Added for
 * a board block device. */
const TInt KSpiCount = 256;
static SInterruptHandler SpiHandlers[KSpiCount];
static TBool SpiOk(TInt aId) { return aId >= 32 && aId < 32 + KSpiCount; }
EXPORT_C TInt Interrupt::Bind(TInt anId, TIsr anIsr, TAny* aPtr)
	{
	if (!SpiOk(anId)) return KErrArgument;
	SInterruptHandler& h = SpiHandlers[anId - 32];
	if (h.iIsr) return KErrInUse;
	h.iPtr = aPtr; h.iIsr = anIsr;
	return KErrNone;
	}
EXPORT_C TInt Interrupt::Unbind(TInt anId)
	{
	if (!SpiOk(anId)) return KErrArgument;
	Interrupt::Disable(anId);
	SpiHandlers[anId - 32].iIsr = NULL;
	return KErrNone;
	}
EXPORT_C TInt Interrupt::Enable(TInt anId)
	{
	if (!SpiOk(anId)) return KErrArgument;
#ifdef PHE_GICV2
	*(volatile u8*)(gicd + 0x800 + anId) = 1;				// GICD_ITARGETSR: CPU 0
	*(volatile u8*)(gicd + 0x400 + anId) = 0x80;
#else
	*(volatile u64*)(gicd + 0x6000 + 8 * anId) = 0;			// GICD_IROUTER: affinity 0.0.0.0 (CPU 0)
	*(volatile u8*)(gicd + 0x400 + anId) = 0x80;			// GICD_IPRIORITYR
	R32(gicd, 0x80 + 4 * (anId / 32)) |= 1u << (anId % 32);	// GICD_IGROUPR: group 1
#endif
	R32(gicd, 0x100 + 4 * (anId / 32)) = 1u << (anId % 32);	// GICD_ISENABLER
	return KErrNone;
	}
EXPORT_C TInt Interrupt::Disable(TInt anId)
	{
	if (!SpiOk(anId)) return KErrArgument;
	R32(gicd, 0x180 + 4 * (anId / 32)) = 1u << (anId % 32);	// GICD_ICENABLER
	return KErrNone;
	}
EXPORT_C TInt Interrupt::Clear(TInt anId)
	{
	if (!SpiOk(anId)) return KErrArgument;
	R32(gicd, 0x280 + 4 * (anId / 32)) = 1u << (anId % 32);	// GICD_ICPENDR
	return KErrNone;
	}
EXPORT_C TInt Interrupt::SetPriority(TInt anId, TInt aPriority)
	{
	if (!SpiOk(anId)) return KErrArgument;
	*(volatile u8*)(gicd + 0x400 + anId) = (u8)aPriority;
	return KErrNone;
	}

static volatile u32 gIrqById[256];	// interrupts taken per id since boot (all cores)
extern "C" void irq_dispatch(const u64* aFrame)	// (vectors.S passes the saved frame: x30 at [30], ELR at [31])
	{
	u64 iar;
#ifdef PHE_GICV2
	iar = R32(gicc, 0x0C);			// GICC_IAR
	u32 id = (u32)iar & 0x3ff;
#define EOI(v) (R32(gicc, 0x10) = (u32)(v))
#else
	__asm__ __volatile__("mrs %0, S3_0_C12_C12_0" : "=r"(iar));
	u32 id = (u32)iar & 0xffffff;
#define EOI(v) __asm__ __volatile__("msr S3_0_C12_C12_1, %0; isb" : : "r"(v))
#endif
	if (id >= 1020) return;
	TSubScheduler& ss = SubScheduler();
	++ss.iSSX.iIrqNestCount; ++ss.iSSX.iIrqCount;
	if (id < 256) __atomic_add_fetch(&gIrqById[id], 1, __ATOMIC_RELAXED);	// the [busy] line's top interrupts
	if (id == TIMESLICE_INTID)
		__asm__ __volatile__("msr cntv_ctl_el0, %0; isb" : : "r"(3UL));	// mask (stays enabled: TVAL readable)
	else if (id == SYSTICK_INTID)	// (level-triggered: the next deadline before the EOI below)
		{ if (ss.iCpuNum == 0) systick_rearm(); else watch_arm(); }
	if (id >= 32 && id < 32 + KSpiCount)	// a device interrupt (SPI): its ISR, then EOI (level lines drop in the ISR)
		{
		SInterruptHandler& h = SpiHandlers[id - 32];
		// the kernel's random generator (Math::Random, /dev/random) is seeded only from what the variant gives it: the
		// time of each device interrupt, 1 bit per sample (srandombuff.cpp; free once seeded). The ticks are left out.
		if (h.iIsr) { Interrupt::AddTimingEntropy(); h.iIsr(h.iPtr); }
		EOI(iar);
		}
	else
		EOI(iar);
	if (id >= 32)
		;
	else if (id == RESCHED_IPI_VECTOR)
		{	// as the 2010 nkernsmp/x86/vectors.cia resched_ipi: the IPI itself means "reschedule" -- the sender's ReadyT
			// only queued it (ss0.iReschedIPIs), it never sets this CPU's flag. Until 2026-12-01 the IPI was only
			// counted; every CPU's 1 ms tick forced a reschedule and hid it. Without that tick an idle AP never ran
			// the thread readied on it (the boot stopped with CPU 0 idle and a ready thread on CPU 1).
		++ss.iSSX.iIpiCount;
		ss.iRescheduleNeededFlag = TRUE;
		}
	else if (id == GENERIC_IPI_VECTOR)	// a cross-CPU call (TGenericIPI: DetachTiedEvents, the timer queue, memory
		generic_ipi_isr(&ss);			// model TLB shootdowns...): run the queued handlers -- nkernsmp/nkern.cpp
	else if (id == TIMESLICE_INTID)
		{
		gTickPc[ss.iCpuNum & 3] = aFrame[31];	// the [busy] line's per-CPU pc: a timeslice expiring = a CPU-bound thread
		ss.iRescheduleNeededFlag = TRUE;
		}	// the running thread's timeslice is over (2010 entry.h do_timeslice_irq; the
											// reschedule's SaveTimesliceTimer reads the negative count -> iTime 0)
	else if (id == SYSTICK_INTID && ss.iCpuNum != 0)
		{	// CPU 1's watch tick (BOARD_HAS_TICK_AP): noticing that CPU 0's tick (the board's tick hooks) stopped
		const TInt c = ss.iCpuNum & 3;
		gTickPc[c] = aFrame[31]; gTickLr[c] = aFrame[30]; gTickThread[c] = (u64)ss.iCurrentThread;
#ifdef BOARD_HAS_TICK_AP
		BoardTickAp(ss);
#endif
		}
	else if (id == SYSTICK_INTID)
		{
		// CPU 0's system tick: the timer queue, gTicks and the board's tick hooks (the trial watchdog and its stop,
		// the SD log)
		// where CPU 0 spends its time: every 2 s, the interrupted pc / lr (the saved frame: x30 at [30], ELR at [31])
		// and the thread -- map pcs with the boot's "[aboot] ROM ... code" lines; and where it was at its last tick
		// (a stuck CPU 0 is reported from these by CPU 1's watch tick, the board's BoardTickAp)
		static u32 spinN;
		if (++spinN % 2000 == 0 && ss.iCurrentThread && ss.iCurrentThread != ss.iInitialThread)
			{
			kputs("[spin] cpu 0 pc "); kputhex(aFrame[31]); kputs(" lr "); kputhex(aFrame[30]);
			kputs(" nthread "); kputhex((u64)ss.iCurrentThread); kputs("\n");
			}
		gTickPc[0] = aFrame[31]; gTickLr[0] = aFrame[30]; gTickThread[0] = (u64)ss.iCurrentThread;
		TheTimerQ.Tick();
		u64 t = ++gTicks;
		BoardTickEarly(ss, t, aFrame);
#ifndef ARM64_HEADLESS		// (the serial line is the monitor's, which shows the same figures)
		{	// per-CPU busy %, every 5 s: the slot B image has no [mon] line -- a CPU spike seen on the phone during
			// an app run gets a number
		if ((t % 5000) == 0)
			{	// each CPU's busy % over the last 5 s: 100 - its null thread's share of the time (the null thread is
				// charged for the time a CPU sleeps, UpdateThreadTimes)
			static u64 lastIdle[4], lastNow;
			const u64 now = NKern::Timestamp();
			kputs("[busy] cpu0..3 %:");
			for (TInt i = 0; i < 4; i++)
				{
				NThreadBase* it = i < TheScheduler.iNumCpus ? TheSubSchedulers[i].iInitialThread : 0;
				const u64 idle = it ? it->iTotalCpuTime.i64 : 0;
				const u64 dt = now - lastNow, di = idle - lastIdle[i];
				kputs(" "); kputdec(it && lastNow && dt ? (di >= dt ? 0 : 100 - di * 100 / dt) : 0);
				lastIdle[i] = idle;
				}
			lastNow = now;
			{	// interrupts and reschedule IPIs per core over the same 5 s, and the 4 busiest interrupt ids
			static u64 lastIrq[4], lastIpi[4]; static u32 lastId[256];
			kputs(" irq/ipi");
			for (TInt i = 0; i < 4 && i < TheScheduler.iNumCpus; i++)
				{
				TSubScheduler& s2 = TheSubSchedulers[i];
				kputs(" "); kputdec(s2.iSSX.iIrqCount - lastIrq[i]); kputs("/"); kputdec(s2.iSSX.iIpiCount - lastIpi[i]);
				lastIrq[i] = s2.iSSX.iIrqCount; lastIpi[i] = s2.iSSX.iIpiCount;
				}
			u32 d[256];
			for (TInt k = 0; k < 256; k++) { d[k] = gIrqById[k] - lastId[k]; lastId[k] += d[k]; }
			kputs(" top");
			for (TInt n = 0; n < 4; n++)
				{
				TInt best = -1;
				for (TInt k = 0; k < 256; k++) if (d[k] && (best < 0 || d[k] > d[best])) best = k;
				if (best < 0) break;
				kputs(" "); kputdec(best); kputs("="); kputdec(d[best]); d[best] = 0;
				}
			}
			kputs(" pc");	// each CPU's interrupted pc at its last tick (a 32-bit user pc is < 4 GB: [sop64map])
			for (TInt i = 0; i < 4 && i < TheScheduler.iNumCpus; i++)
				{ kputs(" "); kputhex(gTickPc[i]); }
			kputs("\n");
			}
		}
		if (t == 1 || (t % 1000) == 0 && t <= 30000)
			{
			NThreadBase* cur = ss.iCurrentThread;
			TBool idle = cur == ss.iInitialThread;
			kputs("[aboot] tick "); kputdec(t); kputs(": current thread ");
			kputs(idle ? "= the null (initial) thread" : "!= the null thread");
			BoardTickNote();
			kputs("\n");
			static TBool passed; if (t >= 3000 && idle && !passed && (passed = TRUE))
				kputs("NULL THREAD + TICK PASS: EKA2 ekern idles in the null thread, 1 ms tick running\n");
			}
#endif
		BoardTickLate(t);
		}
	--ss.iSSX.iIrqNestCount;
	if (ss.iKernLockCount == 0 && (ss.iRescheduleNeededFlag || ss.iDfcPendingFlag || ss.iExIDfcPendingFlag))
		{
		ss.iKernLockCount = 1;
		TScheduler::Reschedule();
		}
	TSubScheduler& ss2 = SubScheduler();
	if (ss2.iKernLockCount == 0)
		{
		TUint32 ipis = __atomic_exchange_n(&ss2.iReschedIPIs, 0, __ATOMIC_SEQ_CST);
		if (ipis) send_resched_ipis(ipis);
		}
	}

#if defined(ARM64_HEADLESS)
// The end of a kernel crash, after the report: with ARM64_CRASH_RESTART=N (recipes/kernel.sh CRASH_RESTART; seconds) the
// board restarts through PSCI, so that a machine nobody watches comes back by itself; 0 = it stays stopped.
#ifndef ARM64_CRASH_RESTART
#define ARM64_CRASH_RESTART 0
#endif
static void CrashRestart()
	{
	if (ARM64_CRASH_RESTART <= 0)
		{ kputs("CRASH: stopped (CRASH_RESTART=0)\n"); return; }
	kputs("CRASH: restart in "); kputdec((u64)ARM64_CRASH_RESTART); kputs(" s\n");
	u64 frq, now, end;
	__asm__ __volatile__("mrs %0, cntfrq_el0; isb; mrs %1, cntpct_el0" : "=&r"(frq), "=r"(now));
	end = now + frq * ARM64_CRASH_RESTART;
	while (now < end)
		__asm__ __volatile__("yield; isb; mrs %0, cntpct_el0" : "=r"(now));
	kputs("CRASH: restart\n");
	PsciCall(KPsciSystemReset);
	kputs("CRASH: the firmware does not restart (PSCI)\n");
	}
#else
static inline void CrashRestart() {}
#endif

// A system fault's last words (xa_kernel.cpp: A::StartCrashDebugger and Kern::Restart call this): the category and
// number, the call chain (kernel-text words on the stack, as exc_fatal), then the SD log is flushed -- Kern::Fault's
// own line goes through Kern::Printf, and the restart stops the tick that would have flushed it.
// NKern::NotifyCrash's flush (xa_nkern.cpp): the crash text it printed reaches the SD log
// (2026-11-26) never leave the reset to the trial watchdog after an SD write: a reset that cuts a write leaves the card
// busy and the boot ROM boots the eMMC instead -- three times. Wait for the card to go idle, then PSCI SYSTEM_RESET
// ourselves (the fallback system replays the log).
void Arm64CrashFlush()
	{
	gPrintLock = 0;
	Flush();
	CrashRestart();
	BoardSafeReset();
	}

extern "C" void Arm64BoardFatal(const char* aCat, TInt aCatLen, TInt aFault)
	{
	gPrintLock = 0;
	kputs("\n[aboot] SYSTEM FAULT: ");
	for (TInt i = 0; aCat && i < aCatLen && i < 64; ++i) { char b[2] = { aCat[i], 0 }; kputs(b); }
	kputs(" "); kputdec((u64)(u32)aFault); kputs("\n");
	{
	extern char _etext[] __attribute__((weak));
	u64 sp; __asm__ __volatile__("mov %0, sp" : "=r"(sp));
	const u64* s = (const u64*)sp;
	TInt n = 0;
	// () not past sp's own page: 512 words ran off the stack's top into an unmapped page and the scan
	// itself faulted (FAR ...818CD000) before the reset
	const TInt words = (TInt)((((sp | 0xFFFu) + 1) - sp) / sizeof(u64));
	for (TInt i = 0; i < 512 && i < words && n < 24; ++i)
		if (s[i] >= (u64)_start && s[i] < (u64)(_etext ? _etext : _end)) { kputs("  stack "); kputhex(s[i]); kputs("\n"); ++n; }
	}
	Flush();
	CrashRestart();
	BoardSafeReset();
	for (;;) __asm__ __volatile__("msr daifset, #2; wfe");
	}

// (2026-11-30) exc_fatal reads page tables and stack words to explain a fault; each read is probed first (AT S1E1R:
// PAR_EL1 bit 0 = no translation), so the diagnostics never take a second abort before the flush and the reset
static TBool Readable(const void* aVa)
	{
	u64 par; __asm__ __volatile__("at s1e1r, %1; isb; mrs %0, par_el1" : "=r"(par) : "r"(aVa));
	return !(par & 1);
	}
extern "C" void exc_fatal(u64 kind, u64 esr, u64 elr, u64 far, u64 lr)
	{
	{	// the first fatal CPU takes the console for good; a second one parks (its report would interleave)
	TUint32 none = 0;
	if (!__atomic_compare_exchange_n(&gFatalOwner, &none, ThisCpuTag(), false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)
		&& none != ThisCpuTag())
		for (;;) __asm__ __volatile__("msr daifset, #3; wfe");
	}
	gPrintLock = 0;		// the fault may have hit inside kputs
	kputs("\nFATAL exception kind "); kputdec(kind); kputs(" ESR "); kputhex(esr); kputs(" ELR "); kputhex(elr);
	kputs(" FAR "); kputhex(far); kputs(" LR "); kputhex(lr); kputs("\n");
	{	// FAR walked again now (PAR_EL1: bit 0 = fault): a valid result = the PTE was there, an ordering/TLB issue
	u64 par; __asm__ __volatile__("at s1e1w, %1; isb; mrs %0, par_el1" : "=r"(par) : "r"(far));
	kputs("  AT S1E1W(FAR) PAR "); kputhex(par); kputs("\n");
	__asm__ __volatile__("dsb ish; tlbi vmalle1; dsb ish; isb; at s1e1w, %1; isb; mrs %0, par_el1" : "=r"(par) : "r"(far) : "memory");
	kputs("  after TLBI VMALLE1: PAR "); kputhex(par); kputs("\n");
	if (far >= KLp64KernelVaBase && gTicks)
		{	// the kernel PD entry for FAR's chunk, the PT window slot holding that table, and FAR's PTE in it
		const u64* pdep = ((const u64*)(KPageDirectoryBase + ((TLinAddr)KNumOsAsids << KPageDirectoryShift))) + ((far - KLp64KernelVaBase) >> KChunkShift);
		const u64 pde = Readable(pdep) ? *pdep : 0;
		kputs("  PDE "); kputhex(pde); kputs("\n");
		{ u64 t1; __asm__ __volatile__("mrs %0, ttbr1_el1" : "=r"(t1)); kputs("  TTBR1 "); kputhex(t1); kputs(" boot PD phys "); kputhex(gPdPhysDbg); kputs("\n");
		  const u64* l1 = (const u64*)(KSuperPageLinAddr + (6 << 12)); for (TInt i = 0; i < 4 && Readable(l1 + i); ++i) { kputs("  L1 "); kputhex(l1[i]); } kputs("\n"); }
		const u64* win = (const u64*)KPageTableBase;	// PT0 = the window's own page table
		for (TUint s = 0; s < (TUint)(KChunkSize >> KPageShift) && Readable(win + s); ++s)
			if ((win[s] & KPdePtePhysAddrMask) == (pde & KPdePtePhysAddrMask) && (win[s] & KPdePtePresent))
				{
				const u64* pte = ((const u64*)(KPageTableBase + ((TLinAddr)s << KPageShift))) + ((far >> KPageShift) & (KChunkMask >> KPageShift));
				kputs("  PT window slot "); kputdec(s); kputs(" PTE "); kputhex(Readable(pte) ? *pte : 0); kputs("\n");
				}
		}
	}
	{	// no frame pointers: the stack words that point into the kernel text = the call chain (newest first, bounded)
	extern char _etext[] __attribute__((weak));
	u64 sp; __asm__ __volatile__("mov %0, sp" : "=r"(sp));
	const u64* s = (const u64*)sp;
	TInt n = 0;
	for (TInt i = 0; i < 512 && n < 24 && Readable(s + i); ++i)
		if (s[i] >= (u64)_start && s[i] < (u64)(_etext ? _etext : _end)) { kputs("  stack "); kputhex(s[i]); kputs("\n"); ++n; }
	}
	Flush();
	if (gTicks)		// after the hand-off: the first page-table infos (bounded)
		for (TInt i = 0; i < 24; ++i)
			{
			const u64* p = (const u64*)(KPageTableInfoBase + i*32);
			if (!Readable(p) || !Readable(p + 3)) break;
			kputs("  pti "); kputdec(i); for (TInt j = 0; j < 4; ++j) { kputs(" "); kputhex(p[j]); } kputs("\n");
			}
	Flush();
	CrashRestart();
	BoardSafeReset();
	for (;;) __asm__ __volatile__("wfe");
	}
extern "C" void fpu_trap(void)
	{
	TUint64 v = 3u << 20;
	__asm__ __volatile__("msr cpacr_el1, %0; isb" : : "r"(v));
	}

/* (2026-11-28) EAGER FP/SIMD context. CPACR_EL1.FPEN stays open (above) and the scheduler (arm64s_ncsched.cpp)
 * only calls these hooks -- they were the empty weak defaults, so V0-V31/FPCR/FPSR were NEVER saved: every thread
 * resumed with whatever the last thread on that CPU left there. User code uses the SIMD file for plain memory work
 * (RPointerArrayBase's constructor stores a q31 literal; va_list copies, memcpy), so this was the 64-bit
 * intermittent family (seen on a phone board: an RPointerArray with iAllocated set and iEntries NULL).
 * Save the outgoing thread's file into its NThread::iCoprocessorState[66] (V0-V31, FPCR, FPSR), load the incoming
 * one's; a new thread (restore(0), its first run) loads its own zeroed area = cleared registers, FPCR default.
 * The kernel itself is -mgeneral-regs-only, so the FP instructions are enabled for this asm alone. */
static inline void a64_fp_save(TUint64* a)
	{
	__asm__ __volatile__(".arch_extension fp\n\t.arch_extension simd\n\t"
		"stp q0, q1, [%0, #0]\n\tstp q2, q3, [%0, #32]\n\tstp q4, q5, [%0, #64]\n\tstp q6, q7, [%0, #96]\n\t"
		"stp q8, q9, [%0, #128]\n\tstp q10, q11, [%0, #160]\n\tstp q12, q13, [%0, #192]\n\tstp q14, q15, [%0, #224]\n\t"
		"stp q16, q17, [%0, #256]\n\tstp q18, q19, [%0, #288]\n\tstp q20, q21, [%0, #320]\n\tstp q22, q23, [%0, #352]\n\t"
		"stp q24, q25, [%0, #384]\n\tstp q26, q27, [%0, #416]\n\tstp q28, q29, [%0, #448]\n\tstp q30, q31, [%0, #480]\n\t"
		"mrs x9, fpcr\n\tmrs x10, fpsr\n\tstr x9, [%0, #512]\n\tstr x10, [%0, #520]"
		: : "r"(a) : "x9", "x10", "memory");
	}
static inline void a64_fp_load(const TUint64* a)
	{
	__asm__ __volatile__(".arch_extension fp\n\t.arch_extension simd\n\t"
		"ldp q0, q1, [%0, #0]\n\tldp q2, q3, [%0, #32]\n\tldp q4, q5, [%0, #64]\n\tldp q6, q7, [%0, #96]\n\t"
		"ldp q8, q9, [%0, #128]\n\tldp q10, q11, [%0, #160]\n\tldp q12, q13, [%0, #192]\n\tldp q14, q15, [%0, #224]\n\t"
		"ldp q16, q17, [%0, #256]\n\tldp q18, q19, [%0, #288]\n\tldp q20, q21, [%0, #320]\n\tldp q22, q23, [%0, #352]\n\t"
		"ldp q24, q25, [%0, #384]\n\tldp q26, q27, [%0, #416]\n\tldp q28, q29, [%0, #448]\n\tldp q30, q31, [%0, #480]\n\t"
		"ldr x9, [%0, #512]\n\tldr x10, [%0, #520]\n\tmsr fpcr, x9\n\tmsr fpsr, x10"
		: : "r"(a) : "x9", "x10", "memory");
	}
extern "C" TSubScheduler& SubScheduler();
extern "C" void board_fpu_save(NThreadBase* aT)
	{
	if (aT)
		a64_fp_save(((NThread*)aT)->iCoprocessorState);
	}
extern "C" void board_fpu_restore(NThreadBase* aT)
	{
	if (!aT)
		aT = SubScheduler().iCurrentThread;
	if (aT)
		a64_fp_load(((NThread*)aT)->iCoprocessorState);
	}

/******************************************************************************
 * The bootstrap proper
 ******************************************************************************/
static u64 BankBase, BankEnd, AllocNext;
const TInt KMaxExtraBanks = 4;
static u64 ExtraBase[KMaxExtraBanks], ExtraEnd[KMaxExtraBanks];
static TInt ExtraBanks;
// the packed ROM file list (.romfiles, after _end): read once by BuildRomFiles in this bootstrap, dead afterwards --
// its 2 MB-aligned inside goes to the kernel as the lowest RAM bank. It is outside the kernel's ROM map and the user
// ROM page tables (unlike the ROM bank's tail, whose user ROM alias stopped CPU 0's tick when it was given back).
static u64 PorfBase, PorfEnd;
static u64 AllocPages(TUint aCount)
	{
	u64 p = AllocNext;
	AllocNext += (u64)aCount << KPageShift;
	if (AllocNext > (BankEnd < 0x80000000UL ? BankEnd : 0x80000000UL)) Die("out of boot-mapped RAM");
	memclr((TAny*)PA2VA(p), aCount << KPageShift);
	return p;
	}

// Permissions = what Mmu::BlankPte (xa_mmu.cpp) composes for the same memory, so ClaimInitialPages agrees.
const TEntry KPermPde	 = KPdePtePresent|KDescTableOrPage;
const TEntry KPermKernel = KPdePtePresent|KDescTableOrPage|KPdePteAccessed|KDescInnerShareable|KDescUXN|KDescPXN
							|KPdePteWrite|KDescAttrNormal;
const TEntry KPermHw	 = KPdePtePresent|KDescTableOrPage|KPdePteAccessed|KDescUXN|KDescPXN|KPdePteWrite|KDescAttrDevice;

static TEntry* KernPd;			// VA (via the bootstrap's RAM map) of the 4 contiguous kernel PD pages
static u64 KernPdPhys;
static TEntry* Pt0;
static TUint PtCount;

static TEntry* PageTableFor(TLinAddr aLin)
	{
	TEntry& pde = KernPd[(aLin - KLp64KernelVaBase) >> KChunkShift];
	if (pde & KPdePtePresent)
		return (TEntry*)PA2VA(pde & KPdePtePhysAddrMask);
	if (PtCount >= (TUint)(KChunkSize >> KPageShift)) Die("page-table window full");
	u64 pt = AllocPages(1);
	Pt0[PtCount++] = pt | KPermKernel;			// appears at KPageTableBase + n*4K
	pde = pt | KPermPde;
	return (TEntry*)PA2VA(pt);
	}
static void MapContiguous(TLinAddr aLin, u64 aPhys, u64 aSize, TEntry aPerm)
	{
	for (u64 off = 0; off < aSize; off += KPageSize)
		{
		TEntry& pte = PageTableFor(aLin + off)[((aLin + off) >> KPageShift) & (KChunkMask >> KPageShift)];
		if (pte) Die("double mapping");
		pte = (aPhys + off) | aPerm;
		}
	}
static u64 AllocAndMap(TLinAddr aLin, u64 aSize, TEntry aPerm)
	{
	aSize = (aSize + KPageMask) & ~(u64)KPageMask;
	u64 p = AllocPages((TUint)(aSize >> KPageShift));
	MapContiguous(aLin, p, aSize, aPerm);
	return p;
	}

const TUint32 KSuperCpuPages	= 6;
const TUint32 KRomTableOffset	= 0x1980;
const TUint32 KRamTableOffset	= 0x1A00;
const TUint32 KInitStackSize	= 0x4000;
#ifndef ARM64_KHEAP_MIN		// the kernel heap at boot and its reserved size (recipes/kernel.sh KHEAP_MIN / KHEAP_MAX)
#define ARM64_KHEAP_MIN 0x00100000
#endif
#ifndef ARM64_KHEAP_MAX		// 0 = by the RAM of the machine
#define ARM64_KHEAP_MAX 0
#endif
const TUint32 KHeapSizeMin		= ARM64_KHEAP_MIN;
// How far the kernel heap may grow: a sixteenth of the RAM, from 16 to 256 MB. Only addresses are set aside for it. What a program
// reserves is booked here in one bit for each page (200 GB take 6.5 MB), so a fixed size would limit large machines.
static TUint32 KernelHeapMax(u64 aRam)
	{
	if (ARM64_KHEAP_MAX)
		return ARM64_KHEAP_MAX;
	const u64 m = (aRam >> 4) & ~(u64)0xFFFFF;
	return m < 0x01000000 ? 0x01000000 : m > 0x10000000 ? 0x10000000 : (TUint32)m;
	}
const TUint32 KSvDataSize		= KPageSize;	// .data/.bss stay in the image; one page keeps the kernel's data region non-empty
// The bootstrap allocates its own pages below PA 2 GB (its linear map reaches only that far); the kernel gets the
// whole bank up to the RAM top (RAM above 4 GB).
const u64 KBankCap				= 0x80000000UL;

// The ROM: a bank of its own just after the kernel image, outside the RAM bank, mapped user-global
// read-only executable at KRomLinearBase (the user window, above 4 GB) in ASID 0's page directory (the global part
// every process copies). It holds the ROM header, the image records and the hello EXE relocated by p64loader. The
// kernel images themselves (primary, variant, extension) stay in the kernel window; their records point there.
// the ROM bank's size = its physical bound, computed at boot (no fixed cap: 8 MB ... 64 MB in bring-up, and
// 's launcher set overflowed that). Two limits, whichever is lower:
//  - the bootstrap's linear map ends at PA 2 GB (KBankCap): the ROM bank [urPhys, +size) and every bootstrap
//    allocation after it (AllocPages: page directories, page tables, the super page) must lie below it;
//  - every 2 MB of ROM takes one page table, and each one a slot of the PT0 window (KChunkSize >> KPageShift slots).
// KBootReserve* = what the bootstrap's own allocations need after the ROM (pages / PT0 slots), measured with headroom.
#ifndef ARM64_BOOT_RESERVE		// recipes/kernel.sh BOOT_RESERVE: a small image on a board with little RAM needs less
#define ARM64_BOOT_RESERVE (64 * KChunkSize)
#endif
#ifndef ARM64_ROM_SLACK			// recipes/kernel.sh ROM_SLACK: the ROM bank beyond its files and a sixteenth
#define ARM64_ROM_SLACK (8 * KChunkSize)
#endif
const u64 KBootReserveBytes		= ARM64_BOOT_RESERVE;	// 128 MB of PA below 2 GB for the bootstrap's allocations
const u64 KBootReservePtSlots	= 192;				// PT0 slots for the non-ROM page tables: PD 3 + PT window 56 + PT info 2 + page array 8 + ~10 + 64 spares (64 overflowed once the ROM bank took its whole bound)
extern "C" const TLinAddr EkernExportDir[], EkernExportDirCount;	// recipes/kernel.sh
static u64 KUserRomSize;				// set in the bootstrap (UserRomBound)
const u32 KHelloCodeOffset		= 0x10000;
const u32 KSecondCodeOffset		= 0x40000;	// the second EXE
const u32 KEuserCodeOffset		= 0x80000;	// euser.dll (XIP; ~830 KB of code)
static TUint8* RomArea;				// bootstrap view (PA2VA) of the ROM bank
static inline TLinAddr RomVa(const void* aP) { return KRomLinearBase + (TLinAddr)((const TUint8*)aP - RomArea); }
__attribute__((aligned(4096))) static TUint64 Asid0L1[512];	// TTBR0 for the boot thread: ASID 0's directory only
__attribute__((aligned(16))) static TUint8 InitStackGuard[16];

struct SRecords
	{
	TRomEntry			iPrimaryEntry;	TUint8 iPad1[32];
	TRomImageHeader		iPrimary;
	TRomEntry			iVariantEntry;	TUint8 iPad2[32];
	TRomImageHeader		iVariant;
	TLinAddr			iVariantExports[1];
	TRomEntry			iExtensionEntry; TUint8 iPad4[32];
	TRomImageHeader		iExtension;
	TRomRootDirectoryList iRootList;
	TUint8				iRootDirArea[1024] __attribute__((aligned(8)));	// TRomDir (filled)
	TRomEntry			iHelloEntry;	TUint8 iPad5[32];
	TRomImageHeader		iHello;
	TRomEntry			iEuserEntry;	TUint8 iPad6[32];
	TRomImageHeader		iEuser;
	TDllRefTable		iHelloDeps;		// hello -> euser.dll (one entry; the pointers are 64-bit under LP64)
	TRomEntry			iSecondEntry;	TUint8 iPad7[32];
	TRomImageHeader		iSecond;
	TDllRefTable		iSecondDeps;
	};
__ASSERT_COMPILE(sizeof(SSuperPageBase) <= 0x800);	// KMachineConfigLinAddr = super page + 0x800

extern "C" const TUint8 _binary_romfiles_bin_start[] __attribute__((weak)), _binary_romfiles_bin_end[] __attribute__((weak));
extern "C" const char __code_end[], __const_end[];	// link.ld: the end of the code, of the constants
extern "C" const char __romfiles_end[];		// link.ld: the end of the PORF list, after the image's _end
#include "p64rom.inc"		// kernel-lp64: the LP64 ROM builder

extern "C" void kmain_high(u64 dtb_pa, u64 entry_el)
	{
	extern void (*__init_array_start[])(void), (*__init_array_end[])(void);
	u64 t0; __asm__ __volatile__("isb; mrs %0, cntpct_el0" : "=r"(t0));
	BoardEarlyInit();
	__asm__ __volatile__("msr vbar_el1, %0; isb" : : "r"(vectors_el1));
	kputs("\n[aboot] Phorepoc AArch64 LP64 ekern bootstrap (EL"); kputdec(entry_el); kputs(") -- flexible memory model, VMSAv8-64\n");

	u64 ramBase, ramTop;
	BoardPlatform(dtb_pa, ramBase, ramTop);
	// the PSCI conduit: the device tree's /psci "method" when the loader passed a tree in RAM (x0: 8-byte aligned,
	// inside the board's RAM -- a loader without one leaves anything in x0), else the board header's
	// BOARD_PSCI_CONDUIT (above), else none (psci.h)
	if (dtb_pa && !(dtb_pa & 7) && dtb_pa >= ramBase && dtb_pa + 64 <= ramTop && dtb_pa < 0x80000000UL)
		{
		u32 len = 0;
		const char* m = (const char*)fdt_find((const u8*)PA2VA(dtb_pa), "psci", "arm,psci", "method", &len);
		if (m && len >= 4)
			gPsciConduit = streq(m, "hvc") ? EPsciHvc : streq(m, "smc") ? EPsciSmc : gPsciConduit;
		}
	Trace("PSCI conduit (0 none, 1 smc, 2 hvc)", gPsciConduit);

	// ---- the image = the ROM (code + .data/.bss in place)
	const TLinAddr romLin = (TLinAddr)_start;
	const u64 romPhys = romLin - KVA_OFF;
	const u64 romSize = ((u64)(_end - _start) + KChunkMask) & ~(u64)KChunkMask;
	Trace("ROM (kernel image) phys", romPhys); Trace("ROM size", romSize);

	// the ROM bank (user view): after the image and the PORF list behind it (link.ld .romfiles, not in the ROM)
	const u64 imgEnd = romPhys + ((u64)(__romfiles_end - _start) > romSize ? (u64)(__romfiles_end - _start) : romSize);
	const u64 urPhys = (imgEnd + KChunkMask) & ~(u64)KChunkMask;
	{
	const u64 byPa = (KBankCap > urPhys + KBootReserveBytes) ? ((KBankCap - urPhys - KBootReserveBytes) & ~(u64)KChunkMask) : 0;
	const u64 byPt = ((u64)(KChunkSize >> KPageShift) - KBootReservePtSlots) * KChunkSize;
	KUserRomSize = byPa < byPt ? byPa : byPt;
	// and no bigger than its content needs: the packed ROM files twice over (relocated images grow by their
	// .data copies + DLL data blocks) + the fixed slots. A bank at the whole bound with a small image (the first
	// kernel on the 2.5 GB the phone board map: 640 MB of empty ROM) took 466 page tables, and the page-table memory
	// object exhausted the boot slab reserve of RPageArray (DMutexPool::Wait on a NULL memory, MM::InitFixedKernelMemory).
	{
	const u64 files = _binary_romfiles_bin_start ? (u64)(_binary_romfiles_bin_end - _binary_romfiles_bin_start) : 0;
	// 2026-12-10: the phone ROM used 1.02x its packed files (198 MB for 194 MB); 2x held back 224 MB of RAM from
	// the kernel. A sixteenth + 16 MB keeps a margin (an image that outgrows it stops with "ROM full" at its first start).
	const u64 need = (files + files / 16 + ARM64_ROM_SLACK + KChunkMask) & ~(u64)KChunkMask;
	if (need < KUserRomSize) KUserRomSize = need;
	}
	if (ramTop < urPhys + KUserRomSize + KBootReserveBytes) Die("RAM too small for the ROM bank");
	Trace("ROM bank size (physical bound)", KUserRomSize);
	}
	BankBase = urPhys + KUserRomSize;
	BankEnd = ramTop & ~(u64)KChunkMask;	// the whole bank goes to the kernel (RAM above 4 GB, LP64-LP64)
	AllocNext = BankBase;
	Trace("RAM bank base", BankBase); Trace("RAM bank end", BankEnd);
	// further RAM the board knows of (BOARD_HAS_EXTRA_RAM: BoardExtraRam fills [base, end) pairs, chunk-aligned here),
	// as the x64 bootstrap's memory-map banks: a board whose first bank stops at a hole (a phone board's crumb page at
	// 1.5 GB, 2026-12-01: 834 MB for the kernel on a 3 GB phone) hands the kernel the RAM above it
	{
#ifdef BOARD_HAS_EXTRA_RAM
	u64 b[KMaxExtraBanks], e[KMaxExtraBanks];
	const TInt n = BoardExtraRam(b, e, KMaxExtraBanks);
	for (TInt i = 0; i < n && ExtraBanks < KMaxExtraBanks; ++i)
		{
		const u64 lo = (b[i] + KChunkMask) & ~(u64)KChunkMask, hi = e[i] & ~(u64)KChunkMask;
		if (hi <= lo || lo < BankEnd) continue;
		ExtraBase[ExtraBanks] = lo; ExtraEnd[ExtraBanks] = hi; ++ExtraBanks;
		Trace("RAM bank (more) base", lo); Trace("RAM bank (more) end", hi);
		}
#endif
	}

	{
	const u64 s = _binary_romfiles_bin_start ? (u64)(TLinAddr)_binary_romfiles_bin_start - KVA_OFF : 0;
	const u64 e = _binary_romfiles_bin_start ? (u64)(TLinAddr)_binary_romfiles_bin_end - KVA_OFF : 0;
	const u64 lo = (s + KChunkMask) & ~(u64)KChunkMask, hi = e & ~(u64)KChunkMask;
	if (s && hi > lo && lo >= romPhys + romSize && hi <= urPhys)
		{ PorfBase = lo; PorfEnd = hi; Trace("RAM bank (packed ROM files) base", lo); Trace("RAM bank (packed ROM files) end", hi); }
	}

	// ---- page directories: the kernel's (PageDirectory(KNumOsAsids)) + ASID 0's; PT0 self-maps the PT window
	KernPdPhys = AllocPages(KPageDirectorySize >> KPageShift);
	KernPd = (TEntry*)PA2VA(KernPdPhys);
	gPdPhysDbg = KernPdPhys;
	u64 pt0 = AllocPages(1);
	Pt0 = (TEntry*)PA2VA(pt0);
	Pt0[0] = pt0 | KPermKernel;
	PtCount = 1;
	KernPd[(KPageTableBase - KLp64KernelVaBase) >> KChunkShift] = pt0 | KPermPde;
	MapContiguous(KPageDirectoryBase + ((TLinAddr)KNumOsAsids << KPageDirectoryShift), KernPdPhys, KPageDirectorySize, KPermKernel);
	const u64 pd0Phys = AllocAndMap(KPageDirectoryBase, KPageDirectorySize, KPermKernel);	// ASID 0's (the global part: the ROM)
	{
	// ROM page table in ASID 0's PD (index = offset into the user window, xmmu.h), in the page-table window
	const TEntry KPermUserRx = KPdePtePresent|KDescTableOrPage|KPdePteAccessed|KDescInnerShareable|KDescAttrNormal
							|KPdePteUser|KDescReadOnly|KDescPXN;
	for (u64 c = 0; c < KUserRomSize; c += KChunkSize)
		{
		const u64 pt = AllocPages(1);
		Pt0[PtCount++] = pt | KPermKernel;
		((TEntry*)PA2VA(pd0Phys))[(KRomLinearBase + c - KUserWindowBase) >> KChunkShift] = pt | KPermPde;
		for (u64 off = 0; off < KChunkSize; off += KPageSize)
			((TEntry*)PA2VA(pt))[off >> KPageShift] = (urPhys + c + off) | KPermUserRx;
		}
	for (TInt i = 0; i < 4; ++i)
		Asid0L1[(KUserWindowBase >> 30) + i] = (pd0Phys + (u64)i * KPageSize) | 0x3;
	RomArea = (TUint8*)PA2VA(urPhys);
	memclr(RomArea, KUserRomSize);
	}

	// ---- ROM, super + CPU pages, page-table info, page-array segment, devices
	{
	const TEntry KPermConst = (KPermKernel & ~(TEntry)KPdePteWrite) | KDescReadOnly;
	const u64 code = (u64)(__code_end - _start), constant = (u64)(__const_end - _start);
	MapContiguous(romLin, romPhys, code, KPermConst & ~(TEntry)KDescPXN);
	MapContiguous(romLin + code, romPhys + code, constant - code, KPermConst);
	MapContiguous(romLin + constant, romPhys + constant, romSize - constant, KPermKernel);
	}
	const u64 superPhys = AllocAndMap(KSuperPageLinAddr, KSuperCpuPages << KPageShift, KPermKernel);
	AllocAndMap(KPageArraySegmentBase, KPageSize, KPermKernel);
	for (const SBoardMap& m : KBoardMaps)
		MapContiguous(m.iVa, m.iPa, m.iSize, m.iNormal ? KPermKernel : KPermHw);

	// ---- kernel data + initial stack + initial heap at KKernelDataBase
	u64 ramBytes = BankEnd - BankBase;
	for (TInt b = 0; b < ExtraBanks; ++b) ramBytes += ExtraEnd[b] - ExtraBase[b];
	const TUint32 heapMax = KernelHeapMax(ramBytes);
	u64 heap = ((BankEnd - BankBase) >> (KPageShift - 1)) + 24*1024;
	if (heap < KHeapSizeMin) heap = KHeapSizeMin;
	heap = (heap + KPageMask) & ~(u64)KPageMask;
	const TLinAddr kernData = KKernelDataBase;
	const u64 kdPhys = AllocAndMap(kernData, KSvDataSize + KInitStackSize + heap, KPermKernel);
	{ volatile TUint32* s = (volatile TUint32*)PA2VA(kdPhys + KSvDataSize); for (TUint i = 0; i < KInitStackSize/4; ++i) s[i] = 0xFFFFFFFFu; }
	const TLinAddr initSp = kernData + KSvDataSize + KInitStackSize;
	Trace("kernel data phys", kdPhys); Trace("initial heap", heap); Trace("initial SP", initSp);

	// ---- bank lists + the SPageInfo array (one page of 64-byte records per 64 RAM pages)
	SRamBank* ram = (SRamBank*)PA2VA(superPhys + KRamTableOffset);
	TInt nb = 0;	// ascending (DRamAllocator: the first bank is the lowest address, the last the highest)
	if (PorfEnd > PorfBase)
		{ ram[nb].iBase = PorfBase; ram[nb].iSize = PorfEnd - PorfBase; ++nb; }
#ifdef ARM64_RAM_HOLE
	// a test: 2 MB in the middle are left out, so there are two banks, and the kernel moves pages from one to the other for its page tables
	{
	const u64 size = 0x200000, hole = (BankBase + ((BankEnd - BankBase) >> 1)) & ~(u64)(size - 1);
	ram[nb].iBase = BankBase; ram[nb].iSize = hole - BankBase; ++nb;
	ram[nb].iBase = hole + size; ram[nb].iSize = BankEnd - hole - size; ++nb;
	}
#else
	ram[nb].iBase = BankBase; ram[nb].iSize = BankEnd - BankBase; ++nb;	// then the further banks; {0,0} ends the list
#endif
	for (TInt b = 0; b < ExtraBanks; ++b)
		{ ram[nb].iBase = ExtraBase[b]; ram[nb].iSize = ExtraEnd[b] - ExtraBase[b]; ++nb; }
	SRomBank* rom = (SRomBank*)PA2VA(superPhys + KRomTableOffset);
	rom[0].iBase = urPhys; rom[0].iSize = KUserRomSize; rom[0].iLinBase = KRomLinearBase;
	const TUint mapSize = (TUint)(((KPageInfoLinearEnd - KPageInfoLinearBase) >> KPageShift) >> 3);	// a bit for each page of the window
	const u64 mapPhys = AllocAndMap(KPageInfoMap, mapSize, KPermKernel);
	const TUint blockShift = 24 - KPageInfoShift;
	for (TInt b = -2; b < ExtraBanks; ++b)
		{
		if (b == -2 && PorfEnd <= PorfBase) continue;
		const u64 lo = b == -2 ? PorfBase : b < 0 ? BankBase : ExtraBase[b], hi = b == -2 ? PorfEnd : b < 0 ? BankEnd : ExtraEnd[b];
		const u64 first = lo >> blockShift, last = (hi - 1) >> blockShift;
		if (KPageInfoLinearBase + ((last + 1) << KPageShift) > KPageInfoLinearEnd || (last >> 3) >= mapSize)
			Die("RAM beyond the page-info window");
		for (u64 n = first; n <= last; ++n)
			((TUint8*)PA2VA(mapPhys))[n >> 3] |= (TUint8)(1u << (n & 7));
		AllocAndMap(KPageInfoLinearBase + (first << KPageShift), (last - first + 1) << KPageShift, KPermKernel);
		}

	// ---- the ROM header + records (ROM format v64: TLinAddr fields are 64-bit, e32rom.h + LP64)
	TRomHeader& rh = *(TRomHeader*)RomArea;
	const TUint32 recOff = (sizeof(TRomHeader) + 15) & ~15u;
	if (recOff + sizeof(SRecords) > KHelloCodeOffset) Die("ROM header area too small");
	SRecords& rec = *(SRecords*)(RomArea + recOff);
	rh.iTime = (TInt64)(730497 + 9817) * 86400 * 1000000;		// 2026-11-16 (P::InitSystemTime on a cold start)
	rh.iRomBase = KRomLinearBase;
	rh.iRomSize = (TUint32)KUserRomSize;
	rh.iUncompressedSize = (TUint32)KUserRomSize;
	rh.iRomHeaderSize = sizeof(TRomHeader);
	rh.iKernDataAddress = kernData;
	rh.iKernelLimit = (kernData + KSvDataSize + KInitStackSize + heapMax + 0xFFFFFu) & ~(TLinAddr)0xFFFFFu;
	rh.iTotalSvDataSize = KSvDataSize;
	rh.iPrimaryFile = RomVa(&rec.iPrimaryEntry);
	rh.iVariantFile = RomVa(&rec.iVariantEntry);
	rh.iExtensionFile = RomVa(&rec.iExtensionEntry);
	rh.iSecondaryFile = RomVa(&rec.iHelloEntry);
	rh.iUserDataAddress = KUserLocalDataEnd;
	rh.iTraceMask[0] = 0x80000002;		// KPANIC | KBOOT (debug kernels)
	rh.iKernelConfigFlags = 0;

	TRomImageHeader& k = rec.iPrimary;
	k.iUid1 = 0x1000007Au; k.iUid2 = 0x1000008Bu; k.iUid3 = 0x10287037u;
	k.iEntryPoint = (TLinAddr)&KernelMain;
	k.iCodeAddress = romLin;
	k.iCodeSize = k.iTextSize = (TUint32)romSize;
	k.iDataBssLinearBase = kernData;
	k.iTotalDataSize = KSvDataSize;
	k.iHeapSizeMin = (TInt)heap; k.iHeapSizeMax = (TInt)heapMax; k.iStackSize = KInitStackSize;
	k.iFlags = KRomImageFlagPrimary;
	k.iExportDir = (TLinAddr)EkernExportDir;		// for the loader: a driver file imports the kernel by ordinal
	k.iExportDirCount = (TInt)EkernExportDirCount;
	k.iPriority = EPrioritySupervisor;
	k.iS.iCaps[0] = KP64RomAllCaps; k.iS.iCaps[1] = 0;	// every defined one: a driver file must have at least these (the loader)
	k.iHardwareVariant = 0x01000000u;
	rec.iPrimaryEntry.iSize = (TUint32)romSize;
	rec.iPrimaryEntry.iAddressLin = RomVa(&rec.iPrimary);
	SetName(rec.iPrimaryEntry, "ekern");

	TRomImageHeader& v = rec.iVariant;
	v.iUid1 = 0x10000079u;
	v.iEntryPoint = (TLinAddr)&Arm64VariantEntry;
	v.iExportDirCount = 1;
	v.iExportDir = RomVa(rec.iVariantExports);
	v.iFlags = KRomImageFlagVariant;
	v.iS.iCaps[0] = 0xFFFFFFFFu; v.iS.iCaps[1] = 0xFFFFFFFFu;
	v.iHardwareVariant = 0x01000000u;
	rec.iVariantEntry.iAddressLin = RomVa(&rec.iVariant);
	SetName(rec.iVariantEntry, "ecust");

	TRomImageHeader& x = rec.iExtension;		// P::StartExtensions needs at least one
	x.iUid1 = 0x10000079u;
	x.iEntryPoint = (TLinAddr)&Arm64ExStartEntry;	// exstart: launches the secondary (hello)
	x.iFlags = KRomImageFlagExtension;
	x.iS.iCaps[0] = 0xFFFFFFFFu; x.iS.iCaps[1] = 0xFFFFFFFFu;
	x.iHardwareVariant = 0x01000000u;
	rec.iExtensionEntry.iAddressLin = RomVa(&rec.iExtension);
	SetName(rec.iExtensionEntry, "xext");

	rec.iRootList.iNumRootDirs = 1;
	rec.iRootList.iRootDir[0].iHardwareVariant = 0x01000000u;
	rec.iRootList.iRootDir[0].iAddressLin = RomVa(rec.iRootDirArea);
	rh.iRomRootDirectoryList = RomVa(&rec.iRootList);

	// euser.dll, XIP in the ROM (rombuild's job: code and its read-only data relocated in place, exports at their
	// ROM addresses). euser has no writable static data, so its data section (.got/.dynamic) stays in the ROM too.
	static SP64Info ei;
	static TUint8* euCode;
	if (_binary_euser_dll_start)
	{
	const TUint32 elen = (TUint32)(_binary_euser_dll_end - _binary_euser_dll_start);
	TInt r = P64Parse(_binary_euser_dll_start, elen, ei);
	if (r != EP64Ok || ei.iImportBlocks) { Trace("P64Parse error", (u64)(TInt64)r); Die("euser.dll: bad P64Image"); }
	euCode = RomArea + KEuserCodeOffset;
	const u32 dataOff = KEuserCodeOffset + (ei.iDataBase - ei.iCodeBase);
	if (dataOff + ei.iDataSize + ei.iBssSize > KUserRomSize || ei.iBssSize) Die("euser.dll does not fit the ROM");
	r = P64Load(_binary_euser_dll_start, ei, euCode, RomVa(euCode), RomArea + dataOff, RomVa(RomArea + dataOff));
	if (r != EP64Ok) { Trace("P64Load error", (u64)(TInt64)r); Die("euser.dll: load failed"); }
	TRomImageHeader& h = rec.iEuser;
	h.iUid1 = ei.iUid1; h.iUid2 = ei.iUid2; h.iUid3 = ei.iUid3;
	h.iEntryPoint = (TLinAddr)P64Entry(ei, RomVa(euCode));
	h.iCodeAddress = RomVa(euCode);
	h.iCodeSize = ei.iCodeSize; h.iTextSize = ei.iTextSize;
	h.iExportDir = RomVa(euCode + (ei.iExportDirOffset - ei.iCodeOffset));
	h.iExportDirCount = (TInt)ei.iExportDirCount;
	h.iFlags = 0x00000001u;	// KImageDll (f32image.h)
	h.iHardwareVariant = 0x01000000u;
	h.iS.iCaps[0] = 0xFFFFFFFFu; h.iS.iCaps[1] = 0xFFFFFFFFu;
	rec.iEuserEntry.iSize = elen;
	rec.iEuserEntry.iAddressLin = RomVa(&rec.iEuser);
	SetName(rec.iEuserEntry, "euser.dll");
	Trace("euser.dll code (ROM, user VA)", h.iCodeAddress); Trace("euser.dll exports", ei.iExportDirCount);
	}
	struct SResolve
		{
		static p64_u64 Euser(const char* aDll, p64_u32 aOrd, void*)
			{
			const char* e = "euser.dll";
			for (TInt i = 0; ; ++i) { if (aDll[i] != e[i]) return 0; if (!e[i]) break; }
			return euCode ? P64Export(euCode, ei, aOrd) : 0;
			}
		};

	// an EXE (P64Image) relocated into the ROM at aOff: its initial .data after the code; data run address =
	// KUserLocalDataBase (the first mapping a new address space gets: the .data/.bss chunk). Imports (euser.dll)
	// are resolved into the ROM code and the ROM copy of the .data, as rombuild pre-links ROM images, and the image's
	// iDllRefTable lists the DLLs it imports from.
	struct SRomExe { static void Load(SRecords& rec, const TUint8* aImg, const TUint8* aEnd, u32 aOff, u32 aLimit,
		TRomImageHeader& h, TDllRefTable& aDeps, TRomEntry& aEntry, const char* aName)
	{
	SP64Info hi;
	const TUint32 hlen = (TUint32)(aEnd - aImg);
	TInt r = P64Parse(aImg, hlen, hi);
	if (r != EP64Ok) { Trace("P64Parse error", (u64)(TInt64)r); Die("EXE: bad P64Image"); }
	TUint8* code = RomArea + aOff;
	const u32 dataOff = aOff + (hi.iDataBase - hi.iCodeBase);
	if (dataOff + hi.iDataSize + hi.iBssSize > aLimit) Die("EXE does not fit its ROM slot");
	r = P64Load(aImg, hi, code, RomVa(code), RomArea + dataOff, KUserLocalDataBase);
	if (r != EP64Ok) { Trace("P64Load error", (u64)(TInt64)r); Die("EXE: load failed"); }
	r = P64Import(aImg, hlen, hi, code, RomArea + dataOff, SResolve::Euser, NULL);
	if (r != EP64Ok) { Trace("P64Import error", (u64)(TInt64)r); Die("EXE: unresolved import"); }
	if (hi.iImportBlocks)	// rombuild's dependency table: the ROM images this one imports from (euser only)
		{
		aDeps.iFlags = 0;
		aDeps.iNumberOfEntries = 1;
		aDeps.iEntry[0] = (TRomImageHeader*)RomVa(&rec.iEuser);
		h.iDllRefTable = (TDllRefTable*)RomVa(&aDeps);
		}
	h.iUid1 = hi.iUid1; h.iUid2 = hi.iUid2; h.iUid3 = hi.iUid3;
	h.iEntryPoint = (TLinAddr)P64Entry(hi, RomVa(code));
	h.iCodeAddress = RomVa(code);
	h.iDataAddress = hi.iDataSize ? RomVa(RomArea + dataOff) : 0;
	h.iCodeSize = hi.iCodeSize; h.iTextSize = hi.iTextSize;
	h.iDataSize = hi.iDataSize; h.iBssSize = hi.iBssSize;
	h.iTotalDataSize = hi.iDataSize + hi.iBssSize;
	h.iDataBssLinearBase = KUserLocalDataBase;
	h.iHeapSizeMin = 0x1000; h.iHeapSizeMax = 0x100000; h.iStackSize = 0x2000;
	h.iPriority = EPriorityForeground;
	h.iS.iCaps[0] = 0xFFFFFFFFu; h.iS.iCaps[1] = 0xFFFFFFFFu;
	h.iHardwareVariant = 0x01000000u;
	aEntry.iSize = hlen;
	aEntry.iAddressLin = RomVa(&h);
	SetName(aEntry, aName);
	Trace(aName, h.iCodeAddress);
	} };
	if (_binary_romfiles_bin_start)	// the ROM file system (euser, hal, efsrv, efile = the secondary, ...)
		rh.iSecondaryFile = BuildRomFiles(rh, rec.iRootList);
	else {
	if (_binary_hello_exe_start)	// the kernel recipe links no hello
		SRomExe::Load(rec, _binary_hello_exe_start, _binary_hello_exe_end, KHelloCodeOffset,
			_binary_second_exe_start ? KSecondCodeOffset : (_binary_euser_dll_start ? KEuserCodeOffset : (u32)KUserRomSize),
			rec.iHello, rec.iHelloDeps, rec.iHelloEntry, "hello.exe");
	if (_binary_second_exe_start)	// a second EXE (the IPC server), started through the loader
		SRomExe::Load(rec, _binary_second_exe_start, _binary_second_exe_end, KSecondCodeOffset, KEuserCodeOffset,
			rec.iSecond, rec.iSecondDeps, rec.iSecondEntry, "l8srv.exe");
	// the ROM root directory (TRomDir: iSize, then the TRomEntry records; 8-aligned under LP64, as the iAddressLin
	// TLinAddr is). TODO: the TRomDirSortInfo that follows (FindLeafDir / BinarySearch); our loader walks it.
	{
	TRomDir& d = *(TRomDir*)rec.iRootDirArea;
	TUint8* p = (TUint8*)&d.iEntry;
	const TRomEntry* list[] = { &rec.iHelloEntry, &rec.iSecondEntry, &rec.iEuserEntry };
	for (u32 k = 0; k < sizeof(list) / sizeof(list[0]); ++k)
		{
		const TRomEntry* e = list[k];
		if (!e->iNameLength) continue;
		const u32 sz = (u32)((_FOFF(TRomEntry, iName) + 2 * e->iNameLength + 7) & ~7u);
		if (p + sz > rec.iRootDirArea + sizeof(rec.iRootDirArea)) Die("ROM root directory full");
		const TUint8* q = (const TUint8*)e;
		for (u32 i = 0; i < sz; ++i) p[i] = q[i];
		p += sz;
		}
	d.iSize = (TInt)(p - (TUint8*)&d.iEntry);
	}
	}	// the ROM

	// ---- super page
	SSuperPageBase& sp = *(SSuperPageBase*)PA2VA(superPhys);
	sp.iTotalRomSize = (TInt)KUserRomSize;
	sp.iTotalRamSize = BankEnd - BankBase;
	for (TInt b = 0; b < ExtraBanks; ++b) sp.iTotalRamSize += ExtraEnd[b] - ExtraBase[b];
	sp.iTotalRamSize += PorfEnd - PorfBase;
	sp.iPageDir = KPageDirectoryBase + ((TLinAddr)KNumOsAsids << KPageDirectoryShift);
	sp.iRamBootData = KSuperPageLinAddr + KRamTableOffset;
	sp.iRomBootData = KSuperPageLinAddr + KRomTableOffset;
	sp.iBootFlags = KBootFlagRunFromRAM;
	sp.iMachineData = KMachineConfigLinAddr;
	sp.iActiveVariant = 0x01000000u;
	sp.iPrimaryEntry = RomVa(&rec.iPrimaryEntry);
	sp.iInitialHeapSize = (TInt)heap;
	sp.iDebugPort = 0;
	sp.iRootDirList = RomVa(&rec.iRootList);
	sp.iKernelLimit = rh.iKernelLimit;
	sp.iRomHeaderPhys = urPhys;
	// A page-table page holds ONE page table here (KPtClusterSize 1; x86's holds 4), so the boot pages leave the
	// kernel no spare page tables. PageTableAllocator::Init2 maps the page-table window with permanent page tables
	// before it can allocate any: give every chunk of the window (and of the PT-info region) its page table now
	// (ClaimInitialPages adopts them), plus spare empty page tables for the free list.
	// the page-directory region: 256 user PDs + the kernel window PD = 3 chunks, one boot page table each (LP64)
	for (TLinAddr a = KPageDirectoryBase; a < KPageDirectoryEnd; a += KChunkSize)
		PageTableFor(a);
	for (TLinAddr a = KPageTableBase; a < KPageTableEnd; a += KChunkSize)
		PageTableFor(a);
	for (TLinAddr a = KPageTableInfoBase; a < KPageTableInfoEnd; a += KChunkSize)
		PageTableFor(a);
	for (TLinAddr a = KPageArraySegmentBase; a < KPageArraySegmentEnd; a += KChunkSize)
		PageTableFor(a);
	for (TInt i = 0; i < 64; ++i)
		Pt0[PtCount++] = AllocPages(1) | KPermKernel;
	// the page-table infos: 32 bytes per page table, one info page per 128 page tables (KPageTableInfoShift is mmu.h's)
	AllocAndMap(KPageTableInfoBase, (((u64)PtCount << 5) + KPageMask) & ~(u64)KPageMask, KPermKernel);
	Trace("page tables used", PtCount); Trace("RAM used by boot", AllocNext - BankBase);
	Trace("PDE page-array chunk", KernPd[(KPageArraySegmentBase - KLp64KernelVaBase) >> KChunkShift]);
	Trace("PDE PT window chunk", KernPd[(KPageTableBase - KLp64KernelVaBase) >> KChunkShift]);

	// ---- TTBR1 -> a new L1 whose first 4 entries are the kernel PD pages (the 4 GB window)
	// mapped (just above the super + CPU pages) so Mmu::Init2Common marks it in use; an unmapped page here was
	// handed out again by the RAM allocator and wiped -> every kernel access faulted at L1
	u64 l1 = AllocAndMap(KSuperPageLinAddr + (KSuperCpuPages << KPageShift), KPageSize, KPermKernel);
	for (TInt i = 0; i < 4; ++i)
		((TEntry*)PA2VA(l1))[i] = (KernPdPhys + (u64)i * KPageSize) | 0x3;
	kputs("[aboot] switching TTBR1 to the kernel page directory\n");
	__asm__ __volatile__("dsb ish; msr ttbr1_el1, %0; isb; tlbi vmalle1; dsb ish; isb" : : "r"(l1) : "memory");
	BoardOnKernelTables();
	kputs("[aboot] running on the EKA2 tables\n");
	// (the LP64 layout + the identity map): drop the bootstrap identity TTBR0 now. The kernel runs with an
	// EMPTY TTBR0 table until the scheduler loads an address space, so a pointer truncated to 32 bits faults at once
	// instead of reaching the image through the identity blocks (low 32 bits of an image VA == its PA).
	__asm__ __volatile__("dsb ish; msr ttbr0_el1, %0; isb; tlbi vmalle1; dsb ish; isb"
		: : "r"((u64)Asid0L1 - KVA_OFF) : "memory");
	kputs("[aboot] identity TTBR0 dropped: TTBR0 = ASID 0 (the ROM at KRomLinearBase only)\n");

	// ---- the kernel entry (k_entry.cpp): super page from the ROM, static ctors, this CPU's SubScheduler
	PP::InitSuperPageFromRom(KRomLinearBase, KSuperPageLinAddr);
	TInt nctor = 0;
	for (void (**c)(void) = __init_array_start; c < __init_array_end; c++, nctor++) (*c)();
	Trace("static constructors run", nctor);
	u64 mpidr; __asm__ __volatile__("mrs %0, mpidr_el1" : "=r"(mpidr));
	TSubScheduler& ss = TheSubSchedulers[0];
	ss.iSSX.iCpuId = (TUint32)(mpidr & 0xff);
	ss.iSSX.iIrqNestCount = -1;
	SubSchedulerLookupTable[mpidr & 0xff] = &ss;
	__asm__ __volatile__("msr tpidr_el1, %0" : : "r"(&ss));
	(void)InitStackGuard;

	{
	u64 t, f; __asm__ __volatile__("isb; mrs %0, cntpct_el0; mrs %1, cntfrq_el0" : "=r"(t), "=r"(f));
	kputs("[aboot] the bootstrap took "); kputdec(f ? (t - t0) * 1000 / f : 0); kputs(" ms\n");
	}
	kputs("[aboot] -> KernelMain() on the initial thread stack\n");
	BoardEnterKernel();
	__asm__ __volatile__("mov sp, %0; mov x29, xzr; bl KernelMain" : : "r"(initSp) : "memory");
	Die("KernelMain returned");
	}

/* ---- the application processors: A::InitAPs (xa_variant.cpp) -> K::InitAP (one idle thread per CPU) ->
 * NKern::BootAP here: PSCI CPU_ON starts the CPU at secondary_entry (bootstrap/smp_entry.S: EL2 -> EL1, the bootstrap
 * tables, MMU on, ap_stacks), which calls ap_main(cpu). ap_main takes the kernel's LIVE translation (CPU 0's TCR and
 * TTBR1, ASID 0's TTBR0, as kmain_high left them), the vectors, this CPU's subscheduler (tpidr_el1) and its GIC CPU
 * interface, then moves onto the idle thread's supervisor stack and calls iMain = ApMainGeneric (NKern::Init on
 * this CPU, M::Init2AP, A::Init2AP = its tick, then the idle loop). BOARD_NUM_CPUS limits the count (default 4). */
#ifndef BOARD_NUM_CPUS
#define BOARD_NUM_CPUS 4
#endif
extern "C" TInt Arm64_NumCpus() { return BOARD_NUM_CPUS < KMaxCpus ? BOARD_NUM_CPUS : KMaxCpus; }
extern "C" char secondary_entry[];
static volatile SAPBootInfo* volatile gApInfo[KMaxCpus];
static volatile u64 gApTcr, gApTtbr1, gApTtbr0;
static volatile TUint32 gApAlive;

extern "C" void ap_main(u64 aCpu)
	{
	__asm__ __volatile__("dsb ish; msr tcr_el1, %0; msr ttbr1_el1, %1; msr ttbr0_el1, %2; isb; tlbi vmalle1; dsb ish; isb"
		: : "r"(gApTcr), "r"(gApTtbr1), "r"(gApTtbr0) : "memory");
	__asm__ __volatile__("msr vbar_el1, %0; isb" : : "r"(vectors_el1));
	TSubScheduler& ss = TheSubSchedulers[aCpu];
	ss.iSSX.iIrqNestCount = -1;
	__asm__ __volatile__("msr tpidr_el1, %0" : : "r"(&ss));
	gic_init_cpu((TInt)aCpu);
	volatile SAPBootInfo* info = gApInfo[aCpu];
	const u64 sp = ((u64)info->iInitStackBase + info->iInitStackSize) & ~(u64)0xF;
	const u64 fn = (u64)info->iMain;
	__atomic_store_n(&gApAlive, 1, __ATOMIC_RELEASE);
	__asm__ __volatile__("mov sp, %0; mov x0, %1; mov x29, xzr; br %2" : : "r"(sp), "r"(info), "r"(fn) : "x0", "x29", "memory");
	for (;;) __asm__ __volatile__("wfe");
	}

TInt NKern::BootAP(volatile SAPBootInfo* aInfo)
	{
	const TInt cpu = TheScheduler.iNumCpus;		// the index NThread::Create(initial) hands out next (K::InitAP is serial)
	if (cpu >= Arm64_NumCpus())
		return KErrNotSupported;
	u64 v;
	__asm__ __volatile__("mrs %0, tcr_el1" : "=r"(v)); gApTcr = v;
	__asm__ __volatile__("mrs %0, ttbr1_el1" : "=r"(v)); gApTtbr1 = v;
	gApTtbr0 = (u64)Asid0L1 - KVA_OFF;
	gApInfo[cpu] = aInfo;
	gApAlive = 0;
	__asm__ __volatile__("dsb sy" : : : "memory");
	const u64 entry = (u64)secondary_entry - KVA_OFF;
	kputs("[smp] BootAP: cpu "); kputdec((u64)cpu); kputs(" (MPIDR aff0 "); kputdec(aInfo->iCpu); kputs(") PSCI CPU_ON at ");
	kputhex(entry); kputs("\n");
	const TUint64 r = PsciCall(KPsciCpuOn64, aInfo->iCpu, entry, (TUint64)cpu);
	if (r)
		{
		kputs("[smp] BootAP: CPU_ON returned "); kputhex(r); kputs("\n");
		return KErrGeneral;
		}
	for (TInt i = 0; i < 1000 && !__atomic_load_n(&gApAlive, __ATOMIC_ACQUIRE); ++i)
		Kern::NanoWait(1000000);
	if (!__atomic_load_n(&gApAlive, __ATOMIC_ACQUIRE))
		{
		kputs("[smp] BootAP: cpu "); kputdec((u64)cpu); kputs(" did not start\n");
		return KErrTimedOut;
		}
	kputs("[smp] BootAP: cpu "); kputdec((u64)cpu); kputs(" is up on the kernel tables\n");
	return KErrNone;
	}

#ifdef ARM64_HEADLESS
/* ---- the interrupt list of the serial monitor (core os/src/phemon/phmon.h): the counts and handlers above. A board
 * names its own lines with Arm64BoardIrqName. */
#include <phmon.h>
extern "C" const char* Arm64BoardIrqName(TInt aId) __attribute__((weak));
extern "C" TInt PhMonBoardIrq(TPhMonIrq& aIrq)
	{
	for (TInt id = aIrq.iId < 0 ? 0 : aIrq.iId; id < 256; ++id)
		{
		const TBool bound = id >= 32 && id < 32 + KSpiCount && SpiHandlers[id - 32].iIsr;
		if (!bound && !gIrqById[id])
			continue;
		const char* n = id == SYSTICK_INTID ? "system tick" : id == TIMESLICE_INTID ? "time slice" : id == RESCHED_IPI_VECTOR ? "reschedule"
			: id == GENERIC_IPI_VECTOR ? "cross-CPU call" : &Arm64BoardIrqName ? Arm64BoardIrqName(id) : 0;
		aIrq.iId = id; aIrq.iCount = gIrqById[id]; aIrq.iBound = bound || id < 32;
		for (TInt c = 0; n && n[c] && c < (TInt)sizeof(aIrq.iName) - 1; ++c)
			aIrq.iName[c] = (TText8)n[c];
		return KErrNone;
		}
	return KErrNotFound;
	}
#endif
