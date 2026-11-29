#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# Rung L7 boots (run_l6.sh's kernel + ROM, three hellos), judged by serial markers:
#   1. user6.c (freestanding): EF_P handle preprocessing (ThreadOpenById + ThreadId through the handle), then exit 0
#      -> "L7 HANDLE PASS" and the kernel's [death] log of the thread and the process;
#   2. user6.c HELLO_MODE=1: a pointer truncated below 4 GB (D4: unmapped) -> data abort -> Exc::Dispatch ->
#      the thread is panicked KERN-EXEC 3, the process dies with it, the kernel carries on (the L5 marker follows);
#   3. hello7.cpp on the REAL euser (L8: euser.dll in the ROM, hello imports from it; RunThread, User::Heap, RDebug::Printf, User::Exit)
#      -> "L7 EUSER PASS: heap 0x1..." (above 4 GB) and the process's death with exit type 0 (Kill), reason 0.
# Provenance: our own script. Usage (toolchain-arm64): run_l7.sh <baseline dir> <out>
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); BASE=$1; OUT=$2
mkdir -p "$OUT"; ok=0
STOP=XXNEVER WAIT=${WAIT:-30} sh "$HERE/run_l6.sh" "$BASE" "$OUT/b1" > "$OUT/b1.out" 2>&1 || true
grep -aq "L7 HANDLE PASS" "$OUT/b1/l6.log" && grep -aq "\[death\] process .* dead: exit type 0 reason 0 Kill" "$OUT/b1/l6.log" \
  && { echo "L7 PASS 1/3: EF_P handle + thread/process exit"; ok=$((ok+1)); } || echo "L7 FAIL 1/3 (see $OUT/b1/l6.log)"
HELLO_CFLAGS=-DHELLO_MODE=1 STOP=XXNEVER WAIT=${WAIT:-30} sh "$HERE/run_l6.sh" "$BASE" "$OUT/b2" > "$OUT/b2.out" 2>&1 || true
grep -aq "\[death\] thread .* exit type 2 reason 3 KERN-EXEC" "$OUT/b2/l6.log" \
  && grep -aq "L5 NULL THREAD + TICK PASS" "$OUT/b2/l6.log" \
  && { echo "L7 PASS 2/3: user fault -> KERN-EXEC 3, kernel runs on"; ok=$((ok+1)); } || echo "L7 FAIL 2/3 (see $OUT/b2/l6.log)"
sh "$HERE/../euser/build_euser_lp64.sh" "$OUT/b1/ek" "$OUT/eu" > "$OUT/eu.out" 2>&1 || { tail -20 "$OUT/eu.out"; exit 1; }
EUSER_DLL=$OUT/eu/euser.dll HELLO_EXE=$OUT/eu/hello7.exe STOP=XXNEVER WAIT=${WAIT:-30} sh "$HERE/run_l6.sh" "$BASE" "$OUT/b3" > "$OUT/b3.out" 2>&1 || true
grep -a "L7 EUSER\|\[death\]" "$OUT/b3/l6.log" | head -5
grep -aq "L7 EUSER PASS: heap 0x[1-7][0-9a-f]\{8\} " "$OUT/b3/l6.log" && grep -aq "\[death\] process .* dead: exit type 0 reason 0 Kill" "$OUT/b3/l6.log" \
  && { echo "L7 PASS 3/3: hello on the real euser, heap above 4 GB, exit 0, process death logged"; ok=$((ok+1)); } \
  || echo "L7 FAIL 3/3 (see $OUT/b3/l6.log)"
[ $ok -eq 3 ] && echo "L7 EUSER HELLO PASS" || { echo "L7: $ok of 3"; exit 1; }
