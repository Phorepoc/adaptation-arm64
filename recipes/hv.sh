#!/usr/bin/env bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0

# recipes/hv.sh OUT -- what a 64-bit image carries for virtual machines: the drivers phehv.ldd (kernel-lp64) and phehv_arm64.pdd
# (os/drivers/hv) as files, and core's monitor program phevmm. A board's image recipe runs it before it makes the ROM file list and
# gives OUT/rom.args to pdk tools/p64romfiles.sh (P64_EXTRA_ARGS). Same container and environment as recipes/kernel.sh; IMAGES = the
# directory of the arm64 images. HV_TEST=1 = also phehvtest.ldd, the self test (`phevmm --selftest`), not for normal images.
# The drivers import ekern.exe by ordinal, so the kernel's export list comes first: kernel.sh stops after it (EXPORTS_ONLY=1).
set -eu
PDK="${PHOREPOC_PDK:?}"; OUT="${1:?hv.sh OUT}"; IMAGES="${IMAGES:?the directory of the arm64 images}"
A="$(cd "$(dirname "$0")/.." && pwd)"; KLP="${PHOREPOC_KERNEL_LP64:-$PDK/../kernel-lp64}"
rm -rf "$OUT"; mkdir -p "$OUT/drivers"
export KOUT="$OUT/kernel"
EXPORTS_ONLY=1 ROMFILES=/nonexistent bash "$A/recipes/kernel.sh" > "$OUT/kernel.log" 2>&1 || { tail -5 "$OUT/kernel.log" >&2; exit 1; }
K="$KLP/os/drivers/hv"; H="$A/os/drivers/hv"
export DRIVER_FLAGS="-I$K -I$H -I$A/os/kernel/arm64/hyp"
bash "$A/recipes/driver.sh" "$OUT/drivers/phehv.ldd" 0xE7017203 "$K/phehv_ldd.cpp"
bash "$A/recipes/driver.sh" "$OUT/drivers/phehv_arm64.pdd" 0xE7017204 "$H/hv_arm64.cpp"
[ "${HV_TEST:-0}" = 0 ] || bash "$A/recipes/driver.sh" "$OUT/drivers/phehvtest.ldd" 0xE7017205 "$H/selftest.cpp" "$H/selftest_guest.S"
python3 "$PDK/tools/emitter/build_mmp_x32.py" --arch arm64 phevmm > "$OUT/phevmm.log" 2>&1 || { tail -5 "$OUT/phevmm.log" >&2; exit 1; }
[ -f "$IMAGES/phevmm.exe" ] || { echo "hv.sh: no phevmm.exe in $IMAGES" >&2; exit 1; }
{ printf -- '--xip\nSys\\Bin\\phevmm.exe=%s\n' "$IMAGES/phevmm.exe"
  for f in "$OUT"/drivers/*; do printf -- '--data\nSys\\Bin\\%s=%s\n' "$(basename "$f")" "$f"; done; } > "$OUT/rom.args"
rm -rf "$KOUT/obj" "$KOUT/eka" "$KOUT/kinc"
echo "virtual machines: $(ls "$OUT/drivers" | tr '\n' ' ')and phevmm.exe"
