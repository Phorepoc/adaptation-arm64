// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// pheestlib.cpp -- plan L10d (round 12): ESTLIB (the old Symbian C library, cstdlib) run check: setenv/getenv
// (H53 ENVIRON.H NotEmpty), getcwd (H54: the POSIX server returns the pointer through `long ret`), setjmp/longjmp
// (H56 _JBLEN, a64_setjmp.cpp), sprintf -> `L10d ESTLIB PASS` or `L10d ESTLIB FAIL: <step>` (RDebug).
// Provenance: basis: none (our own). derived: our own. not-read: n/a.
#include <e32base.h>
#include <e32debug.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <setjmp.h>
#include <sys/reent.h>

static jmp_buf jb;

static void jumper()
	{
	longjmp(jb, 7);
	}

static int Run()
	{
	char buf[64];
	sprintf(buf, "%d-%s", 9, "estlib");
	if (strcmp(buf, "9-estlib")) return RDebug::Printf("L10d ESTLIB FAIL: sprintf \"%s\"", buf), 1;
	if (setenv("PHEOLD", "v1", 1) != 0) return RDebug::Printf("L10d ESTLIB FAIL: setenv"), 1;
	char* e = getenv("PHEOLD");
	if (!e || strcmp(e, "v1")) return RDebug::Printf("L10d ESTLIB FAIL: getenv"), 1;
	char cwd[256];
	char* c = getcwd(cwd, sizeof cwd);
	if (c != cwd) return RDebug::Printf("L10d ESTLIB FAIL: getcwd returned %Lx (buffer %Lx)", (TUint64)(TUintPtr)c, (TUint64)(TUintPtr)cwd), 1;
	RDebug::Printf("[pheestlib] getenv \"%s\", getcwd \"%s\" (pointer %Lx)", e, c, (TUint64)(TUintPtr)c);
	volatile int stage = 0;
	int r = setjmp(jb);
	if (r == 0) { stage = 1; jumper(); }
	if (r != 7 || stage != 1) return RDebug::Printf("L10d ESTLIB FAIL: setjmp/longjmp r %d", r), 1;
	RDebug::Printf("L10d ESTLIB PASS: sprintf, setenv/getenv, getcwd (pointer through the POSIX server), setjmp/longjmp");
	return 0;
	}

GLDEF_C TInt E32Main()
	{
	TFileName fn(RProcess().FileName());
	RDebug::Print(_L("[pheestlib] E32Main, process file name \"%S\""), &fn);
	// (as ESTLIB's ecrt0 does) a cleanup stack + a trap: the POSIX server's set-up leaves on failure
	CTrapCleanup* cs = CTrapCleanup::New();
	int r = 1;
	TRAPD(err, r = Run());
	if (err) RDebug::Printf("L10d ESTLIB FAIL: leave %d", err);
	CloseSTDLIB();
	delete cs;
	return r;
	}
