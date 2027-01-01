// Portions Copyright (c) Nokia Corporation and/or its subsidiary(-ies)
// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later
// am_media.cpp -- plan brings up the REAL local-media stack as built-in kernel extensions (the AArch64 sibling of
// the x86 port's xk_media.cpp, X4.17). In a real ROM these are separate modules: ELOCD.LDD (drivers/locmedia, an
// extension that is also an LDD) and MEDINT.PDD (drivers/medint/iram.cpp, the internal RAM drive, an extension that
// is also a PDD). Here they are linked into the kernel, unmodified, their entry symbols renamed at compile time
// (ekern_census_lp64.sh MEDIA=1), and the board's extension entry calls them in ROM order:
//   1. locmedia InitExtension  -- Kern::AddHalEntry(EHalGroupMedia) (UserHal::DriveInfo; ESTART needs it)
//   2. install the 'LocDrv' LDD factory (LP64's User::LoadLogicalDevice("ELOCD") then finds it installed)
//   3. install the 'Media.IRam' PDD factory
//   4. medint InitExtension    -- LocDrv::RegisterMediaDevice(EFixedMedia0, local drive 0)
//   5. if the board has a disk (BoardDiskPresent): the NVMem PDD + its InitExtension (EFixedMedia1, local drive 1)
// Without MEDIA=1 the entries are absent (weak) and nothing happens.
// Provenance: basis: the x86 port (Phorepoc's). derived: adapted (Phorepoc). not-read: n/a.
#include <kernel/kern_priv.h>

TInt InitExtension_locmedia() __attribute__((weak));
DLogicalDevice* CreateLogicalDevice_locmedia() __attribute__((weak));
TInt InitExtension_medint() __attribute__((weak));
DPhysicalDevice* CreatePhysicalDevice_medint() __attribute__((weak));
TInt InitExtension_nvmem() __attribute__((weak));
DPhysicalDevice* CreatePhysicalDevice_nvmem() __attribute__((weak));
TBool BoardDiskPresent() __attribute__((weak));
TInt InitExtension_nvmemE() __attribute__((weak));				// the phone's E: (am_sdblk.cpp -DA64SDBLK_E)
DPhysicalDevice* CreatePhysicalDevice_nvmemE() __attribute__((weak));
DLogicalDevice* CreateLogicalDevice_ecomm() __attribute__((weak));
DPhysicalDevice* CreatePhysicalDevice_uart() __attribute__((weak));
void Arm64StartInput() __attribute__((weak));
TInt InitExtension_surfmgr() __attribute__((weak));				// NGA: the 2010 surface manager (surfacemgrcommon)
DLogicalDevice* CreateLogicalDevice_surfmgr() __attribute__((weak));
TInt InitExtension_sgext() __attribute__((weak));				// NGA: the Graphics Resource sg extension (sgextension.cpp)
DLogicalDevice* CreateLogicalDevice_sgdev() __attribute__((weak));	// and its sgdevice LDD (sgdevice.cpp)
DLogicalDevice* CreateLogicalDevice_enet() __attribute__((weak));	// headless tier network: the board's network card (Ethernet LDD + PDD)
DPhysicalDevice* CreatePhysicalDevice_enet() __attribute__((weak));
DLogicalDevice* CreateLogicalDevice_pipe() __attribute__((weak));	// and the pipe driver (drivers/pipe/dpipe.cpp)
// kernel-lp64's ROM builder (p64rom.inc): the factory of a kind-3 ROM entry, by the 32-bit ROM's ids (pdk
// make_phorepoc_rom.sh --builtin-device): 9 = surfacemanagerdriver.ldd when the board links the surface manager in.
// It runs from kmain_high, with the kernel mapped (no boot-hook section needed, unlike x64).
extern "C" TLinAddr Lp64BuiltinDevice(TUint32 aId)
	{
	if (aId == 9) return (TLinAddr)&CreateLogicalDevice_surfmgr;
#if ARM64_HEADLESS >= 3		// a full image's board installs its own at the start: 1 = enet.ldd, 2 = ethernet.pdd, 8 = pipelib.ldd
	if (aId == 1) return (TLinAddr)&CreateLogicalDevice_enet;
	if (aId == 2) return (TLinAddr)&CreatePhysicalDevice_enet;
	if (aId == 8) return (TLinAddr)&CreateLogicalDevice_pipe;
#endif
	return 0;
	}

