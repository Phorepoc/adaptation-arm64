/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

/* Negative test: a pointer stored in a 32-bit word must be rejected by the v64 emitter. */
extern char sym[]; char sym[4];
__asm__(".data\n.globl Trunc\nTrunc: .word sym\n");
