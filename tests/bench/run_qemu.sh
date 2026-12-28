#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# run_qemu.sh <Image> <log> <stop regex> [seconds] -- boot an Image on QEMU virt (GICv2, 4 Cortex-A53) until the stop
# regex or a fatal line appears, or the time is up. VIRT=on|off (EL2 present), MEM, QEMU_EXTRA. The emulator always ends.
set -u
IMG=$1; LOG=$2; STOP=$3; T=${4:-40}
: > "$LOG"
timeout -k 3 $((T + 10)) qemu-system-aarch64 -M virt,gic-version=2,virtualization=${VIRT:-on} -cpu cortex-a53 -smp ${SMP:-4} \
	-m "${MEM:-1G}" -display none -monitor none -serial "file:$LOG" -kernel "$IMG" -net none ${QEMU_EXTRA:-} </dev/null &
QP=$!; i=0
while [ $i -lt "$T" ] && kill -0 $QP 2>/dev/null; do
	grep -aqE "$STOP|FATAL|SYSTEM FAULT" "$LOG" && break
	sleep 1; i=$((i + 1))
done
sleep 1; kill $QP 2>/dev/null; wait $QP 2>/dev/null
echo "== virtualization=${VIRT:-on}: stopped after ${i}s, $(wc -l < "$LOG") lines"
grep -aqE "$STOP" "$LOG"
