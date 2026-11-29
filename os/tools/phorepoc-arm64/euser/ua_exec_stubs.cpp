// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// ua_exec_stubs.cpp -- rung L7: the user-side executive call stubs for AArch64 LP64 (euser/epoc/x86/uc_exec.cia's
// role): the generated layer (exec_user.h through the u32exec.h F11/F56 svc macros) plus the slow execs it leaves
// to the arch. In a TU of its OWN, with nothing else: GCC has no naked functions on AArch64, so a stub is an
// ordinary non-void function whose body is only the svc asm (its 'ret' returns x0) -- it "flows off the end",
// and GCC's IPA then treats it as never returning: any caller in the SAME TU loses the code after the call
// (L7 finding: User::Leave / the TTrap push compiled to a fall-through into the next function). Callers in
// other TUs only see the declaration, so they are safe; -fno-ipa-pure-const keeps the stubs themselves honest.
// Provenance: basis: euser/epoc/x86/uc_exec.cia (EPL-1.0, 2010 baseline): which execs are hand-written.
// derived: adapted (our own). not-read: n/a.
#define __NAKED__
#define __GEN_USER_EXEC_CODE__
#include <e32svr.h>
#include <u32exec.h>

// ---- the slow execs exec_user.h leaves to the arch (x86 uc_exec.cia). With 4 arguments in x0-x3 they are the
// plain stub here (x86 needed hand-written register shuffles for its int 0x21 convention).
__EXECDECL__ TInt Exec::SessionSend(TInt, TInt, TAny*, TRequestStatus*) { SLOW_EXEC4(EExecSessionSend); }
__EXECDECL__ TInt Exec::SessionSendSync(TInt, TInt, TAny*, TRequestStatus*) { SLOW_EXEC4(EExecSessionSendSync); }
__EXECDECL__ TInt Exec::MessageIpcCopy(TInt, TInt, SIpcCopyInfo&, TInt) { SLOW_EXEC4(EExecMessageIpcCopy); }
__EXECDECL__ TInt Exec::BTraceOut(TUint32, TUint32, const BTrace::SExecExtension&, TInt) { SLOW_EXEC4(EExecBTraceOut); }
__EXECDECL__ TInt Exec::BTraceOutBig(TUint32, TUint32, const BTrace::SExecExtension&, TInt) { SLOW_EXEC4(EExecBTraceOutBig); }
__EXECDECL__ TInt Exec::UTraceOut(TUint32, TUint32, const BTrace::SExecExtension&, TInt) { SLOW_EXEC4(EExecUTraceOut); }
