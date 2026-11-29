/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

/* initarray.ld -- rung L9: GNU ld's -shared script defines no __init_array_start/__init_array_end; EXEs and DLLs
 * (P64Images are linked -shared) need them for their static constructors (ua_exe.cpp RunThread, ua_dll.cpp _E32Dll).
 * Provenance: basis: GNU ld's default executable script (the .init_array statement). derived: our own. not-read: n/a. */
SECTIONS
{
  .init_array :
  {
    PROVIDE_HIDDEN (__init_array_start = .);
    KEEP (*(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.ctors.*)))
    KEEP (*(.init_array .ctors))
    PROVIDE_HIDDEN (__init_array_end = .);
  }
}
INSERT BEFORE .fini_array;
