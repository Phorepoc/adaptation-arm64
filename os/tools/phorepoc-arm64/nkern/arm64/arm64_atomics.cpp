// Portions Copyright (c) Nokia Corporation and/or its subsidiary(-ies)
// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

/* arm64_atomics.cpp -- Phorepoc AArch64 (LP64) backend: the e32atomics primitives the neutral nkern references,
 * on GCC's __atomic builtins (LSE or LL/SC as -mcpu selects). Sibling of tools/phorepoc-x86/port/x64_atomics.cpp;
 * grown on demand like it.
 * Provenance: basis: e32atomics.h (2010, EPL-1.0) for the signatures/semantics; GCC __atomic builtins docs.
 *   derived: new code (our own). not-read: n/a. */
#include <e32def.h>

extern "C" {
EXPORT_C TInt __e32_find_ms1_32(TUint32 v) { return v ? 31 - __builtin_clz(v) : -1; }
EXPORT_C TInt __e32_find_ls1_32(TUint32 v) { return v ? __builtin_ctz(v) : -1; }
EXPORT_C TInt __e32_find_ms1_64(TUint64 v) { return v ? 63 - __builtin_clzll(v) : -1; }
EXPORT_C TUint8 __e32_atomic_swp_ord8(volatile TAny* a, TUint8 v) { return __atomic_exchange_n((volatile TUint8*)a, v, __ATOMIC_SEQ_CST); }
EXPORT_C TUint32 __e32_atomic_swp_ord32(volatile TAny* a, TUint32 v) { return __atomic_exchange_n((volatile TUint32*)a, v, __ATOMIC_SEQ_CST); }
EXPORT_C TUint64 __e32_atomic_swp_ord64(volatile TAny* a, TUint64 v) { return __atomic_exchange_n((volatile TUint64*)a, v, __ATOMIC_SEQ_CST); }
EXPORT_C TUint32 __e32_atomic_add_ord32(volatile TAny* a, TUint32 v) { return __atomic_fetch_add((volatile TUint32*)a, v, __ATOMIC_SEQ_CST); }
EXPORT_C TUint64 __e32_atomic_add_ord64(volatile TAny* a, TUint64 v) { return __atomic_fetch_add((volatile TUint64*)a, v, __ATOMIC_SEQ_CST); }
EXPORT_C TBool __e32_atomic_cas_ord32(volatile TAny* a, TUint32* q, TUint32 v)
	{ return __atomic_compare_exchange_n((volatile TUint32*)a, q, v, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); }
EXPORT_C TBool __e32_atomic_cas_ord64(volatile TAny* a, TUint64* q, TUint64 v)
	{ return __atomic_compare_exchange_n((volatile TUint64*)a, q, v, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); }
}
