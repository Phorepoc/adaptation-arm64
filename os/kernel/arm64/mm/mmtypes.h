/* Portions Copyright (c) Nokia Corporation and/or its subsidiary(-ies)
 * Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */
// Phorepoc AArch64 (LP64) sibling of include/memmodel/epoc/flexible/mmtypes.h (selected by include order).
// VMSAv8-64 translation-table descriptors are 64-bit at every level.
// Provenance: basis: Arm ARM the LP64 layout (VMSAv8-64 descriptor size); the 2010 mmtypes.h (EPL-1.0) for the names.
//   derived: new (Phorepoc). not-read: n/a.
#ifndef MMTYPES_H
#define MMTYPES_H

typedef TUint64 TPde;	// a level-2 descriptor: table (-> one page table) or a 2 MB block

typedef TUint64 TPte;	// a level-3 page descriptor (4 KB)

#endif
