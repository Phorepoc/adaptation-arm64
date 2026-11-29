#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# Rung L4: compile the arch-neutral 2010 nkernsmp (+ nkern/nklib.cpp) for AArch64 LP64 with the guarded fixes in
# lp64_fixes.py and the arm64 SMP backend (arm64smp/). Mirrors tools/phorepoc-x86/port/build_nkernsmp_link.sh.
# Provenance: our own script. Usage (toolchain-arm64): build_smp.sh <base dir with eka/{include,nkern,nkernsmp}> <out>
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); BASE=$1; OUT=$2; ARCHD=$HERE/..
OS=$(cd "$HERE/../../.." && pwd)	# the merged os/ tree (core + the adaptations, pdk tools/emitter/paths.py)
rm -rf "$OUT/eka" "$OUT/ovl"; mkdir -p "$OUT/eka" "$OUT/ovl"
cp -r "$BASE/eka/include" "$BASE/eka/nkern" "$BASE/eka/nkernsmp" "$OUT/eka/"
python3 "$OS/toolchain/lp64/lp64_fixes.py" "$OUT/eka"
python3 "$OS/toolchain/lp64/mk_lp64_e32def.py" "$OUT/eka/include/e32def.h" "$OUT/ovl/e32def.h"
CXX="aarch64-linux-gnu-g++ -mcpu=${MCPU:-cortex-a53} ${MCPU_EXTRA:-} -ffreestanding -fno-pic -fno-stack-protector -nostdinc \
     -std=gnu++03 -fno-exceptions -fno-rtti -fno-lifetime-dse -fno-strict-aliasing -fno-delete-null-pointer-checks \
     -Wall -Wno-unused -mgeneral-regs-only -O2 -mcmodel=large"
# the SAME NThread-layout flags as ekern (ekern_census_lp64.sh): MONITOR_THREAD_CPU_TIME + arm64_cpu.h (L5)
DEFS="-D__CPU_ARM64 -D__GCC32__ -D__EPOC32__ -D__SYMBIAN32__ -D__KERNEL_MODE__ -D__SMP__ -DMONITOR_THREAD_CPU_TIME ${EXTRA_DEFS:-}"
INCS="-I $HERE/arm64smp -I $OUT/ovl -I $OUT/eka/include -I $OUT/eka/include/nkernsmp"
PRE="-include $OS/toolchain/x32/port_prelude.h -include $ARCHD/ekern/arm64_cpu.h -include e32def.h"
fail=0
for spec in nklib.cpp:nkern nkern.cpp:nkernsmp nkerns.cpp:nkernsmp sched.cpp:nkernsmp dfcs.cpp:nkernsmp \
            nk_timer.cpp:nkernsmp nk_irq.cpp:nkernsmp nk_bal.cpp:nkernsmp; do
    f=${spec%%:*}; d=${spec##*:}; o=$OUT/${f%.cpp}.o
    if $CXX $DEFS $INCS $PRE -c "$OUT/eka/$d/$f" -o "$o" 2> "$o.log"; then echo "  $f OK"
    else echo "  $f FAIL ($(grep -c 'error:' "$o.log") errors)"; grep 'error:' "$o.log" | sed "s|$OUT/eka/||" | head -${ERRS:-8}; fail=1; fi
done
for f in arm64s_atomics arm64s_ncutils arm64s_ncsched; do
    [ -e "$HERE/arm64smp/$f.cpp" ] || continue
    if $CXX $DEFS $INCS $PRE -c "$HERE/arm64smp/$f.cpp" -o "$OUT/$f.o" 2> "$OUT/$f.log"; then echo "  $f.cpp OK"
    else echo "  $f.cpp FAIL"; grep 'error:' "$OUT/$f.log" | head -12; fail=1; fi
done
exit $fail
