// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// l9dll.cpp -- rung L9: a ROM DLL with WRITABLE static data (initialised .data and .bss), loaded at run time by
// l9test through the real f32 loader (RLibrary::Load + Lookup). Each process gets its own copy: the kernel commits
// the DLL data area (MapCodeSeg -> CommitDllData) and copies the initial .data / clears the .bss (InitData).
// Provenance: basis: none (our own test). derived: our own. not-read: n/a.
#include <e32std.h>

static TInt Counter = 41;			// .data
static TInt Scratch[64];			// .bss

extern "C" EXPORT_C TInt L9Bump()			// ordinal 1
	{
	Scratch[7] += 2;
	return ++Counter + Scratch[7];			// 42 + 2 on the first call
	}

extern "C" EXPORT_C TAny* L9DataAddress()	// ordinal 2
	{
	return &Counter;
	}
