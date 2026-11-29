#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# Rung L6 boot: run_l5.sh's kernel + exstart.cpp (EXSTART=1) + the hello EXE (hello/user6.c -> P64Image, embedded
# with objcopy -I binary; the bootstrap relocates it into the ROM at KRomLinearBase). The kernel launches it as the
# secondary process; it prints from EL0 through the DebugPrint exec. Judged by serial markers, bounded wait.
# Provenance: our own script. Usage (toolchain-arm64): run_l6.sh <baseline dir (kernel/eka, kinc, generated)> <out>
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); BASE=$1; OUT=$2; ARCHD=$HERE/..
mkdir -p "$OUT/nk" "$OUT/hello"
# the hello EXE: freestanding, PIC, general registers only, no frame pointer (the svc stubs are leaf asm)
CC=aarch64-linux-gnu-gcc
CF="-O2 -fpic -ffreestanding -fno-builtin -nostdlib -mgeneral-regs-only -fomit-frame-pointer -fno-stack-protector"  # user6.c: functions static (direct calls, no PLT), data global (reached through the GOT: relocated)
LF="-shared -Wl,-Bsymbolic -Wl,-z,noseparate-code -Wl,-z,max-page-size=4096 -Wl,-z,norelro -Wl,--hash-style=sysv -Wl,-e,_E32Startup"
# HELLO_EXE=<a prebuilt P64Image EXE> (run_l7.sh: hello7 on the real euser) replaces user6.c
if [ -n "${HELLO_EXE:-}" ]; then cp "$HELLO_EXE" "$OUT/hello/hello.exe"; else
$CC $CF ${HELLO_CFLAGS:-} $LF "$ARCHD/hello/user6.c" -o "$OUT/hello/hello.elf"
python3 "${PHOREPOC_PDK:?}/tools/emitter/p64image.py" build "$OUT/hello/hello.elf" "$OUT/hello/hello.exe" --exe --entry _E32Startup --uid3 0xE0640006
fi
(cd "$OUT/hello" && aarch64-linux-gnu-objcopy -I binary -O elf64-littleaarch64 -B aarch64 hello.exe hello.o)
# EUSER_DLL=<euser.dll> (L8): euser in the ROM too; the bootstrap resolves the hello's imports against it
EUO=""
# SECOND_EXE=<a P64Image EXE> (L8): l8srv.exe in the ROM, for the hello to start through RProcess::Create
if [ -n "${SECOND_EXE:-}" ]; then cp "$SECOND_EXE" "$OUT/hello/second.exe"
  (cd "$OUT/hello" && aarch64-linux-gnu-objcopy -I binary -O elf64-littleaarch64 -B aarch64 second.exe second.o); EUO="$EUO $OUT/hello/second.o"; fi
if [ -n "${EUSER_DLL:-}" ]; then cp "$EUSER_DLL" "$OUT/hello/euser.dll"
  (cd "$OUT/hello" && aarch64-linux-gnu-objcopy -I binary -O elf64-littleaarch64 -B aarch64 euser.dll euser.o); EUO="$EUO $OUT/hello/euser.o"; fi
# ROMFILES=<romfiles.bin> (L9, run_l9.sh): the ROM file system the bootstrap builds (BuildRomFiles)
if [ -n "${ROMFILES:-}" ]; then cp "$ROMFILES" "$OUT/hello/romfiles.bin"
  (cd "$OUT/hello" && aarch64-linux-gnu-objcopy -I binary -O elf64-littleaarch64 -B aarch64 romfiles.bin romfiles.o); EUO="$EUO $OUT/hello/romfiles.o"; fi
