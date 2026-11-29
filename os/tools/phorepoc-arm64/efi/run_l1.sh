#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# Rungs L0 (QEMU + AAVMF reach the EFI shell) and L1 (BOOTAA64.EFI: banner, memory map, GOP, DTB, ROM.IMG) on
# QEMU AArch64 virt, headless, judged by serial markers with a bounded wait. Runs in toolchain-arm64.
# Provenance: basis: our own script. derived: n/a. not-read: n/a.
# Usage: run_l1.sh <out dir> <rom image to put on the ESP as \ROM.IMG>
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); OUT=$1; ROM=$2; mkdir -p "$OUT"
FW=/usr/share/AAVMF/AAVMF_CODE.no-secboot.fd
CC=aarch64-linux-gnu-gcc
$CC -O2 -fpic -ffreestanding -fno-builtin -nostdlib -mgeneral-regs-only -fshort-wchar -fno-stack-protector \
    -shared -Wl,-z,noseparate-code -Wl,-z,norelro -Wl,-z,max-page-size=4096 -Wl,-Ttext-segment=0x1000 -Wl,-e,efi_main -Wl,--hash-style=sysv \
    "$HERE/loader.c" -o "$OUT/loader.elf"
python3 "$HERE/elf2pe.py" "$OUT/loader.elf" "$OUT/BOOTAA64.EFI" efi_main
rm -f "$OUT/esp.img"; mkfs.vfat -C "$OUT/esp.img" 32768 >/dev/null
mmd -i "$OUT/esp.img" ::/EFI ::/EFI/BOOT
mcopy -i "$OUT/esp.img" "$OUT/BOOTAA64.EFI" ::/EFI/BOOT/BOOTAA64.EFI
mcopy -i "$OUT/esp.img" "$ROM" ::/ROM.IMG

boot() {  # $1 = log, $2 = marker, rest = extra qemu args
    LOG=$1; MARK=$2; shift 2
    cp /usr/share/AAVMF/AAVMF_VARS.fd "$OUT/vars.fd"; : > "$LOG"
    qemu-system-aarch64 -M virt,gic-version=3 -cpu cortex-a53 -smp 1 -m 2G -display none -monitor none \
        -serial "file:$LOG" -drive if=pflash,format=raw,readonly=on,file=$FW -drive if=pflash,format=raw,file="$OUT/vars.fd" \
        -net none "$@" &
    QP=$!; i=0
    while [ $i -lt 120 ] && ! grep -aq "$MARK" "$LOG"; do sleep 1; i=$((i + 1)); done
    kill $QP 2>/dev/null; wait $QP 2>/dev/null || true
    grep -aq "$MARK" "$LOG" && echo "marker '$MARK' after ${i}s" || echo "TIMEOUT waiting for '$MARK'"
}
boot "$OUT/l0.log" "Shell>"
grep -aq "Shell>" "$OUT/l0.log" && echo "L0 QEMU PASS: AAVMF reached the UEFI shell"
boot "$OUT/l1.log" "PHOREPOC LOADER DONE" -device virtio-gpu-pci -drive if=none,format=raw,file="$OUT/esp.img",id=esp -device virtio-blk-pci,drive=esp
tr -d '\033' < "$OUT/l1.log" | grep -a "PHOREPOC\|MEMMAP\|GOP\|DTB\|ROM.IMG\|loader at\|FAIL" | head -12
