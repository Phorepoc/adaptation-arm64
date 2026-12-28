#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# lx.sh <name> <seconds> -- from Git Bash: phevmm rebuilt, a bench image with the guest settings of CFG (newline separated
# key=value), booted with the dialogue in STEPS (newline separated regex=>text). BUILD=0 = boot the image as it is; DISK, GUEST,
# NO_INITRD, KEEP_KERNEL as build_linux.sh. The log is /o/<name>/log in the volume; the lines matching SHOW are printed.
cd "$(dirname "$0")" || exit 1
N=$1; T=$2
mapfile -t C <<<"${CFG:-}"; mapfile -t S <<<"${STEPS:-}"
if [ "${BUILD:-1}" = 1 ]; then
	bash hv.sh "$N-u" 150 bash build_user.sh phevmm 2>&1 | grep -E "FAILED|rror" | head -20
	bash hv.sh "$N-k" 170 env DISK="${DISK:-}" GUEST="${GUEST:-}" NO_INITRD="${NO_INITRD:-}" bash build_linux.sh "/o/$N" "${C[@]}" 2>&1 | grep -E "FAIL|rror|kernel ok" | head
fi
MEM=${MEM:-2G} bash hv.sh "$N-r" $((T + 20)) python3 run_linux.py "/o/$N/k/Image" "/o/$N/log" "$T" "${S[@]}" 2>&1 | tail -20
bash hv.sh "$N-c" 20 sh -c "grep -aE '${SHOW:-\[vm\]}' /o/$N/log | cut -c1-${WIDTH:-200} | tail -${LINES_MAX:-60}"
