// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0
// hyp_test.cpp -- host test of the hypervisor's plain logic: the stage 2 tables (stage2.h, checked with a walker of its
// own written from the descriptor format) and the guest interrupt controller (vgic2.h, run against a model of the
// hardware CPU interface). Run: tests/hyp/run.sh
// Provenance: basis: Arm ARM (DDI 0487) stage 2 descriptors; GICv2 (IHI 0048B). derived: new code (Phorepoc).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>
#include "stage2.h"
#include "vgic2.h"

static int gFails, gChecks;
#define CHECK(c) do { ++gChecks; if (!(c)) { ++gFails; printf("FAIL %s:%d %s\n", __func__, __LINE__, #c); } } while (0)

// ---- stage 2
struct Pool { std::map<THvU64, std::vector<THvU64>*> pages; THvU64 next = 0x80000000; int left = 1 << 20; };
static THvU64* PoolAlloc(void* c, THvU64& pa)
	{
	Pool* p = (Pool*)c;
	if (!p->left) return 0;
	--p->left; pa = p->next; p->next += 0x3000;			// not contiguous
	return (p->pages[pa] = new std::vector<THvU64>(512))->data();
	}
static THvU64* PoolVa(void* c, THvU64 pa) { Pool* p = (Pool*)c; return p->pages.count(pa) ? p->pages[pa]->data() : 0; }

// the CPU's walk, independent of the builder: level 1 start, 4 KB granule. Returns the descriptor and the size it maps
static bool Walk(Pool& p, THvU64 root, THvU64 ipa, THvU64& pa, THvU64& desc, THvU64& size)
	{
	THvU64 t = root;
	for (int level = 1; level <= 3; ++level)
		{
		const int shift = level == 1 ? 30 : level == 2 ? 21 : 12;
		if (!p.pages.count(t)) { CHECK(!"table address"); return false; }
		desc = (*p.pages[t])[(ipa >> shift) & 511];
		if (!(desc & 1)) return false;
		const bool leaf = level == 3 ? (desc & 2) != 0 : !(desc & 2);
		if (level == 3 && !(desc & 2)) return false;		// reserved encoding = a fault
		if (leaf)
			{
			size = 1ull << shift;
			CHECK(!((desc & 0xFFFFFFFFF000ull) & (size - 1)));	// output aligned to the block
			CHECK(desc & (1ull << 10));						// the access flag (no hardware management in ARMv8.0)
			pa = (desc & 0xFFFFFFFFF000ull & ~(size - 1)) | (ipa & (size - 1));
			return true;
			}
		t = desc & 0xFFFFFFFFF000ull;
		}
	return false;
	}

