// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// ua_rtti.cpp -- round 15 (the H20 debt): the two C-library symbols the AArch64 libsupc++ RTTI objects
// euser.dll carries (dyncast.o, tinfo*.o, *class_type_info.o: __dynamic_cast and the __cxxabiv1 type_info classes)
// need and a freestanding euser does not have: strcmp (type_info equality compares the mangled names: two images each
// hold a copy of a class's type_info) and the sized operator delete the type_info destructors reference.
// Provenance: basis: none (C / C++ ABI semantics). derived: our own. not-read: n/a.
#include <e32std.h>

extern "C" EXPORT_C int strcmp(const char* aA, const char* aB)
	{
	const unsigned char* a = (const unsigned char*)aA;
	const unsigned char* b = (const unsigned char*)aB;
	while (*a && *a == *b)
		{ ++a; ++b; }
	return (int)*a - (int)*b;
	}

// operator delete(void*, size_t) (C++14 sized deallocation): euser's heap needs no size
EXPORT_C void operator delete(TAny* aPtr, TSizeT) throw()
	{
	User::Free(aPtr);
	}

// (round 20) __cxa_bad_typeid: pbase_type_info.o (round 19's full __cxxabiv1 set) references it for typeid of a
// null polymorphic pointer. libsupc++'s copy throws std::bad_typeid, and euser has no C++ throw runtime: a panic.
extern "C" EXPORT_C void __cxa_bad_typeid()
	{
	User::Panic(_L("bad_typeid"), 0);
	}

// (X64L.27) __cxa_bad_cast: a failed dynamic_cast to a REFERENCE (the homescreen's XML UI controller, ai3xmluimain,
// would not link without it). The same: libsupc++ throws std::bad_cast, euser panics
extern "C" EXPORT_C void __cxa_bad_cast()
	{
	User::Panic(_L("bad_cast"), 0);
	}
