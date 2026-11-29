#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# run_l9.sh -- rung L9: the REAL f32 on the AArch64 LP64 ekern. euser, hal, efsrv, efile (built LP64 from the 2010
# source: build_euser_lp64.sh, ../f32/build_f32_lp64.sh) plus the L9 test (l9dll.dll, l9test.exe as estart.exe)
# go into the ROM file system (../rom/romfiles.py -> board/aboot.cpp BuildRomFiles); efile.exe is the secondary.
# Marker: "L9 REAL F32 PASS". Bounded output.
# Provenance: basis: our run_l8.sh. derived: adapted (our own). not-read: n/a.
# Usage: run_l9.sh <base (kernel/eka ... copies)> <out> <euser out> <f32 out>
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); BASE=$1; OUT=$2; EU=$3; F=$4; ARCHD=$HERE/..
mkdir -p "$OUT"
printf 'Phorepoc ROM file, read through the real f32 (srom) above 4 GB.\n' > "$OUT/l9.txt"
python3 "${PHOREPOC_PDK:?}/tools/emitter/romfiles.py" "$OUT/romfiles.bin" "sys\bin\euser.dll=$EU/euser.dll" "sys\bin\hal.dll=$F/hal.dll" \
    "sys\bin\efsrv.dll=$F/efsrv.dll" "sys\bin\l9dll.dll=$F/l9dll.dll" "sys\bin\efile.exe=$F/efile.exe,secondary" \
    "sys\bin\estart.exe=$F/l9test.exe" "test\l9.txt=$OUT/l9.txt"
ROMFILES="$OUT/romfiles.bin" STOP="${STOP:-L9 REAL F32}" WAIT=${WAIT:-40} sh "$HERE/run_l6.sh" "$BASE" "$OUT"
