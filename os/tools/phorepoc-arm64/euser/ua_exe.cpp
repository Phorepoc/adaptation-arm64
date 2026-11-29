// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// ua_exe.cpp -- rung L8: eexe.lib for AArch64 LP64 (euser/epoc/x86/uc_exe.cia + uc_exe.cpp): _E32Startup,
// RunThread and the user-exception resume, linked INTO each EXE (they call the EXE's E32Main), not into euser.dll.
// Split out of ua_arm64.cpp when euser became a DLL (L8).
// Provenance: basis: euser/epoc/x86/uc_exe.cia/.cpp (EPL-1.0, 2010 baseline). derived: adapted (our own,
// AArch64). not-read: n/a.
#include <e32svr.h>
#include <u32exec.h>
#include "us_std.h"

// ---- the EXE entry (uc_exe.cia): x0 = entry reason, x1 = the creation info (copied to the user stack top)
GLREF_C TInt E32Main();
// Resume from the kernel's SA64UserExcInfo (xa_exec.cpp): iType/iPad @0, iEsr @8, iFar @16, iX[31] @24, iSp @272,
// iPc @280, iSpsr @288. x16/x17 (IP0/IP1) carry the base and the PC, so they are NOT restored (A64_TODO: an exact
// resume would need a kernel trip, e.g. an exec that erets from the block).
extern "C" void Arm64ExcResume(TAny* aInfo) __attribute__((noreturn));
__asm__(
	".text\n"
	".globl Arm64ExcResume\n"
	".type Arm64ExcResume, %function\n"
	"Arm64ExcResume:\n"
	"	mov x17, x0\n"
	"	ldr x16, [x17, #288]\n"
	"	msr nzcv, x16\n"
	"	ldr x16, [x17, #272]\n"
	"	mov sp, x16\n"
	"	ldp x0, x1, [x17, #24]\n"
	"	ldp x2, x3, [x17, #40]\n"
	"	ldp x4, x5, [x17, #56]\n"
	"	ldp x6, x7, [x17, #72]\n"
	"	ldp x8, x9, [x17, #88]\n"
	"	ldp x10, x11, [x17, #104]\n"
	"	ldp x12, x13, [x17, #120]\n"
	"	ldp x14, x15, [x17, #136]\n"
	"	ldr x18, [x17, #168]\n"
	"	ldp x19, x20, [x17, #176]\n"
	"	ldp x21, x22, [x17, #192]\n"
	"	ldp x23, x24, [x17, #208]\n"
	"	ldp x25, x26, [x17, #224]\n"
	"	ldp x27, x28, [x17, #240]\n"
	"	ldp x29, x30, [x17, #256]\n"
	"	ldr x16, [x17, #280]\n"
	"	br x16\n"
	".size Arm64ExcResume, .-Arm64ExcResume\n"
	);
extern "C" void RunThread(TBool aNotFirst, SThreadCreateInfo& aInfo);
extern "C" void _E32Startup(TUintPtr aReason, SThreadCreateInfo* aInfo)
	{
	if (aReason < 2)
		RunThread((TBool)aReason, *aInfo);
	if (aReason == (TUintPtr)KModuleEntryReasonException)
		{
		// the kernel's Exc::Dispatch put an SA64UserExcInfo block at the sp and entered here (x86 not_thread_entry):
		// run the thread's handler (it may Leave), then resume at the faulting instruction
		User::HandleException(aInfo);
		Arm64ExcResume(aInfo);
		}
	User::Invariant();
	}

typedef void (*TCtor)();
extern "C" TCtor __init_array_start[] __attribute__((weak, visibility("hidden")));
extern "C" TCtor __init_array_end[] __attribute__((weak, visibility("hidden")));
static void GlobalDestructorFunc() {}		// A64_TODO: the EXE's static destructors (no statics in the L7 hello)

extern "C" void RunThread(TBool aNotFirst, SThreadCreateInfo& aInfo)
	{
	SStdEpocThreadCreateInfo& cinfo = (SStdEpocThreadCreateInfo&)aInfo;
	TInt r = UserHeap::SetupThreadHeap(aNotFirst, cinfo);
	if (r == KErrNone)
		r = UserSvr::DllSetTls(KGlobalDestructorTlsKey, KDllUid_Special, (TAny*)GlobalDestructorFunc);
	if (r == KErrNone)
		{
		if (aNotFirst)
			r = (*cinfo.iFunction)(cinfo.iPtr);
		else
			{
			User::InitProcess();			// the implicitly linked DLLs' entry points (their statics), in dependency order
			// uc_exe.cpp constructStatics(): the EXE's own static constructors (L9: efile's TheDefaultPath, ...)
			for (TCtor* c = __init_array_start; c < __init_array_end; ++c)
				(*c)();
			r = E32Main();
			}
		}
	User::Exit(r);
	}

