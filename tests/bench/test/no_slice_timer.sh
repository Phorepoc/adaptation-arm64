#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# no_slice_timer.sh -- the control for test.sh's preemption check (Git Bash): the same test with the kernel's timeslice
# timer NOT moved to EL2 for the run (el2.S, CNTHP_CTL). It must end in SELFTEST BAD. Puts el2.S back.
E=$(cd "$(dirname "$0")/../../.." && pwd)/os/kernel/arm64/hyp/el2.S
cp "$E" "$E.keep"; trap 'mv -f "$E.keep" "$E"' EXIT
sed -i 's/^\tmsr\t\tcnthp_ctl_el2, x10$/\tnop/' "$E"
cmp -s "$E" "$E.keep" && { echo "the fault was not applied"; exit 1; }
MODES=on bash "$(dirname "$0")/../test.sh"
