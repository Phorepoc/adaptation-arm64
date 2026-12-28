#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# cost.sh [base|new ...] -- what the hypervisor costs when no guest runs: the same bench image (euser, hal, efsrv, efile and
# switchcost.exe) on the kernel of the `base` checkouts (/hv/base/{adaptation-arm64,kernel-lp64}, the public main) and on the working branches; the
# kernel's sizes and switchcost's lines. With -icount the numbers count instructions and repeat. VIRT=on|off. Runs in the
# container (hv.sh cost 170 bash test/cost.sh base). PROG=threadleak = that program instead.
set -eu
P=${PROG:-switchcost}; HERE=$(cd "$(dirname "$0")/.." && pwd); I=/o/build/arm64img
export PHOREPOC_PDK=/hv/pdk PHOREPOC_CORE=/hv/core PHOREPOC_SYMBIAN=/base PHOREPOC_BUILD=/o/build PHOREPOC_KERNEL_LP64=/hv/kernel-lp64 PYTHONDONTWRITEBYTECODE=1
(cd / && git config --global --add safe.directory '*')
[ -n "${KEEP:-}" ] || python3 "$HERE/test/build_extra.py" $P "$HERE/test/$P.mmp" > /o/log/$P.log 2>&1 || { tail -5 /o/log/$P.log | cut -c1-300; exit 1; }
for w in "${@:-base}"; do
	O=/o/cost/$w; mkdir -p $O
	if [ -z "${KEEP:-}" ]; then
		{ for f in euser.dll hal.dll efsrv.dll efile.exe; do printf -- '--xip\nSys\\Bin\\%s=%s\n' "$f" "$I/$f"; done
		  printf -- '--xip\nSys\\Bin\\estart.exe=%s\n' "$I/$P.exe"; } > $O/rom.args
		python3 /hv/pdk/tools/p64rom.py $O/rom.args $O/rom.bin --images $I --secondary-name efile.exe > $O/rom.log 2>&1 || { tail -5 $O/rom.log; exit 1; }
		if [ $w = base ]; then export HV_ARM64=/hv/base/adaptation-arm64 HV_LP64=/hv/base/kernel-lp64; else export HV_ARM64= HV_LP64=; fi
		ROMFILES=$O/rom.bin KOUT=$O/k bash "$HERE/build_kernel.sh" > $O/build.log 2>&1 || { tail -5 $O/build.log | cut -c1-300; exit 1; }
	fi
	E=$O/k/ekern.elf
	echo "$w: sections $(aarch64-linux-gnu-size $E | tail -1 | awk '{print "text " $1 " data " $2 " bss " $3}'), without the ROM's $(stat -c %s $O/rom.bin) bytes"
	QEMU_EXTRA="-icount shift=0,sleep=off" bash "$HERE/run_qemu.sh" $O/k/Image $O/log.${VIRT:-on} '\[cost\] END' ${T:-60} || true
	grep -a '\[cost\]' $O/log.${VIRT:-on} | sed "s/^/$w: /" | head -12
done
