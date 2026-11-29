#!/usr/bin/env python3
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# freeze_def.py -- rung L8: euser.dll's LP64 export list in the REAL euser ordinal order. Ordinals 1..N follow the
# 2010 eabi/euseru.def (a name this build does not define -- LP64 mangling differs where an argument is TUintPtr/
# size_t, or an ARM-only helper -- stays an absent '-' slot); our additional exports follow, sorted by name.
# (round 16) With a 4th argument, the LP64 additions are FROZEN too: <frozen additions> (one name per line, '-' = a
# retired slot) keeps every listed name at its ordinal (a name gone from the build leaves '-'); only NEW names are
# appended, sorted. The full list goes to <out>.add -- commit it over <frozen additions> when it grew. Without the
# 4th argument (or with a missing file) the old order: every addition sorted (ordinals move when the set changes).
# Provenance: basis: kernel/eka/eabi/euseru.def (EPL-1.0, 2010 baseline; read for the ordinal order). derived: our
# own. not-read: n/a.
# Usage: freeze_def.py <eabi euseru.def> <our dynamic symbols, one per line> <out .def> [<frozen additions>]
import re, sys
def_path, ours_path, out_path = sys.argv[1:4]
frozen_path = sys.argv[4] if len(sys.argv) > 4 else None
ours = set(l.strip() for l in open(ours_path) if l.strip())
slots = {}
for l in open(def_path):
    m = re.match(r"\s*(\S+)\s+@\s*(\d+)", l)
    if m:
        slots[int(m.group(2))] = None if "ABSENT" in l else m.group(1)
n = max(slots, default=0)	# (round 18) an empty basis (/dev/null: a DLL without a 2010 .def)
out, used = [], set()
for o in range(1, n + 1):
    name = slots.get(o)
    if name in ours:
        out.append(name); used.add(name)
    else:
        out.append("-")
import os
frozen = [l.strip() for l in open(frozen_path) if l.strip()] if frozen_path and os.path.exists(frozen_path) else []
kept = [x if (x in ours and x not in used) else "-" for x in frozen]
extra = kept + sorted(ours - used - set(frozen))
if frozen_path:
    open(out_path + ".add", "w", newline="\n").write("\n".join(extra) + "\n")
open(out_path, "w", newline="\n").write("\n".join(out + extra) + "\n")
print("%s frozen:" % out_path.split("/")[-1] + " %d of %d euseru.def ordinals present, %d absent, %d LP64 additions from %d"
      % (len(used), n, n - len(used), len(extra), n + 1))
