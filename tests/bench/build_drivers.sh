#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# build_drivers.sh -- the virtual machine drivers as files, against the kernel in KOUT (build_kernel.sh before it): phehv.ldd (neutral),
# phehv_arm64.pdd (the arm64 back end) and phehvtest.ldd (its test) -> $KOUT/drivers. LIST=1 only prints the names they need from the
# kernel that its export list does not have.
set -eu
export PHOREPOC_PDK=/hv/pdk KOUT=${KOUT:-/o/k}
K=/hv/kernel-lp64/os/drivers/hv; A=/hv/adaptation-arm64/os/drivers/hv; R=/hv/adaptation-arm64/recipes/driver.sh
export DRIVER_FLAGS="-I$K -I$A -I/hv/adaptation-arm64/os/kernel/arm64/hyp"
D=$KOUT/drivers; mkdir -p "$D"
if [ "${LIST:-0}" = 1 ]; then
	. "$KOUT/driver.env"; T=$KOUT/drv/list; mkdir -p "$T"
	for s in $K/phehv_ldd.cpp $A/hv_arm64.cpp $A/selftest.cpp; do
		${CXX/-mcmodel=small/-mcmodel=large} $DEFS $INCS $DRIVER_FLAGS $PRE -c "$s" -o "$T/$(basename "$s").o" 2>"$T/err" || { grep -m8 error "$T/err" | cut -c1-240; exit 1; }
	done
	aarch64-linux-gnu-nm -u "$T"/*.o | awk 'NF == 2 {print $2}' | sort -u > "$T/und"
	sort -u "$KOUT/ekern.lp64.def" | comm -23 "$T/und" - | while read -r n; do
		grep -qx "$n" "$KOUT/ekern.syms" && echo "in the kernel: $n $(echo "$n" | aarch64-linux-gnu-c++filt)" || echo "nowhere: $n"; done
	exit 0
fi
bash $R "$D/phehv.ldd" 0xE7017203 $K/phehv_ldd.cpp
bash $R "$D/phehv_arm64.pdd" 0xE7017204 $A/hv_arm64.cpp
bash $R "$D/phehvtest.ldd" 0xE7017205 $A/selftest.cpp $A/selftest_guest.S
