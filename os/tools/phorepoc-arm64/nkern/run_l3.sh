#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# Rung L3: the neutral 2010 nkern (LP64) + nkern/arm64 + the L3 board, linked with the L2 bootstrap; boot on QEMU
# virt with -kernel (DTB in x0), judged by the "L3 PREEMPT" serial marker with a bounded wait. Provenance: our own.
# MEM=6G: RAM crosses 4 GB physical -> also requires "L5 RAM ABOVE 4G PASS" (64-bit TPhysAddr, fix F25).
# Usage (toolchain-arm64): run_l3.sh <base dir holding eka/include + eka/nkern> <out>
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); BASE=$1; OUT=$2; ARCHD=$HERE/..
OS=$(cd "$HERE/../../.." && pwd)	# the merged os/ tree (core + the adaptations, pdk tools/emitter/paths.py)
sh "$HERE/build_nkern.sh" "$BASE" "$OUT"
CXX="aarch64-linux-gnu-g++ -mcpu=cortex-a53 -mno-outline-atomics -ffreestanding -fno-pic -fno-stack-protector -nostdinc \
     -std=gnu++03 -fno-exceptions -fno-rtti -Wall -Wno-unused -mgeneral-regs-only -O2 -mcmodel=large"
DEFS="-D__CPU_ARM64 -D__GCC32__ -D__EPOC32__ -D__SYMBIAN32__ -D__KERNEL_MODE__"
INCS="-I $OUT/ovl -I $OUT/eka/include -I $OUT/eka/include/nkern -I $HERE/arm64"
PRE="-include $OS/toolchain/x32/port_prelude.h -include e32def.h"
CC="aarch64-linux-gnu-gcc -mcpu=cortex-a53 -mno-outline-atomics -O2 -ffreestanding -fno-builtin -nostdlib -mgeneral-regs-only -mcmodel=large -fno-pic -fno-stack-protector"
$CXX $DEFS $INCS $PRE -c "$HERE/board/board_threads.cpp" -o "$OUT/board_threads.o"
$CC -c "$HERE/board/board.c" -o "$OUT/board.o"
$CC -c "$HERE/board/vectors.S" -o "$OUT/vectors.o"
aarch64-linux-gnu-gcc -mcpu=cortex-a53 -mno-outline-atomics -c "$HERE/board/fpu.S" -o "$OUT/fpu.o"   # L3b: FP allowed here only
$CC -c "$HERE/arm64/arm64_ctxsw.S" -o "$OUT/arm64_ctxsw.o"
$CC -c "$ARCHD/bootstrap/boot.S" -o "$OUT/boot.o"
aarch64-linux-gnu-ld -T "$HERE/board/link.ld" -z max-page-size=4096 -o "$OUT/l3.elf" "$OUT/boot.o" "$OUT/board.o" \
    "$OUT/vectors.o" "$OUT/fpu.o" "$OUT/board_threads.o" "$OUT"/nklib.o "$OUT"/nk_timer.o "$OUT"/dfcs.o "$OUT"/sched.o \
    "$OUT"/nkern.o "$OUT"/nkerns.o "$OUT"/arm64_atomics.o "$OUT"/arm64_ncutils.o "$OUT"/arm64_ncsched.o \
    "$OUT/arm64_ctxsw.o" 2> "$OUT/link.log" || { grep -o "undefined reference to .*" "$OUT/link.log" | sort -u | head -40; exit 1; }
echo "LINK OK: the neutral nkern + arm64 backend + board close (zero unresolved)"
aarch64-linux-gnu-objcopy -O binary "$OUT/l3.elf" "$OUT/Image"
LOG=$OUT/l3.log; : > "$LOG"
qemu-system-aarch64 -M virt,gic-version=3,virtualization=on -cpu cortex-a53 -m ${MEM:-2G} -display none -monitor none \
    -serial "file:$LOG" -kernel "$OUT/Image" -net none &
QP=$!; i=0
while [ $i -lt 40 ] && ! grep -aq "L3 PREEMPT\|FATAL\|NKFault" "$LOG"; do sleep 1; i=$((i + 1)); done
kill $QP 2>/dev/null; wait $QP 2>/dev/null || true
head -c 3000 "$LOG" | tr -d '\r' | head -15
grep -aq "L3 PREEMPT PASS" "$LOG" && grep -aq "L3b LAZY FP PASS" "$LOG" || { echo "no PASS markers after ${i}s"; exit 1; }
case "${MEM:-2G}" in [5-9]G|[1-9][0-9]G) grep -aq "L5 RAM ABOVE 4G PASS" "$LOG" || { echo "no RAM-above-4G PASS (MEM=$MEM)"; exit 1; };; esac