static void Stage2()
	{
	Pool p; THvStage2 s;
	SHvPages pg = { PoolAlloc, PoolVa, &p };
	CHECK(s.Init(pg) == KS2Ok);
	THvU64 pa, d, sz;
	CHECK(!Walk(p, s.RootPa(), 0x40000000, pa, d, sz));
	// 2 MB blocks inside a range with unaligned ends
	CHECK(s.Map(0x401FF000, 0x901FF000, 0x402000, KS2Ram) == KS2Ok);
	CHECK(Walk(p, s.RootPa(), 0x401FF123, pa, d, sz) && pa == 0x901FF123 && sz == 0x1000);
	CHECK(Walk(p, s.RootPa(), 0x40200000, pa, d, sz) && pa == 0x90200000 && sz == 0x200000);
	CHECK(Walk(p, s.RootPa(), 0x405FFFFF, pa, d, sz) && pa == 0x905FFFFF && sz == 0x200000);
	CHECK(Walk(p, s.RootPa(), 0x40600FFF, pa, d, sz) && pa == 0x90600FFF && sz == 0x1000);
	CHECK(!Walk(p, s.RootPa(), 0x40601000, pa, d, sz) && !Walk(p, s.RootPa(), 0x401FE000, pa, d, sz));
	CHECK(((d = 0), Walk(p, s.RootPa(), 0x40200000, pa, d, sz)) && ((d >> 2) & 15) == 15 && ((d >> 6) & 3) == 3 && ((d >> 8) & 3) == 3);
	// a guest address whose block alignment differs from the physical one: pages only
	CHECK(s.Map(0x80000000, 0xA0001000, 0x200000, KS2RamRo) == KS2Ok);
	CHECK(Walk(p, s.RootPa(), 0x80000000, pa, d, sz) && pa == 0xA0001000 && sz == 0x1000 && ((d >> 6) & 3) == 1);
	CHECK(Walk(p, s.RootPa(), 0x801FF000, pa, d, sz) && pa == 0xA0200000);
	// a device: device memory, never executed
	CHECK(s.Map(0x08010000, 0x01C86000, 0x2000, KS2Device) == KS2Ok);
	CHECK(Walk(p, s.RootPa(), 0x08011004, pa, d, sz) && pa == 0x01C87004 && ((d >> 2) & 15) == 1 && (d >> 54 & 1));
	// refused: unaligned, outside, over something else; the same again is fine
	CHECK(s.Map(0x100, 0, 0x1000, KS2Ram) == KS2Argument && s.Map(0, 0, 0, KS2Ram) == KS2Argument);
	CHECK(s.Map(KS2IpaSize - 0x1000, 0, 0x2000, KS2Ram) == KS2Argument && s.Map(KS2IpaSize, 0, 0x1000, KS2Ram) == KS2Argument);
	CHECK(s.Map(0x08010000, 0x01C86000, 0x2000, KS2Device) == KS2Ok);
	CHECK(s.Map(0x08010000, 0x01C88000, 0x1000, KS2Device) == KS2Exists);
	CHECK(s.Map(0x40300000, 0x70000000, 0x1000, KS2Ram) == KS2Exists);		// a page inside a block
	CHECK(s.Map(KS2IpaSize - 0x1000, 0x50000000, 0x1000, KS2Ram) == KS2Ok);	// the last page
	CHECK(Walk(p, s.RootPa(), KS2IpaSize - 1, pa, d, sz) && pa == 0x50000FFF);
	// unmap
	CHECK(s.Unmap(0x40300000, 0x1000) == KS2Argument);						// would cut a block
	CHECK(Walk(p, s.RootPa(), 0x40300000, pa, d, sz));
	CHECK(s.Unmap(0x401FF000, 0x201000) == KS2Ok);
	CHECK(!Walk(p, s.RootPa(), 0x401FF000, pa, d, sz) && !Walk(p, s.RootPa(), 0x40200000, pa, d, sz) && Walk(p, s.RootPa(), 0x40400000, pa, d, sz));
	CHECK(s.Unmap(0x100000000ull, 0x40000000) == KS2Ok);					// nothing there
	THvU64 at;
	CHECK(s.Lookup(0x40412345, pa, at) == KS2Ok && pa == 0x90412345 && at == KS2Ram && s.Lookup(0x40200000, pa, at) == KS2NotFound);
	// no memory: an error, and what was there still translates
	p.left = 0;
	CHECK(s.Map(0x2000000000ull, 0x60000000, 0x1000, KS2Ram) == KS2NoMemory);
	CHECK(Walk(p, s.RootPa(), 0x40400000, pa, d, sz));
	// random page maps against a plain map
	Pool q; THvStage2 r; SHvPages pq = { PoolAlloc, PoolVa, &q };
	r.Init(pq); std::map<THvU64, THvU64> want; srand(1);
	for (int i = 0; i < 4000; ++i)
		{
		const THvU64 ipa = (THvU64)(rand() % 3000) << 12, x = (THvU64)(rand() & 0xFFFFF) << 12;
		if (rand() % 3) { const int e = r.Map(ipa, x, 0x1000, KS2Ram); CHECK(e == (want.count(ipa) && want[ipa] != x ? KS2Exists : KS2Ok)); want.emplace(ipa, x); }
		else { CHECK(r.Unmap(ipa, 0x1000) == KS2Ok); want.erase(ipa); }
		}
	for (THvU64 a = 0; a < 3000ull << 12; a += 0x1000)
		CHECK(want.count(a) ? Walk(q, r.RootPa(), a, pa, d, sz) && pa == want[a] : !Walk(q, r.RootPa(), a, pa, d, sz));
	for (Pool* o : { &p, &q }) for (auto& e : o->pages) delete e.second;
	}