TInt PheKLogInstall() __attribute__((weak));	// core os/src/pheklog: the device dmesg reads
void Arm64StartMediaExtensions()
	{
	if (&PheKLogInstall)
		PheKLogInstall();
	if (!&InitExtension_locmedia || !&InitExtension_medint)
		return;
	TInt r = InitExtension_locmedia();
	Kern::Printf("[media] locmedia (ELOCD) InitExtension -> %d", r);
	DLogicalDevice* ld = CreateLogicalDevice_locmedia();
	r = ld ? Kern::InstallLogicalDevice(ld) : KErrNoMemory;
	Kern::Printf("[media] InstallLogicalDevice(LocDrv) -> %d", r);
	DPhysicalDevice* pd = CreatePhysicalDevice_medint();
	r = pd ? Kern::InstallPhysicalDevice(pd) : KErrNoMemory;
	Kern::Printf("[media] InstallPhysicalDevice(Media.IRam) -> %d", r);
	r = InitExtension_medint();
	Kern::Printf("[media] medint InitExtension (IRAM = local drive 0) -> %d", r);
	// plan the serial console's pair -- ECOMM.LDD ('Comm', the real d_comm.cpp) + the PL011 PDD (am_comm.cpp)
	if (&CreateLogicalDevice_ecomm && &CreatePhysicalDevice_uart)
		{
		DLogicalDevice* cl = CreateLogicalDevice_ecomm();
		r = cl ? Kern::InstallLogicalDevice(cl) : KErrNoMemory;
		Kern::Printf("[media] InstallLogicalDevice(Comm = ECOMM) -> %d", r);
		DPhysicalDevice* cp = CreatePhysicalDevice_uart();
		r = cp ? Kern::InstallPhysicalDevice(cp) : KErrNoMemory;
		Kern::Printf("[media] InstallPhysicalDevice(Comm.SYBORG_SERIAL over the PL011) -> %d", r);
		}
	// NGA step 1: the REAL 2010 surface manager driver (surfacemanagerdriver.cpp, DECLARE_STANDARD_EXTENSION +
	// DECLARE_EXTENSION_LDD, entry points renamed), as x86's xk_sgresource.cpp starts it: the extension, then its LDD
	if (&InitExtension_surfmgr && &CreateLogicalDevice_surfmgr)
		{
		r = InitExtension_surfmgr();
		Kern::Printf("[sm] surface manager extension -> %d", r);
		// its LDD, installed here as the 32-bit ekern_nga_glue.cpp does: RSurfaceManager::Open's
		// User::LoadLogicalDevice("surfacemanagerdriver") finds no file and the loader (core ldr_builtin_devices.cpp, in
		// the 64-bit efile.exe too) answers KErrAlreadyExists for a driver the kernel installed. (A ROM that also lists
		// it as built-in device 9 gets KErrAlreadyExists from that record: harmless.)
		DLogicalDevice* sl = CreateLogicalDevice_surfmgr();
		r = sl ? Kern::InstallLogicalDevice(sl) : KErrNoMemory;
		Kern::Printf("[sm] surface manager LDD -> %d", r);
		}
	// the Graphics Resource kernel side (RSgDriver::Open loads "sgdevice"): the sg extension, then the sgdevice LDD
	if (&InitExtension_sgext && &CreateLogicalDevice_sgdev)
		{
		r = InitExtension_sgext();
		Kern::Printf("[sg] sg extension -> %d", r);
		DLogicalDevice* gl = CreateLogicalDevice_sgdev();
		r = gl ? Kern::InstallLogicalDevice(gl) : KErrNoMemory;
		Kern::Printf("[sg] sgdevice LDD -> %d", r);
		}
	if (&Arm64StartInput)
		Arm64StartInput();		// the board's input devices (weak hook)
	// 5. the virtio-blk disk (Syborg's NVMemory driver over the board's block device) = local drive 1, if QEMU has one
	if (&InitExtension_nvmem && BoardDiskPresent())
		{
		pd = CreatePhysicalDevice_nvmem();
		r = pd ? Kern::InstallPhysicalDevice(pd) : KErrNoMemory;
		Kern::Printf("[media] InstallPhysicalDevice(Media.NVMem) -> %d", r);
		r = InitExtension_nvmem();
		Kern::Printf("[media] NVMem InitExtension (local drive 1) -> %d", r);
		}
	// 6. the phone's E: = SD P4 (the same driver, a second copy) = local drive 2, as the 32-bit a64_glue.cpp
	if (&InitExtension_nvmemE)
		{
		pd = CreatePhysicalDevice_nvmemE();
		r = pd ? Kern::InstallPhysicalDevice(pd) : KErrNoMemory;
		Kern::Printf("[media] InstallPhysicalDevice(Media.MEDNVMEMORY.E on SD P4) -> %d", r);
		r = InitExtension_nvmemE();
		Kern::Printf("[media] NVMem E: InitExtension (SD P4 = local drive 2) -> %d", r);
		}
	}
