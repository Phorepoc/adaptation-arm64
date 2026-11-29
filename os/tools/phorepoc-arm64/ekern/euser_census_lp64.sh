#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# euser_census_lp64.sh -- rung L6, first work item: the compile census of the arch-NEUTRAL euser (euser.mmh's
# cbase, us_*, ../common, maths, epoc/up_* TUs; the epoc/arm|x86 .cia/.cpp are arch work) for AArch64 LP64 with
# the real LP64 type model (e32def.h overlay + lp64_fixes.py) and no -fpermissive: the error list is the euser LP64
# audit list. Uses the tree ekern_census_lp64.sh prepared (<census out>/eka, ovl). Compile-only, bounded output.
# Provenance: basis: our ekern_census_lp64.sh. derived: adapted (our own). not-read: n/a.
# Usage: euser_census_lp64.sh <census out (e.g. /w/o6/ek)> <out>
set -u
HERE=$(cd "$(dirname "$0")" && pwd); CEN=$1; OUT=$2; ARCHD=$HERE/..
OS=$(cd "$HERE/../../.." && pwd)	# the merged os/ tree (core + the adaptations, pdk tools/emitter/paths.py)
EKA=$CEN/eka; rm -rf "$OUT"; mkdir -p "$OUT"; log="$OUT/tu.log"
CXX="aarch64-linux-gnu-g++ -mcpu=cortex-a53 -mno-outline-atomics -ffreestanding -fno-pic -fno-stack-protector -nostdinc -std=gnu++03 \
     -fno-exceptions -fno-rtti -fno-strict-aliasing -fshort-wchar -Wall -Wno-unused -Wno-invalid-offsetof -O2 -fsyntax-only"
DEFS="-D__CPU_ARM64 -D__GCC32__ -D__EPOC32__ -D__SYMBIAN32__ -D_UNICODE -D__EXPORT_MEMCPY__ -D__SMP__"
INCS="-I $CEN/ovl -I $EKA/euser -I $EKA/euser/unicode -I $EKA/include -I $EKA/common -I $CEN/kinc -I $CEN/kinc/kernel"
PRE="-include $OS/toolchain/x32/port_prelude.h -include $HERE/arm64_cpu.h -include e32def.h"
TUS="$(cd "$EKA/euser" && ls cbase/ub_*.cpp us_*.cpp locmapping.cpp maths/um_*.cpp epoc/up_*.cpp)
../common/array.cpp ../common/des8.cpp ../common/des16.cpp ../common/alloc.cpp ../common/heap_hybrid.cpp
../common/debugfunction.cpp ../common/mem.cpp ../common/secure.cpp"
ok=0; bad=0; : > "$OUT/failed.txt"; : > "$OUT/errors.txt"
for tu in $TUS; do
  if $CXX $DEFS $INCS $PRE "$EKA/euser/$tu" 2>"$log"; then ok=$((ok+1)); else
    bad=$((bad+1)); echo "$tu $(grep -c "error:" "$log")" >> "$OUT/failed.txt"; grep "error:" "$log" >> "$OUT/errors.txt"; fi
done
sed "s|$EKA/||; s|$CEN/||" "$OUT/errors.txt" | sort -u > "$OUT/errors.uniq.txt"
echo "=== euser LP64 census (aarch64, no -fpermissive): $ok OK, $bad FAIL; $(wc -l < "$OUT/errors.uniq.txt") distinct error sites ==="
echo "--- by message (top 15) ---"
sed 's/.*error: //' "$OUT/errors.uniq.txt" | sed "s/'[^']*'/X/g" | sort | uniq -c | sort -rn | head -15
echo "--- by file (top 20) ---"
cut -d: -f1 "$OUT/errors.uniq.txt" | sort | uniq -c | sort -rn | head -20
