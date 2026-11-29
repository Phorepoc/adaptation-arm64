#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# Rung L0: build the hello image as an AArch64 ET_DYN, emit P64Image, run the round-trip self-check,
# and prove the ABS32 rejection. Runs in toolchain-arm64. Provenance: basis: our own script.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); OUT=${1:-/w/out/hello}; mkdir -p "$OUT"
EM=$HERE/../../../emitter/p64image.py
CC=aarch64-linux-gnu-gcc
CF="-O2 -fpic -ffreestanding -fno-builtin -nostdlib -mgeneral-regs-only"
LF="-shared -Wl,-z,noseparate-code -Wl,-z,max-page-size=4096 -Wl,-z,norelro -Wl,--hash-style=sysv -Wl,-e,E32Main"
$CC $CF $LF "$HERE/hello.c" -o "$OUT/hello.elf"
python3 "$EM" build "$OUT/hello.elf" "$OUT/hello.exe" --exe --entry E32Main --export HelloMsg --export HelloCall --export HelloSelf --export Counter --uid3 0xE0640001
python3 "$EM" check "$OUT/hello.elf" "$OUT/hello.exe" --export HelloMsg --export HelloCall --export HelloSelf --export Counter
$CC $CF $LF -Wl,-z,notext "$HERE/bad32.c" -o "$OUT/bad32.elf" 2> "$OUT/bad32.ld.log" || { echo "P64IMAGE ABS32 REJECT PASS (the linker already refuses it)"; head -3 "$OUT/bad32.ld.log"; exit 0; }
if python3 "$EM" build "$OUT/bad32.elf" "$OUT/bad32.img" > "$OUT/bad32.log" 2>&1; then
    echo "P64IMAGE ABS32 REJECT FAIL"; exit 1
fi
echo "P64IMAGE ABS32 REJECT PASS: $(tail -1 "$OUT/bad32.log")"
