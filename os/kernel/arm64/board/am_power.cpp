// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later
// am_power.cpp -- the AArch64 LP64 kernel's power controller. Without one,
// DPowerManager::PowerDown dereferenced a NULL iPowerController (SSM's shutdown list -> cmdpoweroff -> Power::PowerDown).
// Off = PSCI SYSTEM_OFF, restart = PSCI SYSTEM_RESET, through the platform's conduit (psci.h: the device tree's or
// the board's).
// Standby returns at once (no wakeup source to sleep on), as the x86 board's DX64PowerController does.
// Provenance: basis: the x86 board's xk_power.cpp (Phorepoc's: the DPowerController / DPowerHandler shape), PSCI DEN0022
//   (SYSTEM_OFF 0x84000008, SYSTEM_RESET 0x84000009). derived: Phorepoc's. not-read: Linux psci.c (GPL).
#include <kernel/kern_priv.h>
#include <kernel/kpower.h>

#include "psci.h"
static void __attribute__((noreturn)) Psci(TUint64 aFn)
	{
	NKern::DisableAllInterrupts();
	PsciCall(aFn);
	for (;;) __asm__ __volatile__("wfi");		// PSCI did not take it (or no conduit: psci.h)
	}

extern "C" void Arm64BoardFatal(const char* aCat, TInt aCatLen, TInt aFault);
// the board's deliberate-restart hook (weak; a board with trial boots brings its Restart back to the same image)
extern "C" void Arm64BoardRestartDeliberate() __attribute__((weak));
class DArm64PowerController : public DPowerController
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
		// the board's log first: without it a restart (sysmon's, for a dead system process) cuts the log at the last tick flush
		_LIT8(KRestart, "restart");
		// only the user's Restart re-arms slot B (backend/xa_variant.cpp KPhVariantHalDeliberateRestart): sysmon restarts
		// the phone the same way when a system process dies, and a crashing slot B must fall back to golden A
		extern TBool Arm64DeliberateRestartRequested;
		if (!off && Arm64DeliberateRestartRequested && &Arm64BoardRestartDeliberate)
			Arm64BoardRestartDeliberate();
#ifndef ARM64_HEADLESS		// a headless image logs to the serial line only: nothing to flush, PSCI SYSTEM_RESET below
		if (!off)
			Arm64BoardFatal((const char*)KRestart().Ptr(), KRestart().Length(), 0);
#endif
#ifdef PHE_BOARD_OFF_RESETS
		// a board whose trial boots must return to its loader's default image (PHE_BOARD_OFF_RESETS): a switch-off
		// resets too (log flushed, PSCI SYSTEM_RESET); PSCI SYSTEM_OFF would leave the device off until someone
		// presses power
		_LIT8(KOff, "switch off (trial boot: reset)");
		Arm64BoardFatal((const char*)KOff().Ptr(), KOff().Length(), 0);
#endif
		Psci(off ? KPsciSystemOff : KPsciSystemReset);
		}
	};

_LIT(KArm64PowerHandlerName, "Arm64Board");
class DArm64PowerHandler : public DPowerHandler
	{
public:
	DArm64PowerHandler() : DPowerHandler(KArm64PowerHandlerName) {}
	void PowerDown(TPowerState) { PowerDownDone(); }
	void PowerUp() { PowerUpDone(); }
	};

void Arm64StartPower()
	{
	DArm64PowerController* c = new DArm64PowerController;
	DArm64PowerHandler* h = new DArm64PowerHandler;
	if (!c || !h)
		Kern::Fault("Arm64Power", KErrNoMemory);
	// a shutdown timeout, as the 32-bit board's Register(KA64ShutdownTimeoutMs) (2026-10-08, "Switch off = white screen"):
	// with 0 the power manager waits for ever for every handler's PowerDownDone, and the USB controller's never comes
	// while the link is up (ps_usbc.cpp PowerDownDfc: !PowerDownWhenActive) -- the power menu's Restart and Switch off
	// stopped at a white screen (2026-12-02, boot 3566)
	c->Register(5000);
	h->Add();
	Kern::Printf("[power] power controller registered (PSCI SYSTEM_OFF / SYSTEM_RESET)");
	}
