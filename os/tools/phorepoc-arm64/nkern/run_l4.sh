#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# Rung L4: the neutral 2010 nkernsmp (LP64) + nkern/arm64smp + the SMP board, linked with the L2 bootstrap; boot on
# QEMU virt with 4 CPUs (-kernel, DTB in x0), judged by the "L4 SMP" serial marker with a bounded wait.
# Provenance: our own script. Usage (toolchain-arm64): run_l4.sh <base dir with eka/{include,nkern,nkernsmp}> <out>
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); BASE=$1; OUT=$2; ARCHD=$HERE/..
OS=$(cd "$HERE/../../.." && pwd)	# the merged os/ tree (core + the adaptations, pdk tools/emitter/paths.py)
sh "$HERE/build_smp.sh" "$BASE" "$OUT"
CXX="aarch64-linux-gnu-g++ -mcpu=cortex-a53 -mno-outline-atomics -ffreestanding -fno-pic -fno-stack-protector -nostdinc \
     -std=gnu++03 -fno-exceptions -fno-rtti -fno-lifetime-dse -fno-strict-aliasing -fno-delete-null-pointer-checks \
     -Wall -Wno-unused -mgeneral-regs-only -O2 -mcmodel=large"
DEFS="-D__CPU_ARM64 -D__GCC32__ -D__EPOC32__ -D__SYMBIAN32__ -D__KERNEL_MODE__ -D__SMP__ -DMONITOR_THREAD_CPU_TIME"
INCS="-I $HERE/arm64smp -I $OUT/ovl -I $OUT/eka/include -I $OUT/eka/include/nkernsmp"
PRE="-include $OS/toolchain/x32/port_prelude.h -include $ARCHD/ekern/arm64_cpu.h -include e32def.h"
AS="aarch64-linux-gnu-gcc -mcpu=cortex-a53 -mno-outline-atomics -c"
$CXX $DEFS $INCS $PRE -c "$HERE/board/board_smp.cpp" -o "$OUT/board_smp.o" 2> "$OUT/board_smp.log" \
    || { grep 'error' "$OUT/board_smp.log" | head -20; exit 1; }
$AS "$HERE/board/vectors.S" -o "$OUT/vectors.o"
$AS "$HERE/board/smp_entry.S" -o "$OUT/smp_entry.o"
$AS "$ARCHD/bootstrap/boot.S" -o "$OUT/boot.o"
aarch64-linux-gnu-ld -T "$HERE/board/link.ld" -z max-page-size=4096 -o "$OUT/l4.elf" "$OUT/boot.o" "$OUT/smp_entry.o" \
    "$OUT/vectors.o" "$OUT/board_smp.o" "$OUT"/nklib.o "$OUT"/nkern.o "$OUT"/nkerns.o "$OUT"/sched.o "$OUT"/dfcs.o \
    "$OUT"/nk_timer.o "$OUT"/nk_irq.o "$OUT"/nk_bal.o "$OUT"/arm64s_atomics.o "$OUT"/arm64s_ncutils.o \
    "$OUT"/arm64s_ncsched.o 2> "$OUT/link.log" \
    || { grep -o "undefined reference to .*" "$OUT/link.log" | sort -u | head -40; grep -v undefined "$OUT/link.log" | head -5; exit 1; }
echo "LINK OK: the neutral nkernsmp + arm64 SMP backend + board close (zero unresolved)"
aarch64-linux-gnu-objcopy -O binary "$OUT/l4.elf" "$OUT/Image"
LOG=$OUT/l4.log; : > "$LOG"
qemu-system-aarch64 -M virt,gic-version=3,virtualization=on -cpu cortex-a53 -smp 4 -m 2G -display none -monitor none \
    -serial "file:$LOG" -kernel "$OUT/Image" -net none &
QP=$!; i=0
while [ $i -lt 60 ] && ! grep -aq "L4 SMP\|FATAL\|NKFault" "$LOG"; do sleep 1; i=$((i + 1)); done
sleep 1; kill $QP 2>/dev/null; wait $QP 2>/dev/null || true
head -c 4000 "$LOG" | tr -d '\r' | head -30
grep -aq "L4 SMP PASS" "$LOG" || { echo "no PASS marker after ${i}s"; exit 1; }