// ---- the interrupt controller. The hardware side: list registers, acknowledge, EOI (EOImode 0), as GICV does it
struct Hw
	{
	THvU32 lr[KVgicMaxLr]; int n; bool maint;
	// the highest priority pending one, if nothing of equal or higher priority is active
	int Ack(int* src = 0)
		{
		int best = -1; unsigned running = 32;
		for (int i = 0; i < n; ++i) if ((lr[i] & KLrActive) && (lr[i] >> KLrPrioShift & 31) < running) running = lr[i] >> KLrPrioShift & 31;
		for (int i = 0; i < n; ++i)
			if ((lr[i] & (KLrPending | KLrActive)) == KLrPending && (lr[i] >> KLrPrioShift & 31) < running
				&& (best < 0 || (lr[i] >> KLrPrioShift & 31) < (lr[best] >> KLrPrioShift & 31))) best = i;
		if (best < 0) return 1023;
		lr[best] = (lr[best] & ~KLrPending) | KLrActive;
		if (src) *src = lr[best] >> KLrCpuShift & 7;
		return lr[best] & 0x3FF;
		}
	bool Eoi(int id)
		{
		for (int i = 0; i < n; ++i)
			if ((lr[i] & KLrActive) && (int)(lr[i] & 0x3FF) == id) { lr[i] &= ~KLrActive; if (lr[i] & KLrEoiMaint) maint = true; return true; }
		return false;
		}
	};
static bool Enter(TVgic2& g, int cpu, Hw& h, int numLr = 4) { bool more; h.maint = false; h.n = g.Flush(cpu, h.lr, numLr, more); return more; }
static void Leave(TVgic2& g, int cpu, Hw& h) { g.Sync(cpu, h.lr, h.n); }

