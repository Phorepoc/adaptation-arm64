// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0
// vgic2.h -- a guest's GICv2 interrupt controller: the distributor in software, the CPU interface in hardware (GICV, fed
// through the list registers of GICH). Pure logic: no kernel calls and no device access, so the host unit test compiles
// this file; the caller holds the machine's lock around every call and moves the list registers to and from GICH.
//
// Flush before a run picks what the guest should see into the list registers; Sync after it folds them back, so between
// runs all state is here. Level-triggered lines: the list register asks for a maintenance interrupt at the guest's EOI,
// and the line is sampled again then. Everything is group 0, as a guest that is not told of security states programs it.
// Provenance: basis: the GICv2 architecture specification (IHI 0048B), 4.3 (distributor registers), 5.3 (GICH).
//   derived: new code (Phorepoc). not-read: KVM (GPL).
#ifndef __PHE_HYP_VGIC2_H__
#define __PHE_HYP_VGIC2_H__

typedef unsigned int THvU32;

const int KVgicIrqs = 96;			// SGIs 0-15, PPIs 16-31, SPIs 32-95
const int KVgicMaxCpus = 8;
const int KVgicMaxLr = 16;

// GICH_LR<n>
const THvU32 KLrPending = 1u << 28, KLrActive = 1u << 29, KLrEoiMaint = 1u << 19;
const int KLrCpuShift = 10, KLrPrioShift = 23;

