// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// ua_dll.cpp -- rung L9: eedll.lib for AArch64 LP64 (euser/epoc/arm/uc_dll.cia + euser/epoc/uc_dll.cpp's shape):
// the entry point linked INTO each DLL other than euser. On KModuleEntryReasonProcessAttach (the kernel's static
// call list, User::InitProcess / RLibrary::Load) it runs the DLL's static constructors (.init_array, after the
// kernel has copied its initial .data into the DLL data address and cleared its .bss: DEpocCodeSeg::InitData).
// Provenance: basis: euser/epoc/uc_dll.cpp, euser/epoc/arm/uc_dll.cia (EPL-1.0, 2010 baseline). derived: adapted
// (our own, AArch64; the constructor list from the linker's .init_array bounds). not-read: n/a.
#include <e32std.h>
#include <e32svr.h>
#include <u32std.h>

typedef void (*TCtor)();
extern "C" TCtor __init_array_start[] __attribute__((weak, visibility("hidden")));
extern "C" TCtor __init_array_end[] __attribute__((weak, visibility("hidden")));

extern "C" __attribute__((visibility("hidden"))) TInt _E32Dll(TInt aReason)
	{
	if (aReason == KModuleEntryReasonProcessAttach && __init_array_start)
		for (TCtor* c = __init_array_start; c < __init_array_end; ++c)
			(*c)();
	return KErrNone;
	}
