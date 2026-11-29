/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

// psci.h -- PSCI calls through the platform's conduit (SMC to EL3 firmware, or HVC to a hypervisor). aboot.cpp
// sets gPsciConduit at boot: the device tree's /psci "method" when the loader passed one, else the board header's
// BOARD_PSCI_CONDUIT (EPsciSmc / EPsciHvc), else none -- then a call returns PSCI NOT_SUPPORTED (-1) and the
// caller reports it. The architecture layer names no conduit of its own.
// Provenance: basis: PSCI DEN0022 (function ids, the SMC32/SMC64 calling convention, NOT_SUPPORTED); the devicetree
//   binding's "method" property. derived: new code (Phorepoc).
#ifndef __PHE_ARM64_PSCI_H__
#define __PHE_ARM64_PSCI_H__
enum TPsciConduit { EPsciNone = 0, EPsciSmc = 1, EPsciHvc = 2 };
extern "C" volatile TUint32 gPsciConduit;		// aboot.cpp
const TUint64 KPsciSystemOff = 0x84000008u, KPsciSystemReset = 0x84000009u, KPsciCpuOn64 = 0xC4000003u;
static inline TUint64 PsciCall(TUint64 aFn, TUint64 a1 = 0, TUint64 a2 = 0, TUint64 a3 = 0)
	{
	register TUint64 x0 __asm__("x0") = aFn;
	register TUint64 x1 __asm__("x1") = a1;
	register TUint64 x2 __asm__("x2") = a2;
	register TUint64 x3 __asm__("x3") = a3;
	if (gPsciConduit == EPsciSmc)
		__asm__ __volatile__("smc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3) : : "memory");
	else if (gPsciConduit == EPsciHvc)
		__asm__ __volatile__("hvc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3) : : "memory");
	else
		return (TUint64)-1;			// NOT_SUPPORTED: no conduit known
	return x0;
	}
#endif
