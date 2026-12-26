// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0
//
// am_headless.cpp -- the device start-up of a headless image (recipes/kernel.sh TIER=): the serial port's driver pair and
// the serial monitor's kernel half. The board layer supplies the pair, as for a full image: the 2010 serial LDD (ECOMM,
// drivers/ecomm/d_comm.cpp) and its own physical driver, with the entry points renamed. In a tier with the media stack
// am_media.cpp has installed the pair already.
#include <kernel/kern_priv.h>

DLogicalDevice* CreateLogicalDevice_ecomm() __attribute__((weak));
DPhysicalDevice* CreatePhysicalDevice_uart() __attribute__((weak));
TInt PhMonStart();								// core os/src/phemon/kernel

void Arm64StartTickless() __attribute__((weak));	// am_idle.cpp (recipes/kernel.sh TICKLESS)

void Arm64StartHeadless()
	{
	if (&Arm64StartTickless)
		Arm64StartTickless();
#if ARM64_HEADLESS == 1
	if (&CreateLogicalDevice_ecomm && &CreatePhysicalDevice_uart)
		{
		DLogicalDevice* l = CreateLogicalDevice_ecomm();
		TInt r = l ? Kern::InstallLogicalDevice(l) : KErrNoMemory;
		DPhysicalDevice* p = CreatePhysicalDevice_uart();
		const TInt s = p ? Kern::InstallPhysicalDevice(p) : KErrNoMemory;
		Kern::Printf("[comm] serial port: logical driver %d, physical driver %d", r, s);
		}
	else
		Kern::Printf("[comm] the board has no serial port driver");
#endif
	PhMonStart();
	}
