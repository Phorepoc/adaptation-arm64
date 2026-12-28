#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# ui_boot.sh [base|new] [seconds] -- the PHONE's complete 64-bit ROM (its file list from the last bench build of the phone image, volume cloc at
# /w: /w/ppa/build/rom/p64work/rom.args) on the emulator's kernel, `base` = public mains, `new` = the hypervisor branches. The drivers of
# ../board give a 360x720 screen (ramfb), a keyboard + tablet and a disk (virtio). Result: /o/ui/<which>/{log,screen.png}.
# Host side: test/ui_boot_bench.sh.
set -eu
W=${1:-new}; T=${2:-240}; HERE=$(cd "$(dirname "$0")/.." && pwd); O=/o/ui/$W; EB=$HERE/board
mkdir -p "$O"
export PYTHONDONTWRITEBYTECODE=1
(cd / && git config --global --add safe.directory '*')
if [ -z "${KEEP:-}" ]; then
	python3 /w/ppa/pdk/tools/p64rom.py /w/ppa/build/rom/p64work/rom.args "$O/rom.bin" --images /w/ppa/build/arm64img --omit /w/ppa/pdk/tools/p64omit/arm64.omit > "$O/rom.log" 2>&1 \
		|| { tail -8 "$O/rom.log" | cut -c1-300; exit 1; }
	ls -la "$O/rom.bin"
	if [ "$W" = base ]; then export HV_ARM64=/hv/base/adaptation-arm64 HV_LP64=/hv/base/kernel-lp64; else export HV_ARM64= HV_LP64=; fi
	SY=/base/symbian-2010/oss.FCL.sf.adapt.Qemu/baseport/syborg
	awk '/KConvertCode\[\] *=/{on=1;next} on&&/^ *};/{print "}";exit} on{print}' "$SY/keyboard/syborg_keyboard.h" > "$O/virt_kbdtable.inc"
	export HV_SRCS= HV_DEFS="-I$O -DAM_FB_W=360 -DAM_FB_H=720 ${UIDEFS:-}"
	EK=/hv/kernel-lp64/os/kernel/eka; [ "$W" != base ] || EK=/hv/base/kernel-lp64/os/kernel/eka
	export HV_RENFILES="$EB/am_virtblk.cpp:-I$EK/drivers/locmedia -I$EK/drivers/locmedia/traces -I$EK/include/drivers -I$EB -I$EB/media -I$SY/mednvmemory -DInitExtension=InitExtension_nvmem -DKernelModuleEntry=KernelModuleEntry_nvmem -DCreatePhysicalDevice=CreatePhysicalDevice_nvmem"
	export HV_NGA=1
	ROMFILES=$O/rom.bin KOUT=$O/k bash "$HERE/build_kernel.sh" > "$O/build.log" 2>&1 || { grep -a "error\|undefined\|multiple" "$O/build.log" "$O/k/link.log" "$O"/k/obj/b/*.log 2>/dev/null | sort -u | head -12 | cut -c1-260; tail -3 "$O/build.log" | cut -c1-300; exit 1; }
fi
rm -f "$O/disk.img"; truncate -s 512M "$O/disk.img"
LOG=$O/log; : > "$LOG"; rm -f "$O/mon.sock"
timeout -k 3 $((T + 30)) qemu-system-aarch64 -M virt,gic-version=2,virtualization=on -cpu cortex-a53 -smp 4 -m "${MEM:-2G}" -display none \
	-device ramfb -device virtio-keyboard-device -device virtio-tablet-device -monitor "unix:$O/mon.sock,server,nowait" \
	-drive "if=none,id=c,file=$O/disk.img,format=raw" -device virtio-blk-device,drive=c \
	-serial "file:$LOG" -kernel "$O/k/Image" -net none < /dev/null &
QP=$!; i=0
while [ $i -lt "$T" ] && kill -0 $QP 2>/dev/null; do
	grep -aqE "${STOP:-menuwarm\] done}|FATAL|SYSTEM FAULT" "$LOG" && break
	sleep 1; i=$((i + 1))
done
sleep 5
python3 "$HERE/test/shot.py" "$O/mon.sock" "$O/screen.png" || true
kill $QP 2>/dev/null || true; wait $QP 2>/dev/null || true
echo "== $W: stopped after ${i}s, $(wc -l < "$LOG") lines"
grep -aE "FATAL|FAULT|SSM NORMAL|menuwarm\]" "$LOG" | head -8 | cut -c1-200
