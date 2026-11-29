#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# Rung L2: build the bootstrap as an arm64 Image, boot it with QEMU -kernel (no firmware: DTB in x0) at EL2
# (virtualization=on) and at EL1, judged by serial markers with a bounded wait. Provenance: our own script.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); OUT=${1:-/w/out/l2}; mkdir -p "$OUT"
CC=aarch64-linux-gnu-gcc
CF="-O2 -ffreestanding -fno-builtin -nostdlib -mgeneral-regs-only -mcmodel=large -fno-pic -fno-stack-protector"
$CC $CF -c "$HERE/boot.S" -o "$OUT/boot.o"
$CC $CF -c "$HERE/kmain.c" -o "$OUT/kmain.o"
aarch64-linux-gnu-ld -T "$HERE/link.ld" -z max-page-size=4096 "$OUT/boot.o" "$OUT/kmain.o" -o "$OUT/boot.elf"
aarch64-linux-gnu-objcopy -O binary "$OUT/boot.elf" "$OUT/Image"
for MACH in "virt,gic-version=3,virtualization=on" "virt,gic-version=3"; do
    LOG="$OUT/l2-$(echo $MACH | tr ',=' '__').log"; : > "$LOG"
    qemu-system-aarch64 -M "$MACH" -cpu cortex-a53 -m 2G -display none -monitor none -serial "file:$LOG" \
        -kernel "$OUT/Image" -net none &
    QP=$!; i=0
    while [ $i -lt 30 ] && ! grep -aq "BOOTSTRAP DONE" "$LOG"; do sleep 1; i=$((i + 1)); done
    kill $QP 2>/dev/null; wait $QP 2>/dev/null || true
    echo "== $MACH"; head -c 2000 "$LOG" | tr -d '\r' | head -8
    grep -aq "BOOTSTRAP DONE" "$LOG" || echo "TIMEOUT"
done
