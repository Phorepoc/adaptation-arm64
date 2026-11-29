// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// am_power.cpp -- round 7: the AArch64 LP64 board's power controller. Without one,
// DPowerManager::PowerDown dereferenced a NULL iPowerController (SSM's shutdown list -> cmdpoweroff -> Power::PowerDown).
// Off = PSCI SYSTEM_OFF, restart = PSCI SYSTEM_RESET, through QEMU virt's conduit (the DT's psci "method" is "smc" with
// virtualization=on; read once from the dumped DT, not parsed at run time -- STAND-IN for a DT reader on real boards).
// Standby returns at once (no wakeup source to sleep on), as the x86 board's DX64PowerController does.
// Provenance: basis: the x86 board's xk_power.cpp (ours: the DPowerController / DPowerHandler shape), PSCI DEN0022
//   (SYSTEM_OFF 0x84000008, SYSTEM_RESET 0x84000009). derived: our own. not-read: Linux psci.c (GPL).
#include <kernel/kern_priv.h>
#include <kernel/kpower.h>

static void __attribute__((noreturn)) Psci(TUint64 aFn)
	{
	NKern::DisableAllInterrupts();
	register TUint64 x0 __asm__("x0") = aFn;
	__asm__ __volatile__("smc #0" : "+r"(x0) : : "memory");
	for (;;) __asm__ __volatile__("wfi");		// PSCI did not take it
	}

extern "C" void Arm64BoardFatal(const char* aCat, TInt aCatLen, TInt aFault);
class DA64PowerController : public DPowerController
	{
public:
	void CpuIdle() {}
	void EnableWakeupEvents() { WakeupEvent(); }	// nothing to sleep on: "one occurred"
	void DisableWakeupEvents() {}
	void AbsoluteTimerExpired() {}
	void PowerDown(TTimeK /*aWakeupTime*/)
		{
		if (iTargetState == EPwStandby)
			return;
		const TBool off = (iTargetState == EPwOff);
		Kern::Printf("[power] %s (PSCI)", off ? "switch off" : "restart");
		// (P64-14) the SD log first: a restart (a critical thread's death) cut the log at the last tick flush (boots
		// 3182-3189 ended 1 s before the c32exe panic's restart)
		_LIT8(KRestart, "restart");
		if (!off)
			Arm64BoardFatal((const char*)KRestart().Ptr(), KRestart().Length(), 0);
#ifdef PHE_BOARD_OFF_RESETS
		// (P64-15) a board whose trial boots must return to the golden slot (PHE_BOARD_OFF_RESETS): a switch-off resets too (SD log flushed, card idle, PSCI
		// SYSTEM_RESET -> back to golden A): PSCI SYSTEM_OFF would leave the phone off until someone presses power
		_LIT8(KOff, "switch off (trial: reset to golden)");
		Arm64BoardFatal((const char*)KOff().Ptr(), KOff().Length(), 0);
#endif
		Psci(off ? 0x84000008u : 0x84000009u);
		}
	};

_LIT(KA64PowerHandlerName, "A64Board");
class DA64PowerHandler : public DPowerHandler
	{
public:
	DA64PowerHandler() : DPowerHandler(KA64PowerHandlerName) {}
	void PowerDown(TPowerState) { PowerDownDone(); }
	void PowerUp() { PowerUpDone(); }
	};

void Arm64StartPower()
	{
	DA64PowerController* c = new DA64PowerController;
	DA64PowerHandler* h = new DA64PowerHandler;
	if (!c || !h)
		Kern::Fault("A64Power", KErrNoMemory);
	c->Register();
	h->Add();
	Kern::Printf("[power] power controller registered (PSCI SYSTEM_OFF / SYSTEM_RESET)");
	}
