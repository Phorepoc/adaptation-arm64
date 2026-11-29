#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# Rung L5 boot: the LP64 ekern (82 baseline TUs + ekern/backend + ekern/board/aboot.cpp) + the LP64 nkernsmp, linked
# with the L2 bootstrap; boot on QEMU virt with -m ${MEM:-6G}, judged by serial markers with a bounded wait.
# Provenance: our own script. Usage (toolchain-arm64): run_l5.sh <baseline dir (kernel/eka, kinc, generated)> <out>
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); BASE=$1; OUT=$2; ARCHD=$HERE/..
mkdir -p "$OUT/nk"
sh "$ARCHD/nkern/build_smp.sh" "$BASE/kernel" "$OUT/nk" > "$OUT/nk.log" 2>&1 || { tail -20 "$OUT/nk.log"; exit 1; }
LINK=1 EKBOARD=1 NKOBJ="$OUT/nk" sh "$HERE/ekern_census_lp64.sh" "$BASE" "$OUT/ek" > "$OUT/census.log" 2>&1 || true
grep -A9 "BACKEND FAIL\|census (aarch64\|UNDEFINED" "$OUT/census.log" | head -40
AS="aarch64-linux-gnu-gcc -mcpu=cortex-a53 -mno-outline-atomics -c"
$AS "$ARCHD/nkern/board/vectors.S" -o "$OUT/vectors.o"
$AS "$ARCHD/nkern/board/smp_entry.S" -o "$OUT/smp_entry.o"
$AS "$ARCHD/bootstrap/boot.S" -o "$OUT/boot.o"
aarch64-linux-gnu-ld -T "$ARCHD/nkern/board/link.ld" -z max-page-size=4096 -o "$OUT/ekern.elf" "$OUT/boot.o" \
    "$OUT/smp_entry.o" "$OUT/vectors.o" "$OUT/ek/ekern_all.o" 2> "$OUT/link.log" \
    || { grep -o "undefined reference to .*" "$OUT/link.log" | sort -u | head -40; grep -v undefined "$OUT/link.log" | head -5; exit 1; }
echo "LINK OK: ekern.elf"
aarch64-linux-gnu-objcopy -O binary "$OUT/ekern.elf" "$OUT/Image"
LOG=$OUT/l5.log; : > "$LOG"
qemu-system-aarch64 -M virt,gic-version=3,virtualization=on -cpu cortex-a53 -smp 4 -m "${MEM:-6G}" -display none \
    -monitor none -serial "file:$LOG" -kernel "$OUT/Image" -net none &
QP=$!; i=0
while [ $i -lt "${WAIT:-60}" ]; do
  grep -q "L5 NULL THREAD + TICK PASS\|FATAL\|FAULT\|Fault\|CRASH" "$LOG" 2>/dev/null && break
  i=$((i+1)); sleep 1
done
sleep 1; kill $QP 2>/dev/null || true; wait $QP 2>/dev/null || true
head -c 8000 "$LOG"; echo
grep -q "L5 NULL THREAD + TICK PASS" "$LOG" && grep -q "L5 RAM>4G PASS" "$LOG"
