// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// pheopenc.cpp -- plan L10d (round 12): the smallest REAL Open C program (libcrt0 -> main) started from ESHELL.
// printf (stdio), malloc/free, setjmp/longjmp (H56 _JBLEN, the AArch64 a64_setjmp.cpp), a pthread (H58 pthread_t),
// setenv/getenv and getcwd (the backend) -> `L10d OPENC PASS` (RDebug) or `L10d OPENC FAIL: <step>`.
// Provenance: basis: none (our own). derived: our own. not-read: n/a.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <unistd.h>
#include <pthread.h>
#include <e32debug.h>

static jmp_buf jb;
static volatile int depth;

static void jumper(int n)
	{
	char pad[64];
	memset(pad, n, sizeof pad);
	depth = n + pad[3];
	longjmp(jb, 0);	// 0 -> setjmp returns 1
	}

static void* worker(void* arg)
	{
	long v = (long)arg;
	return (void*)(v * 3 + 1);
	}

#define FAIL(s) do { RDebug::Printf("L10d OPENC FAIL: %s", s); return 1; } while (0)

int main()
	{
	RDebug::Printf("[pheopenc] main reached");
	int n = printf("[pheopenc] printf %d %s %.2f\n", 42, "ok", 1.5);
	fflush(stdout);
	char buf[64];
	snprintf(buf, sizeof buf, "%d-%s-%.3f-%lx", 7, "x", 2.25, 0x123456789aUL);
	RDebug::Printf("[pheopenc] printf returned %d, snprintf \"%s\"", n, buf);
	if (strcmp(buf, "7-x-2.250-123456789a") != 0) FAIL("snprintf");

	char* p = (char*)malloc(100000);
	char* q = (char*)malloc(24);
	if (!p || !q) FAIL("malloc");
	memset(p, 0xa5, 100000); strcpy(q, "heap");
	p = (char*)realloc(p, 200000);
	if (!p || (unsigned char)p[99999] != 0xa5 || strcmp(q, "heap")) FAIL("realloc");
	free(p); free(q);
	RDebug::Printf("[pheopenc] malloc/realloc/free ok");

	volatile int stage = 0;
	int r = setjmp(jb);
	if (r == 0) { stage = 1; jumper(5); FAIL("longjmp returned"); }
	if (r != 1 || stage != 1 || depth != 10) FAIL("setjmp/longjmp");
	RDebug::Printf("[pheopenc] setjmp/longjmp ok (r %d, sizeof(jmp_buf) %d)", r, (int)sizeof(jmp_buf));

	pthread_t t;
	void* ret = 0;
	if (pthread_create(&t, 0, worker, (void*)0x100000005L) != 0) FAIL("pthread_create");
	int jr = pthread_join(t, &ret);
	RDebug::Printf("[pheopenc] pthread_join -> %d, value %Lx", jr, (TUint64)(TUintPtr)ret);
	if (jr != 0) FAIL("pthread_join");
	if ((long)ret != 0x100000005L * 3 + 1) FAIL("pthread return value (64-bit)");
	RDebug::Printf("[pheopenc] pthread ok (t %Lx)", (TUint64)t);

	if (setenv("PHEVAR", "lp64-value", 1) != 0) FAIL("setenv");
	const char* e = getenv("PHEVAR");
	if (!e || strcmp(e, "lp64-value")) FAIL("getenv");
	char cwd[256];
	if (!getcwd(cwd, sizeof cwd)) FAIL("getcwd");
	RDebug::Printf("[pheopenc] getenv \"%s\", getcwd \"%s\"", e, cwd);

	RDebug::Printf("L10d OPENC PASS: printf, malloc, setjmp/longjmp, pthread, getenv/getcwd");
	return 0;
	}
