#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# build_user.sh [component ...] -- the 64-bit user side of the bench image with the pdk's own tools: the exported headers
# once, then the named components of core's registry (default: euser and the file server's set). Runs like build_kernel.sh.
set -u
export PHOREPOC_PDK=/hv/pdk PHOREPOC_CORE=/hv/core PHOREPOC_SYMBIAN=/base PHOREPOC_BUILD=/o/build
export PHOREPOC_KERNEL_LP64=/hv/kernel-lp64 PYTHONDONTWRITEBYTECODE=1
(cd / && git config --global --add safe.directory '*')
mkdir -p "$PHOREPOC_BUILD" /o/log; cd /hv/pdk || exit 1
if [ ! -d "$PHOREPOC_BUILD/epoc32/include" ]; then
	python3 tools/epoc32_export.py oss.FCL.sf.os.kernelhwsrv > /o/log/export.log 2>&1 || { tail -5 /o/log/export.log; exit 1; }
	python3 tools/casefix.py oss.FCL.sf.os.kernelhwsrv > /o/log/casefix.log 2>&1 || { tail -5 /o/log/casefix.log; exit 1; }
fi
rc=0
for c in "${@:-}"; do
	[ -n "$c" ] || continue
	python3 tools/emitter/build_mmp_x32.py --arch arm64 "$c" > "/o/log/$c.log" 2>&1 \
		&& echo "ok $c" || { echo "FAILED $c"; grep -E "error|Error|FAIL|missing|undefined" "/o/log/$c.log" | head -12 | cut -c1-260; tail -3 "/o/log/$c.log" | cut -c1-260; rc=1; }
done
ls -la "$PHOREPOC_BUILD/arm64img" 2>/dev/null | awk '{print $5, $9}' | tail -12
exit $rc
