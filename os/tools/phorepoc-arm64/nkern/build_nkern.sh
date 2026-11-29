#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# Rung L3: compile the arch-NEUTRAL 2010 nkern (unmodified except the guarded LP64 fixes in lp64_fixes.py) for AArch64 LP64,
# with the e32def.h LP64 overlay and the arm64 backend; link-check that the symbol surface closes.
# Mirrors tools/phorepoc-x86/port/build_nkern_probe.sh (the x64 sibling). Provenance: our own script.
# Usage (toolchain-arm64): build_nkern.sh <base dir holding eka/include + eka/nkern> <out>
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); BASE=$1; OUT=$2; ARCHD=$HERE/../..
OS=$(cd "$HERE/../../.." && pwd)	# the merged os/ tree (core + the adaptations, pdk tools/emitter/paths.py)
rm -rf "$OUT/eka" "$OUT/ovl"; mkdir -p "$OUT/eka" "$OUT/ovl"
cp -r "$BASE/eka/include" "$BASE/eka/nkern" "$BASE/eka/nkernsmp" "$OUT/eka/"
python3 "$OS/toolchain/lp64/lp64_fixes.py" "$OUT/eka"
python3 "$OS/toolchain/lp64/mk_lp64_e32def.py" "$OUT/eka/include/e32def.h" "$OUT/ovl/e32def.h"
CXX="aarch64-linux-gnu-g++ -mcpu=cortex-a53 -mno-outline-atomics -ffreestanding -fno-pic -fno-stack-protector -nostdinc \
     -std=gnu++03 -fno-exceptions -fno-rtti -Wall -Wno-unused -mgeneral-regs-only -O2 -mcmodel=large"
DEFS="-D__CPU_ARM64 -D__GCC32__ -D__EPOC32__ -D__SYMBIAN32__ -D__KERNEL_MODE__"
INCS="-I $OUT/ovl -I $OUT/eka/include -I $OUT/eka/include/nkern -I $HERE/arm64"
PRE="-include $OS/toolchain/x32/port_prelude.h -include e32def.h"
fail=0
for f in nklib nk_timer dfcs sched nkern nkerns; do
    if $CXX $DEFS $INCS $PRE -c "$OUT/eka/nkern/$f.cpp" -o "$OUT/$f.o" 2> "$OUT/$f.log"; then echo "  $f.cpp OK"
    else echo "  $f.cpp FAIL ($(grep -c 'error:' "$OUT/$f.log") errors)"; grep 'error:' "$OUT/$f.log" | head -${ERRS:-8}; fail=1; fi
done
for f in arm64_atomics arm64_ncutils arm64_ncsched; do
    [ -e "$HERE/arm64/$f.cpp" ] || continue
    if $CXX $DEFS $INCS $PRE -c "$HERE/arm64/$f.cpp" -o "$OUT/$f.o" 2> "$OUT/$f.log"; then echo "  $f.cpp OK"
    else echo "  $f.cpp FAIL"; grep 'error:' "$OUT/$f.log" | head -8; fail=1; fi
done
exit $fail
