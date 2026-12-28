#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# ui_boot_bench.sh [base|new] [seconds] -- runs ui_boot.sh in the container with the phone build's volume (cloc, read only) at /w
W=${1:-new}; T=${2:-240}
HV=${HV:-$(cd "$(dirname "$0")/../../../.." && { pwd -W 2>/dev/null || pwd; })}; BASE=${BASE:-$HV/core/symbian}
MSYS_NO_PATHCONV=1 exec docker run --rm --name "hv-ui-$W" --cpus "${CPUS:-4}" --memory 8g -v "$HV:/hv" -v "$BASE:/base:ro" -v hv:/o -v "${PHONE_V:-cloc}:/w:ro" ${EXTRA_V:+-v "$EXTRA_V"} \
	-e DISPLAY_INC -e KEEP -e STOP -e UIDEFS -e MEM -w /hv/adaptation-arm64/tests/bench ghcr.io/phorepoc/arm:latest timeout -k 5 $((T + 900)) bash test/ui_boot.sh "$W" "$T"