sh "$ARCHD/nkern/build_smp.sh" "$BASE/kernel" "$OUT/nk" > "$OUT/nk.log" 2>&1 || { tail -20 "$OUT/nk.log"; exit 1; }
EXSTART=1 LINK=1 EKBOARD=1 NKOBJ="$OUT/nk" sh "$HERE/ekern_census_lp64.sh" "$BASE" "$OUT/ek" > "$OUT/census.log" 2>&1 || true
grep -A9 "BACKEND FAIL\|EXSTART FAIL\|census (aarch64" "$OUT/census.log" | head -40
AS="aarch64-linux-gnu-gcc -mcpu=cortex-a53 -mno-outline-atomics -c"
$AS "$ARCHD/nkern/board/vectors.S" -o "$OUT/vectors.o"
$AS "$ARCHD/nkern/board/smp_entry.S" -o "$OUT/smp_entry.o"
$AS "$ARCHD/bootstrap/boot.S" -o "$OUT/boot.o"
aarch64-linux-gnu-ld -T "$ARCHD/nkern/board/link.ld" -z max-page-size=4096 -o "$OUT/ekern.elf" "$OUT/boot.o" \
    "$OUT/smp_entry.o" "$OUT/vectors.o" "$OUT/ek/ekern_all.o" "$OUT/hello/hello.o" $EUO 2> "$OUT/link.log" \
    || { grep -o "undefined reference to .*" "$OUT/link.log" | sort -u | head -40; grep -v undefined "$OUT/link.log" | head -5; exit 1; }
echo "LINK OK: ekern.elf"
aarch64-linux-gnu-objcopy -O binary "$OUT/ekern.elf" "$OUT/Image"
LOG=$OUT/l6.log; : > "$LOG"
MON=none; [ -z "${FB:-}" ] || MON="unix:$OUT/mon.sock,server,nowait"	# FB=1: a monitor socket for the screendump
qemu-system-aarch64 -M virt,gic-version=3,virtualization=on -cpu cortex-a53 -smp 4 -m "${MEM:-6G}" -display none \
    ${FB:+-device ramfb -device virtio-keyboard-device -device virtio-tablet-device -qmp unix:$OUT/qmp.sock,server,nowait} -monitor $MON -chardev "file,id=ser0,path=$LOG${SERIAL_IN:+,input-path=$SERIAL_IN}" -serial chardev:ser0 \
    -kernel "$OUT/Image" -net none ${DISK:+-drive if=none,id=c,file=$DISK,format=raw -device virtio-blk-device,drive=c} &	# DISK=<raw image>: virtio-blk (plan L7 C:); SERIAL_IN=<file> (plan L8): typed into the PL011, drained as the guest reads
QP=$!; i=0
while [ $i -lt "${WAIT:-60}" ]; do
  grep -q "${STOP:-L6 USER PRINT}\|FATAL\|FAULT\|Fault\|CRASH" "$LOG" 2>/dev/null && break
  i=$((i+1)); sleep 1
done
# FB=1 (plan L9): QEMU's ramfb (+ plan L10: the virtio keyboard + tablet, board/am_input.cpp); once STOP matched (or the
# wait ran out): KEYS=<text file> typed and TAPS="x,y ..." tapped through the monitor (monkeys.py), then SHOT=<png> = a screendump
if [ -n "${FB:-}" ] && { [ -n "${KEYS:-}" ] || [ -n "${TAPS:-}" ]; }; then
  sleep "${KEYDELAY:-3}"
  python3 "$HERE/monkeys.py" "$OUT/mon.sock" --qmp "$OUT/qmp.sock" ${KEYS:+--keys "$KEYS"} ${TAPS:+--tap $TAPS}
fi
if [ -n "${FB:-}" ] && [ -n "${SHOT:-}" ]; then
  sleep "${SHOTDELAY:-3}"
  python3 - "$OUT/mon.sock" "$SHOT" <<'PYEOF'
import socket, sys, time
s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1]); s.settimeout(5)
time.sleep(0.5); s.sendall(("screendump %s -f png\n" % sys.argv[2]).encode()); time.sleep(2)
try: print(s.recv(4096).decode(errors="replace")[-200:])
except Exception: pass
PYEOF
fi
sleep 1; kill $QP 2>/dev/null || true; wait $QP 2>/dev/null || true
grep -a -v "tick [0-9]" "$LOG" | head -c 9000; echo
grep -q "${PASS:-L6 USER PRINT PASS}" "$LOG"
