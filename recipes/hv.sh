#!/usr/bin/env bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0

# recipes/hv.sh OUT -- what a 64-bit image carries for virtual machines: the drivers phehv.ldd (kernel-lp64) and phehv_arm64.pdd
# (os/drivers/hv) as files, core's monitor program phevmm with its network part phevmnet, the app over it, phemachines, and the window
# for a guest's screen, phevmview. A board's image recipe runs it before it makes the ROM file list and
# gives OUT/rom.args to pdk tools/p64romfiles.sh (P64_EXTRA_ARGS). Same container and environment as recipes/kernel.sh; IMAGES = the
# directory of the arm64 images. The firmware uefi.fd and the licence texts of what others wrote come from UEFI=<the OUT of recipes/uefi.sh>
# or, without it, from the release recipes/uefi.lock names, checked by its sums. HV_TEST=1 = also phehvtest.ldd, the self test (`phevmm --selftest`), not for normal images.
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
mmp() { python3 "$PDK/tools/emitter/build_mmp_x32.py" --arch arm64 "$@" > "$OUT/phevmm.log" 2>&1 || { tail -5 "$OUT/phevmm.log" >&2; exit 1; }; }
python3 "$PDK/tools/emitter/build_mmp.py" --rsc phemachines phevmview > "$OUT/rsc.log" 2>&1 || { tail -5 "$OUT/rsc.log" >&2; exit 1; }
mmp phevmm phevmnet phemachines phevmview
RSC="${PHOREPOC_BUILD:?}/rsc"; ICON="${PHOREPOC_CORE:?}/os/src/phemachines/data/phemachines_icon.mif"
for f in "$IMAGES/phevmm.exe" "$IMAGES/phevmnet.dll" "$IMAGES/phemachines.exe" "$IMAGES/phevmview.exe" "$RSC/resource/apps/phemachines.rsc" "$RSC/private/10003a3f/apps/phemachines_reg.rsc" \
	"$RSC/resource/apps/phevmview.rsc" "$RSC/private/10003a3f/apps/phevmview_reg.rsc" "$ICON"; do
	[ -f "$f" ] || { echo "hv.sh: no $f" >&2; exit 1; }
done
{ for f in phevmm phemachines phevmview; do printf -- '--xip\nSys\\Bin\\%s.exe=%s\n' "$f" "$IMAGES/$f.exe"; done
  printf -- '--xip\nSys\\Bin\\phevmnet.dll=%s\n' "$IMAGES/phevmnet.dll"
  for f in phemachines phevmview; do
	printf -- '--data\nResource\\apps\\%s.rsc=%s\n' "$f" "$RSC/resource/apps/$f.rsc"
	printf -- '--data\nPrivate\\10003a3f\\apps\\%s_reg.rsc=%s\n' "$f" "$RSC/private/10003a3f/apps/${f}_reg.rsc"
  done
  printf -- '--data\nResource\\apps\\phemachines_icon.mif=%s\n' "$ICON"
  for f in "$OUT"/drivers/*; do printf -- '--data\nSys\\Bin\\%s=%s\n' "$(basename "$f")" "$f"; done; } > "$OUT/rom.args"
# the firmware, and the texts that go with it and with the network part (libslirp)
F="$OUT/firmware"; mkdir -p "$F"
if [ -n "${UEFI:-}" ]; then
	cp "$UEFI/uefi.fd" "$F/uefi.fd"; cp "$UEFI/licences/edk2.txt" "$F/edk2-licence.txt"; cp "$UEFI/licences/openssl.txt" "$F/openssl-licence.txt"
else
	L="$A/recipes/uefi.lock"; TAG="$(sed -n 's/^release //p' "$L")"
	grep -E '^[0-9a-f]{64}  ' "$L" | while read -r sum f; do
		curl -fsSL --retry 5 --retry-all-errors -o "$F/$f" "https://github.com/Phorepoc/adaptation-arm64/releases/download/$TAG/$f"
		echo "$sum  $F/$f" | sha256sum -c --status || { echo "hv.sh: $f is not the file uefi.lock names" >&2; exit 1; }
	done
fi
cp "$PHOREPOC_CORE/os/third_party/libslirp/COPYRIGHT" "$F/libslirp-licence.txt"
{ printf -- '--data\nResource\\phevmm\\uefi.fd=%s\n' "$F/uefi.fd"
  for f in edk2 openssl libslirp; do printf -- '--data\nResource\\phevmm\\licences\\%s.txt=%s\n' "$f" "$F/$f-licence.txt"; done; } >> "$OUT/rom.args"
for f in uefi.fd edk2-licence.txt openssl-licence.txt libslirp-licence.txt; do [ -s "$F/$f" ] || { echo "hv.sh: no $f" >&2; exit 1; }; done
rm -rf "$KOUT/obj" "$KOUT/eka" "$KOUT/kinc"
echo "virtual machines: $(ls "$OUT/drivers" | tr '\n' ' ')phevmm.exe phevmnet.dll phemachines.exe phevmview.exe uefi.fd"
