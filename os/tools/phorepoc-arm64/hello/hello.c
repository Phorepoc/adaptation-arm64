/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

/* Rung L0 hello image for P64Image: pointers in .data, a function-pointer table, a GOT, .bss, exports.
 * Provenance: basis: our own test. derived: n/a. not-read: n/a. */
typedef unsigned long TUintPtr;
static const char KMsg[] = "PHOREPOC LP64 HELLO";
int Counter;                                   /* .bss */
static int Twice(int x) { return 2 * x; }
static int Thrice(int x) { return 3 * x; }
int (*const Table[])(int) = { Twice, Thrice };  /* code pointers in .data.rel.ro: RELATIVE -> text */
const char *Msg = KMsg;                         /* data pointer to rodata */
int *CounterPtr = &Counter;                     /* data pointer to .bss (data delta) */
const char *HelloMsg(void) { return Msg; }
int HelloCall(int i, int x) { Counter++; return Table[i & 1](x); }
TUintPtr HelloSelf(void) { return (TUintPtr)&HelloSelf; }
int E32Main(void) { return HelloCall(1, 14) == 42 ? 0 : 1; }
