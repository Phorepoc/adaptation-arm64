/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

/* libc_vfscanf_a64.c -- the AArch64 LP64 line: the P.I.P.S. libc vfscanf.c, UNMODIFIED. Its positional-"%n$" code
 * knows two va_list layouts: the ARM EABI struct (ap.__ap) and a contiguous argument block (EMULATOR || __X86GCC__).
 * The AAPCS64 va_list (H61: __builtin_va_list = __stack/__gr_top/__vr_top + offsets) is neither, so "%n$" into a
 * positional argument stays unsupported. Round 11 compiled the __X86GCC__ branch (char* arithmetic on ap) while ESTLIB/
 * Open C's stdarg_e.h still made va_list a char*; since H61 (round 12) va_list is the builtin structure, so the EABI
 * branch compiles instead, with its __ap member named __stack (the stack-argument pointer; positional reads past the
 * register save area are still wrong -- recorded debt). gfx_manifest.py A64_SWAP: libc vfscanf.c -> this file.
 * Provenance: basis: the x32 line's libc_vfscanf_x32.c (ours). derived: our own. not-read: n/a. */
#define __ap __stack
#include "../../../baseline/symbian-2010/oss.FCL.sf.os.ossrv/genericopenlibs/openenvcore/libc/src/stdio/vfscanf.c"
