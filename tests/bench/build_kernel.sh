#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# build_kernel.sh -- the public arm64 kernel (adaptation-arm64 recipes/kernel.sh) with the bench's QEMU virt board.
# Runs in ghcr.io/phorepoc/arm; mounts (hv.sh): /hv = the repositories, /base = the 2010 sources (read only), /o = the output volume.
# HV_ARM64, HV_LP64 = other checkouts of the two kernel repositories (test/cost.sh).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
export PHOREPOC_PDK=/hv/pdk PHOREPOC_CORE=/hv/core PHOREPOC_SYMBIAN=/base PHOREPOC_KERNEL_LP64=${HV_LP64:-/hv/kernel-lp64}
export PHOREPOC_BUILD=/o/build KOUT=${KOUT:-/o/k} PHOREPOC_ARM64_BOARD=$HERE/board
export HV_SRCS="${HV_SRCS:-}" HV_OBJS="${HV_OBJS:-}" HV_DEFS="${HV_DEFS:-}"
mkdir -p "$KOUT"
# the first user process the kernel starts: the bench's freestanding hello (board/hello.c), or HELLO_EXE=<a P64Image EXE> with
# EUSER_DLL=<euser.dll>
H=${KOUT}/hello; mkdir -p "$H"
if [ -n "${HELLO_EXE:-}" ]; then cp "$HELLO_EXE" "$H/hello.exe"; else
  aarch64-linux-gnu-gcc -O2 -fpic -ffreestanding -fno-builtin -nostdlib -mgeneral-regs-only -fomit-frame-pointer -fno-stack-protector \
    -shared -Wl,-Bsymbolic -Wl,-z,noseparate-code -Wl,-z,max-page-size=4096 -Wl,-z,norelro -Wl,--hash-style=sysv -Wl,-e,_E32Startup \
    "$HERE/board/hello.c" -o "$H/hello.elf"
  python3 /hv/pdk/tools/emitter/p64image.py build "$H/hello.elf" "$H/hello.exe" --exe --entry _E32Startup --uid3 0xE0640006
fi
bin_o() { (cd "$H" && aarch64-linux-gnu-objcopy -I binary -O elf64-littleaarch64 -B aarch64 "$1" "$2"); HV_OBJS="$HV_OBJS $H/$2"; }
bin_o hello.exe hello.o
if [ -n "${EUSER_DLL:-}" ]; then cp "$EUSER_DLL" "$H/euser.dll"; bin_o euser.dll euser.o; fi
bash "${HV_ARM64:-/hv/adaptation-arm64}/recipes/kernel.sh"
