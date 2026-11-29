#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# Rung L8 boot (run_l6.sh's kernel + ROM), judged by serial markers: euser.dll in the ROM (ordinals frozen to the
# 2010 eabi/euseru.def), hello8.exe as the secondary process (a minimal "!Loader" server + the IPC client) and
# l8srv.exe, which hello8 starts with RProcess::Create. Pass = the client printed the server's reply
# ("L8 IPC PASS", its descriptors above 4 GB), both processes died with exit type 0 (Kill) reason 0, and the kernel
# runs on (the L5 marker).
# Provenance: our own script. Usage (toolchain-arm64): run_l8.sh <baseline dir> <out>
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); BASE=$1; OUT=$2
mkdir -p "$OUT"
# the census tree the euser build needs (a plain L6 boot builds it)
STOP=XXNEVER WAIT=5 sh "$HERE/run_l6.sh" "$BASE" "$OUT/b0" > "$OUT/b0.out" 2>&1 || true
EXTRA_EXES="hello8 l8srv" sh "$HERE/../euser/build_euser_lp64.sh" "$OUT/b0/ek" "$OUT/eu" > "$OUT/eu.out" 2>&1 \
  || { grep -a "error\|FAIL" "$OUT/eu.out" | head -20; exit 1; }
grep -a "def frozen" "$OUT/eu.out"
EUSER_DLL=$OUT/eu/euser.dll HELLO_EXE=$OUT/eu/hello8.exe SECOND_EXE=$OUT/eu/l8srv.exe STOP=XXNEVER WAIT=${WAIT:-30} \
  sh "$HERE/run_l6.sh" "$BASE" "$OUT/b1" > "$OUT/b1.out" 2>&1 || true
L=$OUT/b1/l6.log
grep -a "L8 \|\[death\] process" "$L" | head -8 | cut -c1-240
grep -aq "L8 IPC PASS: reply \"pong: " "$L" \
  && grep -aq "\[death\] process l8srv.exe dead: exit type 0 reason 0 Kill" "$L" \
  && grep -aq "\[death\] process efile.exe dead: exit type 0 reason 0 Kill" "$L" \
  && grep -aq "L5 NULL THREAD + TICK PASS" "$L" \
  && echo "L8 IPC TWO-PROCESS PASS" || { echo "L8 FAIL (see $L)"; exit 1; }
