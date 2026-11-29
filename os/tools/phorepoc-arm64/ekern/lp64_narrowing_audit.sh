#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# lp64_narrowing_audit.sh -- rung L5 step 2: the LP64 narrowing audit. Clang's -Wshorten-64-to-32 (an AUDIT tool,
# never a build flag) over the same TU list and the same patched tree (lp64_fixes.py applied) that
# ekern_census_lp64.sh compiled: every implicit 64 -> 32-bit conversion in the neutral ekern + flexible memory model.
# Run ekern_census_lp64.sh first (it prepares <census out>/eka, ovl, kinc). Syntax-only, bounded output.
# Provenance: basis: our ekern_census_lp64.sh. derived: adapted (our own). not-read: n/a.
# Usage: lp64_narrowing_audit.sh <base holding halservices> <census out (e.g. /w/o6/ek)> <audit out>
set -u
HERE=$(cd "$(dirname "$0")" && pwd); BASE=$1; CEN=$2; OUT=$3; ARCHD=$HERE/..
OS=$(cd "$HERE/../../.." && pwd)	# the merged os/ tree (core + the adaptations, pdk tools/emitter/paths.py)
EKA=$CEN/eka; rm -rf "$OUT"; mkdir -p "$OUT"; log="$OUT/tu.log"   # one scratch log (few files: the shared disk can run out of inodes)
MMGEO=${MMGEO:-$HERE/mm}
CXX="clang++ --target=aarch64-linux-gnu -mcpu=cortex-a53 -mno-outline-atomics -ffreestanding -fno-pic -nostdinc -std=gnu++03 \
     -fno-exceptions -fno-rtti -fsyntax-only -mgeneral-regs-only -Wno-everything -Wshorten-64-to-32"
DEFS="-D__CPU_ARM64 -D__GCC32__ -D__EPOC32__ -D__SYMBIAN32__ -D__KERNEL_MODE__ -D__IN_KERNEL__ -D_UNICODE \
      -D__SMP__ -DMONITOR_THREAD_CPU_TIME -D__MEMMODEL_FLEXIBLE__ -DMM_FLEXIBLE"
MMINC="-I $MMGEO -I $EKA/include/memmodel/epoc/flexible -I $EKA/memmodel/epoc/flexible -I $EKA/memmodel/epoc/flexible/mmu \
       -I $EKA/include/memmodel/epoc/mmubase -I $EKA/memmodel/epoc/mmubase"
INCS="-I $CEN/ovl -I $ARCHD/nkern/arm64smp -I $EKA/include/nkernsmp -I $EKA/include -I $EKA/include/kernel -I $HERE/kernel \
      -I $EKA/include/memmodel/epoc $MMINC -I $EKA/memmodel/epoc -I $EKA/klib -I $EKA/common \
      -I $BASE/halservices/hal/inc -I $CEN/kinc -I $CEN/kinc/kernel"
PRE="-include $OS/toolchain/x32/port_prelude.h -include $HERE/arm64_cpu.h -include e32def.h"
TUS="$(cd "$EKA" && ls kernel/*.cpp klib/*.cpp)
common/alloc.cpp common/array.cpp common/des8.cpp common/mem.cpp common/heap_hybrid.cpp
common/debugfunction.cpp common/secure.cpp
$(cd "$EKA" && ls memmodel/epoc/*.cpp memmodel/epoc/flexible/*.cpp memmodel/epoc/flexible/mmu/*.cpp \
  memmodel/epoc/mmubase/kblockmap.cpp memmodel/epoc/mmubase/ramalloc.cpp memmodel/epoc/mmubase/defragbase.cpp)"
ok=0; bad=0; : > "$OUT/hits.txt"; : > "$OUT/clang_failed.txt"
for tu in $TUS; do
  case "$tu" in kernel/crash*|kernel/smon*|kernel/kdebug.cpp|kernel/array_eabi.cpp) continue;; esac
  if $CXX $DEFS $INCS $PRE "$EKA/$tu" 2>"$log"; then ok=$((ok+1)); else bad=$((bad+1)); echo "$tu: $(grep -m1 "error:" "$log" | cut -c1-200)" >> "$OUT/clang_failed.txt"; fi
  grep "warning:.*Wshorten-64-to-32" "$log" >> "$OUT/hits.txt"
done
sed "s|$EKA/||; s|$HERE/||" "$OUT/hits.txt" | sort -u > "$OUT/hits.uniq.txt"
echo "=== LP64 narrowing audit (clang -Wshorten-64-to-32): $ok TUs parsed, $bad clang FAIL; $(wc -l < "$OUT/hits.uniq.txt") distinct sites ==="
echo "--- by file (top 30) ---"
cut -d: -f1 "$OUT/hits.uniq.txt" | sort | uniq -c | sort -rn | head -30
