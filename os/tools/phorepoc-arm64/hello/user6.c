/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

/* Rung L6: the first LP64 user process. Launched by the kernel as the ROM's secondary process (exstart.cpp
 * StartSecondary), entered at EL0 by Arm64_EnterUser. Start-up = the euser RunThread shape, by hand: the
 * StaticCallList exec (the kernel initialises this EXE's .data/.bss on the original thread), then E32Main, which
 * prints through the DebugPrint exec its own stack and data addresses -- both above 4 GB (decision D4: the low
 * 4 GB of an LP64 address space is unmapped).
 * The exec calls use the SVC ABI (svc #0, w8 = call number, bit 31 = slow exec, args x0-x3).
 * Provenance: basis: our own test; the call numbers are the generated exec_enum.h (EExecDebugPrint 86,
 * EExecStaticCallList 161); the descriptor layout is e32des8.h TDesC8/TPtrC8 (type 1 = EPtrC in the top 4 bits).
 * derived: n/a. not-read: n/a. */
typedef unsigned long TUintPtr;
typedef unsigned int TUint32;

#define KSlow 0x80000000u
static TUintPtr Exec2(TUint32 n, TUintPtr a0, TUintPtr a1)
{
    register TUintPtr x0 asm("x0") = a0;
    register TUintPtr x1 asm("x1") = a1;
    register TUint32 w8 asm("w8") = n;
    __asm__ __volatile__("svc #0" : "+r"(x0), "+r"(x1) : "r"(w8)
                         : "x2", "x3", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "memory");
    return x0;
}

static TUintPtr Exec4(TUint32 n, TUintPtr a0, TUintPtr a1, TUintPtr a2, TUintPtr a3)
{
    register TUintPtr x0 asm("x0") = a0;
    register TUintPtr x1 asm("x1") = a1;
    register TUintPtr x2 asm("x2") = a2;
    register TUintPtr x3 asm("x3") = a3;
    register TUint32 w8 asm("w8") = n;
    __asm__ __volatile__("svc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3) : "r"(w8)
                         : "x9", "x10", "x11", "x12", "x13", "x14", "x15", "memory");
    return x0;
}
#ifndef HELLO_MODE
#define HELLO_MODE 0
#endif
struct TPtrC8 { TUint32 iTypeLength; TUint32 iPad; const char* iPtr; };   /* LP64: iPtr at offset 8 */

int Counter = 42;                   /* .data, global: reached through the GOT (PC-relative adrp would point into the ROM) */
char Buf[160];                      /* .bss, global (same reason) */

static int Put(int k, const char* s) { while (*s) Buf[k++] = *s++; return k; }
static int PutHex(int k, TUintPtr v)
{
    static const char h[] = "0123456789abcdef";
    int sh;
    Buf[k++] = '0'; Buf[k++] = 'x';
    for (sh = 60; sh >= 0; sh -= 4) Buf[k++] = h[(v >> sh) & 15];
    return k;
}

static int E32Main(void)
{
    int local = Counter;
    int k = 0;
    struct TPtrC8 d;
    k = Put(k, (local == 42 && (TUintPtr)&local > 0xFFFFFFFFul && (TUintPtr)&Counter > 0xFFFFFFFFul)
               ? "L6 USER PRINT PASS: EL0 stack " : "L6 USER PRINT FAIL: EL0 stack ");
    k = PutHex(k, (TUintPtr)&local);
    k = Put(k, " data ");
    k = PutHex(k, (TUintPtr)&Counter);
    k = Put(k, " code ");
    k = PutHex(k, (TUintPtr)&E32Main);
    d.iTypeLength = (1u << 28) | (TUint32)k;
    d.iPad = 0;
    d.iPtr = Buf;
    Exec2(86 | KSlow, (TUintPtr)&d, 0);         /* Exec::DebugPrint(&d, 0) */
    return 0;
}

void _E32Startup(TUintPtr aReason, TUintPtr aInfo)
{
    int n = 8;
    TUintPtr eps[8];
    (void)aReason; (void)aInfo;
    Exec2(161 | KSlow, (TUintPtr)&n, (TUintPtr)eps);  /* Exec::StaticCallList(n, eps): inits .data/.bss */
    E32Main();
    /* the kernel starts this EXE as the secondary process: system permanent + critical (exstart.cpp), so its exit
       would fault the kernel by design (DThread::Exit, K::EPermanentThreadExit). Clear the flags first, as
       User::SetCritical(ENotCritical) does: Exec::ProcessSetFlags / ThreadSetFlags (EF_P: the current-process /
       current-thread handles are preprocessed into the kernel objects) */
    Exec4(30 | KSlow, 0xFFFF8000u, 0x0c, 0, 0);
    Exec4(47 | KSlow, 0xFFFF8001u, 0x0c, 0, 0);
    {
        /* EF_P on a real handle: open this thread by its id (RThread::Open(TThreadId)), read the id back through
           the new handle, close it */
        TUintPtr id = Exec2(38 | KSlow, 0xFFFF8001u, 0);         /* Exec::ThreadId(KCurrentThreadHandle) */
        TUintPtr h = Exec2(113 | KSlow, id, 1);                 /* Exec::ThreadOpenById(id, EOwnerThread) */
        TUintPtr id2 = Exec2(38 | KSlow, h, 0);                 /* Exec::ThreadId(h) */
        int k = Put(0, (id2 == id && (int)h > 0) ? "L7 HANDLE PASS: thread id " : "L7 HANDLE FAIL: thread id ");
        struct TPtrC8 d;
        k = PutHex(k, id2);
        k = Put(k, " handle ");
        k = PutHex(k, h);
        d.iTypeLength = (1u << 28) | (TUint32)k; d.iPad = 0; d.iPtr = Buf;
        Exec2(86 | KSlow, (TUintPtr)&d, 0);
        Exec2(106 | KSlow, h, 0);                               /* Exec::HandleClose(h) */
    }
#if HELLO_MODE == 1
    /* L7 fault test: a pointer truncated to 32 bits points into the unmapped low 4 GB (D4) -> data abort ->
       Exc::Dispatch -> KERN-EXEC 3 for this thread, the kernel carries on */
    Counter = *(volatile int*)(TUintPtr)(TUint32)(TUintPtr)&Counter;
#endif
    /* User::Exit(0) shape: Exec::ThreadKill(KCurrentThreadHandle, EExitKill, 0, NULL) -- the last thread's exit
       ends the process */
    Exec4(115 | KSlow, 0xFFFF8001u, 0, 0, 0);
    for (;;)
        ;   /* not reached */
}