class TVgic2
	{
public:
	void Init(int aCpus)
		{
		unsigned char* p = (unsigned char*)this;
		for (unsigned i = 0; i < sizeof(*this); ++i) p[i] = 0;
		iCpus = aCpus;
		for (int c = 0; c < KVgicMaxCpus; ++c)
			for (int i = 0; i < 32; ++i) { Irq(c, i).iEdge = i < 16; Irq(c, i).iTargets = (unsigned char)(1 << c); }
		for (int i = 0; i < 16; ++i)
			for (int c = 0; c < KVgicMaxCpus; ++c) Irq(c, i).iEnabled = 1;
		}

	// a line changes (SPIs: aCpu is ignored). The result: the CPUs that may now have something to take
	THvU32 SetLine(int aCpu, int aId, bool aLevel)
		{
		if (aId < 16 || aId >= KVgicIrqs) return 0;
		TIrq& q = Irq(aCpu, aId);
		if (aLevel && !q.iLine && q.iEdge) q.iPending = 1;
		q.iLine = aLevel;
		return aLevel ? Where(aCpu, aId) : 0;
		}

	// is there an interrupt this CPU would be given?
	bool HasPending(int aCpu)
		{
		if (!iEnabled) return false;
		for (int i = 0; i < KVgicIrqs; ++i)
			{
			TIrq& q = Irq(aCpu, i);
			if (Deliverable(aCpu, i, q) && !q.iActive) return true;
			}
		return false;
		}

	// is this interrupt with the guest now (pending or active)?
	bool InFlight(int aCpu, int aId) { TIrq& q = Irq(aCpu, aId); return q.iActive || q.iPending || (!q.iEdge && q.iLine); }

	// aMore: something did not fit, ask for a maintenance interrupt when no list register is pending any more
	int Flush(int aCpu, THvU32* aLr, int aNumLr, bool& aMore)
		{
		int n = 0;
		aMore = false;
		for (int i = 0; i < aNumLr; ++i) aLr[i] = 0;
		for (int i = 0; i < KVgicIrqs && n < aNumLr; ++i)		// the active ones first: their EOI must find a list register
			if (Irq(aCpu, i).iActive && Owner(aCpu, i)) { aLr[n] = MakeLr(aCpu, i, true, n); ++n; }
		if (!iEnabled) return n;
		unsigned char taken[KVgicIrqs];
		for (int i = 0; i < KVgicIrqs; ++i) taken[i] = 0;
		for (;;)
			{
			int best = -1;
			for (int i = 0; i < KVgicIrqs; ++i)
				{
				TIrq& q = Irq(aCpu, i);
				if (!taken[i] && !q.iActive && Deliverable(aCpu, i, q) && (best < 0 || q.iPrio < Irq(aCpu, best).iPrio)) best = i;
				}
			if (best < 0) return n;
			if (n == aNumLr) { aMore = true; return n; }
			taken[best] = 1;
			aLr[n] = MakeLr(aCpu, best, false, n); ++n;
			}
		}

	void Sync(int aCpu, const THvU32* aLr, int aUsed)
		{
		for (int k = 0; k < aUsed; ++k)
			{
			const THvU32 lr = aLr[k];
			const int id = iGiven[aCpu][k] & 0x3FF, src = (iGiven[aCpu][k] >> 16) & 7;
			TIrq& q = Irq(aCpu, id);
			q.iActive = (lr & KLrActive) != 0;
			if (q.iActive) { q.iActiveCpu = (unsigned char)aCpu; q.iActiveSrc = (unsigned char)src; }
			if (id < 16)
				{ if (lr & KLrPending) q.iSgiFrom |= (unsigned char)(1 << src); }
			else if ((lr & KLrPending) && (q.iEdge || (iGiven[aCpu][k] & KGivenLatched)))
				q.iPending = 1;							// not taken yet (a level comes from the line itself)
			}
		}

	// the distributor's registers. aSize 1, 2, 4. aKick: the CPUs to interrupt because of a write
	THvU32 Read(int aCpu, THvU32 aOff, int aSize)
		{
		if (aOff >= 0x400 && aOff < 0xC00)			// byte registers: priority, targets
			{
			THvU32 v = 0;
			for (int b = 0; b < aSize; ++b)
				{
				const THvU32 o = aOff + b;
				const int id = (int)(o & 0x3FF);
				if (id >= KVgicIrqs) continue;
				TIrq& q = Irq(aCpu, id);
				v |= (THvU32)(o < 0x800 ? q.iPrio : (iCpus > 1 ? q.iTargets : 0)) << (8 * b);
				}
			return v;
			}
		const THvU32 r = aOff & ~3u;
		THvU32 v = 0;
		if (r == 0) v = iEnabled;
		else if (r == 4) v = (KVgicIrqs / 32 - 1) | ((THvU32)(iCpus - 1) << 5);
		else if (r == 8) v = 0x43B;					// IIDR: implementer Arm
		else if (r >= 0x100 && r < 0x400)
			{
			const int base = (int)(r & 0x7F) * 8;
			for (int i = 0; i < 32 && base + i < KVgicIrqs; ++i)
				{
				TIrq& q = Irq(aCpu, base + i);
				const bool b = r < 0x200 ? q.iEnabled : r < 0x300 ? (q.iPending || q.iSgiFrom || (!q.iEdge && q.iLine)) : q.iActive;
				if (b) v |= 1u << i;
				}
			}
		else if (r >= 0xC00 && r < 0xD00)
			{
			const int base = (int)(r - 0xC00) * 4;
			for (int i = 0; i < 16 && base + i < KVgicIrqs; ++i)
				if (Irq(aCpu, base + i).iEdge) v |= 2u << (2 * i);
			}
		else if (r >= 0xF10 && r < 0xF30)
			for (int b = 0; b < 4; ++b) v |= (THvU32)Irq(aCpu, (int)(r & 0xF) + b).iSgiFrom << (8 * b);
		else if (r == 0xFE8) v = 0x2B;				// ICPIDR2: architecture version 2
		v >>= 8 * (aOff & 3);
		return aSize == 4 ? v : v & ((1u << (8 * aSize)) - 1);
		}

	THvU32 Write(int aCpu, THvU32 aOff, int aSize, THvU32 aVal)
		{
		THvU32 kick = 0;
		if (aOff >= 0x400 && aOff < 0xC00)
			{
			for (int b = 0; b < aSize; ++b)
				{
				const THvU32 o = aOff + b;
				const int id = (int)(o & 0x3FF);
				if (id >= KVgicIrqs) continue;
				if (o < 0x800) Irq(aCpu, id).iPrio = (unsigned char)((aVal >> (8 * b)) & 0xF8);		// 5 bits, as the list registers
				else if (id >= 32)
					{ Irq(aCpu, id).iTargets = (unsigned char)((aVal >> (8 * b)) & ((1 << iCpus) - 1)); kick |= Where(aCpu, id); }
				}
			return kick;
			}
		if (aSize != 4) return 0;
		if (aOff == 0) { iEnabled = aVal & 1; return iEnabled ? (1u << iCpus) - 1 : 0; }
		if (aOff >= 0x100 && aOff < 0x400)
			{
			const int base = (int)(aOff & 0x7F) * 8;
			const bool set = !(aOff & 0x80);
			for (int i = 0; i < 32 && base + i < KVgicIrqs; ++i)
				{
				if (!(aVal & (1u << i))) continue;
				const int id = base + i;
				TIrq& q = Irq(aCpu, id);
				if (aOff < 0x200) { if (id >= 16) q.iEnabled = set; }
				else if (aOff < 0x300) { if (id >= 16) q.iPending = set; }
				else { q.iActive = set; q.iActiveCpu = (unsigned char)aCpu; }
				if (set) kick |= Where(aCpu, id);
				}
			return kick;
			}
		if (aOff >= 0xC00 && aOff < 0xD00)
			{
			const int base = (int)(aOff - 0xC00) * 4;
			for (int i = 0; i < 16 && base + i < KVgicIrqs; ++i)
				if (base + i >= 16) Irq(aCpu, base + i).iEdge = (aVal >> (2 * i + 1)) & 1;
			return 0;
			}
		if (aOff == 0xF00)							// SGIR
			{
			const THvU32 all = (1u << iCpus) - 1, me = 1u << aCpu;
			const int f = (aVal >> 24) & 3, id = aVal & 0xF;
			const THvU32 to = f == 0 ? (aVal >> 16) & all : f == 1 ? all & ~me : f == 2 ? me : 0;
			for (int c = 0; c < iCpus; ++c)
				if (to & (1u << c)) Irq(c, id).iSgiFrom |= (unsigned char)me;
			return to;
			}
		if (aOff >= 0xF10 && aOff < 0xF30)
			for (int b = 0; b < 4; ++b)
				{
				TIrq& q = Irq(aCpu, (int)(aOff & 0xF) + b);
				const unsigned char m = (unsigned char)(aVal >> (8 * b));
				if (aOff < 0xF20) q.iSgiFrom &= (unsigned char)~m; else { q.iSgiFrom |= m; if (m) kick |= 1u << aCpu; }
				}
		return kick;
		}
private:
	struct TIrq
		{
		unsigned char iEnabled, iPending, iLine, iActive, iEdge, iPrio, iTargets, iSgiFrom, iActiveCpu, iActiveSrc;
		};
	TIrq& Irq(int aCpu, int aId) { return aId < 32 ? iPriv[aCpu][aId] : iSpi[aId - 32]; }
	// an SPI goes to one CPU: the lowest of its targets
	bool Owner(int aCpu, int aId)
		{
		if (aId < 32) return true;
		TIrq& q = Irq(aCpu, aId);
		return q.iActive ? q.iActiveCpu == aCpu : Lowest(q.iTargets) == aCpu;
		}
	THvU32 Where(int aCpu, int aId)
		{
		if (aId < 32) return 1u << aCpu;
		const int c = Lowest(Irq(aCpu, aId).iTargets);
		return c < 0 ? 0 : 1u << c;
		}
	static int Lowest(unsigned aMask) { for (int c = 0; c < KVgicMaxCpus; ++c) if (aMask & (1u << c)) return c; return -1; }
	bool Deliverable(int aCpu, int aId, const TIrq& q)
		{ return q.iEnabled && (q.iPending || q.iSgiFrom || (!q.iEdge && q.iLine)) && Owner(aCpu, aId); }
	THvU32 MakeLr(int aCpu, int aId, bool aActive, int aSlot)
		{
		TIrq& q = Irq(aCpu, aId);
		THvU32 lr = (THvU32)aId | (THvU32)(q.iPrio >> 3) << KLrPrioShift;
		int src = 0;
		THvU32 latched = 0;
		if (aId < 16) src = aActive ? q.iActiveSrc : Lowest(q.iSgiFrom);
		if (aActive) lr |= KLrActive;
		else
			{
			lr |= KLrPending;
			if (aId < 16) q.iSgiFrom &= (unsigned char)~(1 << src);	// (it is in the list register now; Sync puts it back)
			else { if (q.iPending) latched = KGivenLatched; q.iPending = 0; }
			}
		if (aId < 16)
			{
			lr |= (THvU32)src << KLrCpuShift;
			if (aActive || q.iSgiFrom) lr |= KLrEoiMaint;		// another sender waits: one source per list register
			}
		else if (!q.iEdge || (aActive && q.iPending)) lr |= KLrEoiMaint;
		iGiven[aCpu][aSlot] = (THvU32)aId | (THvU32)src << 16 | latched;
		return lr;
		}
	static const THvU32 KGivenLatched = 1u << 31;
	int iCpus;
	THvU32 iEnabled;
	TIrq iPriv[KVgicMaxCpus][32];
	TIrq iSpi[KVgicIrqs - 32];
	THvU32 iGiven[KVgicMaxCpus][KVgicMaxLr];		// what each list register held at the Flush
	};
#endif