static void Vgic()
	{
	TVgic2 g; Hw h; int src;
	g.Init(2);
	CHECK(g.Read(0, 4, 4) == ((KVgicIrqs / 32 - 1) | (1 << 5)) && g.Read(0, 0xFE8, 4) == 0x2B);
	// disabled distributor, disabled interrupt, then both on
	CHECK(g.SetLine(0, 27, true) == 1);
	CHECK(!g.HasPending(0)); Enter(g, 0, h); CHECK(h.n == 0);
	g.Write(0, 0, 4, 1); CHECK(!g.HasPending(0));
	g.Write(0, 0x100, 4, 1u << 27);
	CHECK(g.HasPending(0) && !g.HasPending(1));
	CHECK(g.Read(0, 0x100, 4) == ((1u << 27) | 0xFFFF) && g.Read(1, 0x100, 4) == 0xFFFF && g.Read(0, 0x200, 4) == 1u << 27);
	// a level: taken, still high at the EOI -> maintenance -> taken again; low -> gone
	Enter(g, 0, h); CHECK(h.n == 1 && h.Ack() == 27 && h.Ack() == 1023);
	Leave(g, 0, h); CHECK(!g.HasPending(0) && g.InFlight(0, 27)); Enter(g, 0, h);	// an exit in the handler: stays active
	CHECK(h.n == 1 && h.Ack() == 1023 && h.Eoi(27) && h.maint);
	Leave(g, 0, h); CHECK(g.HasPending(0)); Enter(g, 0, h); CHECK(h.Ack() == 27);
	g.SetLine(0, 27, false); CHECK(h.Eoi(27)); Leave(g, 0, h); CHECK(!g.HasPending(0) && !g.InFlight(0, 27));
	Enter(g, 0, h); CHECK(h.n == 0);
	// a level that drops before it is taken is withdrawn
	g.SetLine(0, 27, true); Enter(g, 0, h); Leave(g, 0, h); g.SetLine(0, 27, false); Enter(g, 0, h); CHECK(h.n == 0); Leave(g, 0, h);
	// an SPI: edge, latched while it is low again, routed to its target
	g.Write(0, 0xC08, 4, 2u << 10);						// id 37 edge
	CHECK(g.Read(0, 0xC08, 4) == 2u << 10);
	g.Write(0, 0x104, 4, 1u << 5);
	CHECK(g.SetLine(0, 37, true) == 0);					// no target: nobody
	g.SetLine(0, 37, false);
	CHECK(!g.HasPending(0) && !g.HasPending(1));
	CHECK(g.Write(0, 0x825, 1, 2) == 2 && g.Read(0, 0x824, 4) == 0x200);
	CHECK(!g.HasPending(0) && g.HasPending(1));
	Enter(g, 1, h); CHECK(h.Ack() == 37);
	g.SetLine(0, 37, true); g.SetLine(0, 37, false);		// again while it is active
	Leave(g, 1, h); Enter(g, 1, h); CHECK(h.n == 1 && h.Ack() == 1023 && h.Eoi(37) && h.maint);	// the EOI must come back to us
	Leave(g, 1, h); CHECK(g.HasPending(1)); Enter(g, 1, h); CHECK(h.Ack() == 37 && h.Eoi(37)); Leave(g, 1, h); CHECK(!g.HasPending(1));
	// SGIs: each sender counts once, the sender is in the acknowledge
	CHECK(g.Write(0, 0xF00, 4, (2u << 16) | 3) == 2 && g.Write(1, 0xF00, 4, (2u << 24) | 3) == 2);
	CHECK(g.Read(1, 0xF20, 4) == 3u << 24);
	int seen = 0;
	for (int i = 0; i < 2; ++i) { Enter(g, 1, h); CHECK(h.Ack(&src) == 3); seen |= 1 << src; CHECK(h.Eoi(3) && (i || h.maint)); Leave(g, 1, h); }
	CHECK(seen == 3 && !g.HasPending(1));
	CHECK(g.Write(0, 0xF00, 4, (1u << 24) | 4) == 2 && g.HasPending(1) && !g.HasPending(0));	// all but self
	g.Write(1, 0xF14, 4, 0xFF); CHECK(!g.HasPending(1));		// CPENDSGIR
	// priority order, and more interrupts than list registers
	for (int i = 40; i < 50; ++i) { g.Write(0, 0x400 + i, 1, (50 - i) << 3); g.Write(0, 0x800 + i, 1, 1); g.SetLine(0, i, true); }
	g.Write(0, 0x104, 4, 0x3FF << 8);
	CHECK(g.Read(0, 0x428, 4) == 0x38404850u);
	int last = 50, got = 0;
	for (int round = 0; round < 10 && g.HasPending(0); ++round)
		{
		const bool more = Enter(g, 0, h); CHECK(more == (10 - got > 4));
		for (int id; (id = h.Ack()) != 1023; ++got) { CHECK(id == last - 1); last = id; g.SetLine(0, id, false); CHECK(h.Eoi(id)); }
		Leave(g, 0, h);
		}
	CHECK(got == 10);
	// soft pending of a level interrupt is served once (ISPENDR), and ICPENDR takes it back
	g.Write(0, 0x204, 4, 1u << 8); Enter(g, 0, h); Leave(g, 0, h); CHECK(g.HasPending(0));		// (an exit before it is taken)
	Enter(g, 0, h); CHECK(h.Ack() == 40 && h.Eoi(40)); Leave(g, 0, h); CHECK(!g.HasPending(0));
	g.Write(0, 0x204, 4, 1u << 8); g.Write(0, 0x284, 4, 1u << 8); CHECK(!g.HasPending(0));
	// disable
	g.SetLine(0, 41, true); g.Write(0, 0x184, 4, 1u << 9); CHECK(!g.HasPending(0) && (g.Read(0, 0x204, 4) & (1u << 9)));

	// random: no edge is lost and none is invented, with exits at any point and 2 list registers for 12 interrupts
	g.Init(1); g.Write(0, 0, 4, 1); g.Write(0, 0x104, 4, 0xFFF); srand(2);
	for (int i = 0; i < 12; ++i) { g.Write(0, 0x820 + i, 1, 1); g.Write(0, 0x420 + i, 1, (rand() % 16) << 3); }
	g.Write(0, 0xC08, 4, 0xAAAAAA);
	int owed[12] = {}, stack[64], sp = 0;
	Enter(g, 0, h, 2);
	for (int step = 0; step < 200000; ++step)
		{
		const int what = step > 199000 ? 1 + rand() % 3 : rand() % 5;
		if (what == 0 || what == 4)
			{
			Leave(g, 0, h);
			const int i = rand() % 12;
			owed[i] = 1; g.SetLine(0, 32 + i, true); g.SetLine(0, 32 + i, false);
			Enter(g, 0, h, 2);
			}
		else if (what == 1)
			{
			const int id = h.Ack();
			if (id != 1023) { CHECK(owed[id - 32] == 1); owed[id - 32] = 0; stack[sp++] = id; }
			}
		else if (what == 2 && sp)
			{
			CHECK(h.Eoi(stack[sp - 1])); --sp;
			if (h.maint) { Leave(g, 0, h); Enter(g, 0, h, 2); }
			}
		else if (what == 3) { Leave(g, 0, h); Enter(g, 0, h, 2); }
		}
	Leave(g, 0, h);
	for (int i = 0; i < 12; ++i) CHECK(!owed[i]);
	CHECK(sp == 0 && !g.HasPending(0));
	}

int main()
	{
	Stage2();
	Vgic();
	printf("%s: %d checks, %d failures\n", gFails ? "HYP TEST FAIL" : "HYP TEST PASS", gChecks, gFails);
	return gFails != 0;
	}
