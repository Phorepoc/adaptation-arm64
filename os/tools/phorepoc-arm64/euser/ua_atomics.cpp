// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// ua_atomics.cpp -- rung L7: the user-side e32atomics primitives for AArch64 LP64 (euser exports them; the ARM
// original is common/arm/atomics.cia, x86 common/x86/atomics.cia). The full 8/16/32/64-bit family on GCC's
// __atomic builtins. Every ordering suffix (rlx/acq/rel/ord) is implemented sequentially consistent: stronger
// than asked, never weaker (A64_TODO: the exact orderings, if a profile ever shows it matters).
// Provenance: basis: e32atomics.h (2010, EPL-1.0) for the signatures and semantics (axo, tau, tas);
// our nkern/arm64/arm64_atomics.cpp. derived: new code (our own). not-read: n/a.
#include <e32def.h>

#define SC __ATOMIC_SEQ_CST

#define E32_ATOMIC_ORD(T, ST, N, O)																			\
EXPORT_C T __e32_atomic_swp_##O##N(volatile TAny* a, T v) { return __atomic_exchange_n((volatile T*)a, v, SC); }	\
EXPORT_C TBool __e32_atomic_cas_##O##N(volatile TAny* a, T* q, T v)												\
	{ return __atomic_compare_exchange_n((volatile T*)a, q, v, false, SC, SC); }									\
EXPORT_C T __e32_atomic_add_##O##N(volatile TAny* a, T v) { return __atomic_fetch_add((volatile T*)a, v, SC); }		\
EXPORT_C T __e32_atomic_and_##O##N(volatile TAny* a, T v) { return __atomic_fetch_and((volatile T*)a, v, SC); }		\
EXPORT_C T __e32_atomic_ior_##O##N(volatile TAny* a, T v) { return __atomic_fetch_or((volatile T*)a, v, SC); }		\
EXPORT_C T __e32_atomic_xor_##O##N(volatile TAny* a, T v) { return __atomic_fetch_xor((volatile T*)a, v, SC); }		\
EXPORT_C T __e32_atomic_axo_##O##N(volatile TAny* a, T u, T v)													\
	{ T o = __atomic_load_n((volatile T*)a, SC);																	\
	  while (!__atomic_compare_exchange_n((volatile T*)a, &o, (T)((o & u) ^ v), false, SC, SC)) {}					\
	  return o; }																									\
EXPORT_C T __e32_atomic_tau_##O##N(volatile TAny* a, T t, T u, T v)												\
	{ T o = __atomic_load_n((volatile T*)a, SC);																	\
	  while (!__atomic_compare_exchange_n((volatile T*)a, &o, (T)(o >= t ? o + u : o + v), false, SC, SC)) {}		\
	  return o; }																									\
EXPORT_C ST __e32_atomic_tas_##O##N(volatile TAny* a, ST t, ST u, ST v)											\
	{ ST o = __atomic_load_n((volatile ST*)a, SC);																	\
	  while (!__atomic_compare_exchange_n((volatile ST*)a, &o, (ST)(o >= t ? o + u : o + v), false, SC, SC)) {}	\
	  return o; }

#define E32_ATOMIC_SIZE(T, ST, N)																				\
EXPORT_C T __e32_atomic_load_acq##N(const volatile TAny* a) { return __atomic_load_n((const volatile T*)a, SC); }	\
EXPORT_C T __e32_atomic_store_rel##N(volatile TAny* a, T v) { __atomic_store_n((volatile T*)a, v, SC); return v; }	\
EXPORT_C T __e32_atomic_store_ord##N(volatile TAny* a, T v) { __atomic_store_n((volatile T*)a, v, SC); return v; }	\
E32_ATOMIC_ORD(T, ST, N, rlx) E32_ATOMIC_ORD(T, ST, N, acq) E32_ATOMIC_ORD(T, ST, N, rel) E32_ATOMIC_ORD(T, ST, N, ord)

extern "C" {
E32_ATOMIC_SIZE(TUint8, TInt8, 8)
E32_ATOMIC_SIZE(TUint16, TInt16, 16)
E32_ATOMIC_SIZE(TUint32, TInt32, 32)
E32_ATOMIC_SIZE(TUint64, TInt64, 64)
EXPORT_C TInt __e32_find_ms1_32(TUint32 v) { return v ? 31 - __builtin_clz(v) : -1; }
EXPORT_C TInt __e32_find_ls1_32(TUint32 v) { return v ? __builtin_ctz(v) : -1; }
EXPORT_C TInt __e32_bit_count_32(TUint32 v) { return __builtin_popcount(v); }
EXPORT_C TInt __e32_find_ms1_64(TUint64 v) { return v ? 63 - __builtin_clzll(v) : -1; }
EXPORT_C TInt __e32_find_ls1_64(TUint64 v) { return v ? __builtin_ctzll(v) : -1; }
EXPORT_C TInt __e32_bit_count_64(TUint64 v) { return __builtin_popcountll(v); }
EXPORT_C void __e32_memory_barrier() { __atomic_thread_fence(SC); }
EXPORT_C void __e32_io_completion_barrier() { __asm__ __volatile__("dsb sy" : : : "memory"); }
}
