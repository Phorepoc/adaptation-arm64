// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// ua_lp64mark.cpp -- rung L7: definitions for the LP64 census's deliberate link-time markers (a TU of its own:
// the specialisations must come before any instantiation). Provenance: our own. derived: n/a. not-read: n/a.
#include <e32std.h>
// ---- the LP64 census's deliberate link-time markers (ovl/e32def.h LP64_UNPORTED_PTR_TO_INT): RPointerArray's
// unsigned-key ops on pointer entries (FindInUnsignedKeyOrder & co, used by us_mes/us_ksvr) still pass the
// pointer as a 32-bit key. A64_TODO: 64-bit keys in RPointerArrayBase. Until then a call panics, not truncates.
// (defined under the mangled name: an explicit specialisation would come after e32std.h's instantiations)
extern "C" int Lp64PtrKeyTodoTDes8(TDes8*) __asm__("_Z26__lp64_unported_ptr_to_intIP5TDes8EiT_");
extern "C" int Lp64PtrKeyTodoTDes8(TDes8*)
	{
	User::Panic(_L("A64_TODO ptrkey"), 0);
	return 0;
	}
extern "C" int Lp64PtrKeyTodoTDesC16c(const TAny*) __asm__("_Z26__lp64_unported_ptr_to_intIPK7TDesC16EiT_");
extern "C" int Lp64PtrKeyTodoTDesC16c(const TAny*)
	{
	User::Panic(_L("A64_TODO ptrkey"), 1);
	return 0;
	}
extern "C" int Lp64PtrKeyTodoTDesC8c(const TAny*) __asm__("_Z26__lp64_unported_ptr_to_intIPK6TDesC8EiT_");
extern "C" int Lp64PtrKeyTodoTDesC8c(const TAny*)
	{
	User::Panic(_L("A64_TODO ptrkey"), 1);
	return 0;
	}
extern "C" int Lp64PtrKeyTodoTAnyc(const TAny*) __asm__("_Z26__lp64_unported_ptr_to_intIPKvEiT_");
extern "C" int Lp64PtrKeyTodoTAnyc(const TAny*)
	{
	User::Panic(_L("A64_TODO ptrkey"), 1);
	return 0;
	}
