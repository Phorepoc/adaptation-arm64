#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# hv.sh <name> <seconds> <command...> -- run a command of the hypervisor bench in the arm64 toolchain container (Git Bash
# host side): bounded in time, CPUs and memory; the output volume is `hv` (/o). HV = the folder that holds adaptation-arm64, kernel-lp64,
# core and pdk beside each other, BASE = the 2010 sources as in core/symbian (mounted read only).
set -u
N=$1; T=$2; shift 2
HV=${HV:-$(cd "$(dirname "$0")/../../.." && { pwd -W 2>/dev/null || pwd; })}; BASE=${BASE:-$HV/core/symbian}
MSYS_NO_PATHCONV=1 exec docker run --rm --name "hv-$N" --cpus 4 --memory 6g -v "$HV:/hv" -v "$BASE:/base:ro" -v hv:/o \
	-e VIRT -e SMP -e MEM -e QEMU_EXTRA -w /hv/adaptation-arm64/tests/bench ghcr.io/phorepoc/arm:latest timeout -k 5 "$T" "$@"
