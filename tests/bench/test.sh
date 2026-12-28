#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# test.sh -- the self test of the back end, from Git Bash: the kernel, the driver files and phevmm, then an image whose only program is
# phevmm with selftest=N (default 2 = once; N=6 STOP=nothing WAIT=60 = five times, to compare the free RAM), booted with EL2 and without it (there the driver must refuse the machine).
cd "$(dirname "$0")" || exit 1
bash hv.sh t-k 170 env KOUT=/o/kd bash -c 'bash build_kernel.sh && bash build_drivers.sh' 2>&1 | grep -E 'FAIL|rror|kernel ok|driver ok'
bash hv.sh t-u 170 bash build_user.sh euser hal efsrv efile phevmm 2>&1 | grep -E 'FAILED|rror|^ok'
bash hv.sh t-i 170 env NO_GUEST=1 bash build_linux.sh /o/t selftest=${N:-2} console=serial 2>&1 | grep -E 'FAIL|rror|kernel ok'
for v in ${MODES:-on off}; do
	VIRT=$v bash hv.sh t-b 100 bash run_qemu.sh /o/t/k/Image /o/t/$v.log "${STOP:-before [0-9]+ KB}" "${WAIT:-60}" 2>/dev/null
	bash hv.sh t-c 20 sh -c "grep -aE '\[hv\]|\[vm\]|G1|FATAL|FAULT|Fault' /o/t/$v.log | cut -c1-170 | tail -30"
done
