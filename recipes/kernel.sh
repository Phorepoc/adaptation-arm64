#!/usr/bin/env bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# recipes/kernel.sh -- build the AArch64 LP64 kernel: the architecture kernel object, and with a board layer the
# bootable image that carries the 64-bit ROM file list (the pdk's tools/p64rom.py output). Runs on Linux inside the
# arm64 toolchain container.
#
#   1. the kernel view: the pinned kernel source (kernel/eka), core's LP64 type model (os/toolchain/shims/lp64_eka),
#      the shared kernel overlays (kernel-lp64 os/kernel/eka) -> $KOUT/eka; the exec tables (genexec.pl)
#   2. ekern + the flexible memory model + nkernSMP + the arm64 SMP back end + the EKA2 back end + the generic board
#      core (os/kernel/arm64/board) -> $KOUT/arm64-kernel.o, one relocatable object. Always built; no board needed.
#   3. with PHOREPOC_ARM64_BOARD=<dir>: the board layer's board.env (sourced) names what only the board knows:
#        BOARD_HEADER   the aboot board header (console, interrupt controller and RAM bases, the board's maps,
#                       the tick, the safe reset); the generic core includes it (PHE_ABOOT_BOARD)
#        BOARD_DEFS     its compiler flags (-D..., -I... for its headers)
#        BOARD_SRCS     its kernel sources (drivers, SoC hooks), compiled like the core; its C sources (.c) with
#                       BOARD_CFLAGS only (freestanding C: no kernel defines)
#        BOARD_RENFILES "path:flags|path:flags": drivers built with renamed entry points (its media, display)
#        BOOT_S SMP_S LINK_LD  its bootstrap, AP entry and link script (default: os/kernel/arm64/bootstrap, whose
#                       hook points -- bootstrap/boot_hooks.inc -- take a SoC soc_boot.inc / a board_boot.inc instead
#                       of a fork)
#        LOAD_PA        where its loader places the image (default 0x40080000; a board LINK_LD gets it as the
#                       symbol PHE_LOAD_PA)
#        BOOTCFG_OFF    an image offset its loader script writes 8 bytes to before the jump (default 0 = none); the
#                       link keeps it a hole (link.ld .bootcfg, symbol __bootcfg) and the board code sees
#                       PHE_BOOTCFG_OFF
#        MCPU           its CPU (default cortex-a53)
#        BOARD_OBJS     prebuilt objects (C code it builds itself)
#   4. PHOREPOC_KERNEL_ADDONS: "path[:flags]|...", architecture-level kernel sources from other repositories (hooks:
#      backend/xa_exec.cpp)
#      -> $KOUT/ekern.elf and $KOUT/Image (objcopy -O binary)
#
# Paths: PHOREPOC_PDK, PHOREPOC_CORE, PHOREPOC_SYMBIAN, PHOREPOC_BUILD as the 32-bit recipe; PHOREPOC_KERNEL_LP64 = the
# kernel-lp64 checkout (default: beside the pdk). ROMFILES (default $PHOREPOC_BUILD/rom/romfiles64.bin) is linked in
# when it exists. MCPU (default cortex-a53: ARMv8.0, no LSE atomics).
# TIER=kernel|files|network: a headless kernel with the serial monitor (core os/src/phemon), for the ROM of that tier;
# kernel = without the local media stack. The board's board.env sees TIER and leaves its display, input and sound out.
# KHEAP_MIN / KHEAP_MAX (bytes) = the kernel heap at boot and its reserved size; BOOT_RESERVE (bytes) = RAM the bootstrap
# insists on beyond the ROM (default 128 MB); ROM_SLACK (bytes) = the ROM bank beyond 1.25 times its files (default 32 MB);
# CRASH_RESTART=N (with TIER): N seconds after the report of a kernel crash the board restarts; 0 or unset = it stops there.
# RAM_HOLE=1 (a test): 2 MB in the middle of the RAM are left out, so the kernel has two banks and moves pages between them.
# TICKLESS=0 (with TIER): no idle tick suppression (board/am_idle.cpp), CPU 0 wakes every millisecond.
# BUILD_ID = the text the monitor's "ver" shows. Unset = the full kernel.
set -eu
PDK="${PHOREPOC_PDK:?run it with phe image recipe kernel -b <board>}"
HERE="$(cd "$(dirname "$0")/.." && pwd)"
export PHOREPOC_CORE="${PHOREPOC_CORE:-$PDK/../core}"
export PHOREPOC_SYMBIAN="${PHOREPOC_SYMBIAN:-$PHOREPOC_CORE/symbian}"
export PHOREPOC_BUILD="${PHOREPOC_BUILD:-$PHOREPOC_CORE/build}"
KLP="${PHOREPOC_KERNEL_LP64:-$PDK/../kernel-lp64}"
SYM10="$PHOREPOC_SYMBIAN/symbian-2010"
KHS="${KHS:-$SYM10/oss.FCL.sf.os.kernelhwsrv}"
LPE="$PHOREPOC_CORE/os/toolchain/shims/lp64_eka"
KOUT="${KOUT:-$PHOREPOC_BUILD/arm64}"
ROMF="${ROMFILES:-$PHOREPOC_BUILD/rom/romfiles64.bin}"
for d in "$KHS/kernel/eka" "$LPE/include" "$KLP/os/kernel/eka" "$KLP/os/kernel/lp64"; do
  [ -d "$d" ] || { echo "kernel.sh: missing $d" >&2; exit 1; }
done
A="$HERE/os/kernel/arm64"; LPK="$KLP/os/kernel/lp64"
TC="${TC:-aarch64-linux-gnu-}"
mkdir -p "$KOUT"; t0=$(date +%s)

echo "[view] kernel source + LP64 type model + kernel-lp64"
EKA="$KOUT/eka"; rm -rf "$EKA"; mkdir -p "$EKA"
cp -r "$KHS/kernel/eka/." "$EKA/"
for d in include common; do cp -r "$LPE/$d/." "$EKA/$d/"; done
cp -r "$KLP/os/kernel/eka/." "$EKA/"

echo "[kinc] kernel include shims + exec tables"
KINC="$KOUT/kinc"; rm -rf "$KINC"; mkdir -p "$KINC/kernel"
echo "#include \"$EKA/include/heap_hybrid.h\"" > "$KINC/kernel/heap_hybrid.h"
echo "#include \"$KHS/halservices/hal/inc/hal_int.h\"" > "$KINC/kernel/hal_int.h"
SHIM="$(mktemp -d)"; trap 'rm -rf "$SHIM"' EXIT
printf '#!/bin/sh\nargs=""\nfor a in "$@"; do case "$a" in -I-|-lang-c++) ;; *) args="$args $a";; esac; done\nexec %sg++ -E -x c++ $args\n' "$TC" > "$SHIM/cpp"
chmod +x "$SHIM/cpp"
( cd "$EKA/kernel" && PATH="$SHIM:$PATH" perl genexec.pl -i execs.txt \
    -e "$KINC/kernel/exec_enum.h" -u "$KINC/kernel/exec_user.h" -k "$KINC/kernel/exec_kernel.h" )
python3 "$HERE/os/tools/kernel/sop64_execs.py" "$EKA/kernel/execs.txt" "$KINC/kernel/exec_enum.h" "$KINC/kernel/sop64_execs.h"	# SoP64 S5: 32-bit slow-exec pointer args

TIER="${TIER:-}"; TL=0
case "$TIER" in "") ;; kernel) TL=1 ;; files) TL=2 ;; network) TL=3 ;; *) echo "kernel.sh: TIER=$TIER (kernel, files or network)" >&2; exit 1 ;; esac
BOARD="${PHOREPOC_ARM64_BOARD:-}"
BOARD_HEADER=""; BOARD_DEFS=""; BOARD_CFLAGS=""; BOARD_SRCS=""; BOARD_RENFILES=""; BOARD_OBJS=""; LOAD_PA=""; BOOTCFG_OFF=""
BOOT_S="$A/bootstrap/boot.S"; SMP_S="$A/bootstrap/smp_entry.S"; LINK_LD="$A/bootstrap/link.ld"
if [ -n "$BOARD" ]; then
  [ -f "$BOARD/board.env" ] || { echo "kernel.sh: no board.env in $BOARD" >&2; exit 1; }
  . "$BOARD/board.env"
  [ -f "$BOARD_HEADER" ] || { echo "kernel.sh: the board header $BOARD_HEADER does not exist" >&2; exit 1; }
fi
CXX="${TC}g++ -mcpu=${MCPU:-cortex-a53} -mno-outline-atomics -ffreestanding -fno-pic -fno-stack-protector -nostdinc -std=gnu++03 \
     -fno-exceptions -fno-rtti -fno-lifetime-dse -fno-strict-aliasing -fno-delete-null-pointer-checks \
     -w -mgeneral-regs-only -O2 -mcmodel=small"
DEFS="-D__CPU_ARM64 -D__GCC32__ -D__EPOC32__ -D__SYMBIAN32__ -D__KERNEL_MODE__ -D__IN_KERNEL__ -D_UNICODE \
      -D__SMP__ -DMONITOR_THREAD_CPU_TIME -D__MEMMODEL_FLEXIBLE__ -DMM_FLEXIBLE -D__DEMAND_PAGING__"
[ -z "$BOARD_HEADER" ] || DEFS="$DEFS -DPHE_ABOOT_BOARD=$(basename "$BOARD_HEADER") -I$(dirname "$BOARD_HEADER") $BOARD_DEFS"
case "${BOOTCFG_OFF:-0}" in 0|0x0) ;; *) DEFS="$DEFS -DPHE_BOOTCFG_OFF=$BOOTCFG_OFF" ;; esac	# the board code reads the word at __bootcfg
[ -z "$TIER" ] || DEFS="$DEFS -DARM64_HEADLESS=$TL -I$PHOREPOC_CORE/os/src/phemon"
[ -z "${CRASH_RESTART:-}" ] || DEFS="$DEFS -DARM64_CRASH_RESTART=$CRASH_RESTART"
[ -z "${KHEAP_MIN:-}" ] || DEFS="$DEFS -DARM64_KHEAP_MIN=$KHEAP_MIN"
[ -z "${KHEAP_MAX:-}" ] || DEFS="$DEFS -DARM64_KHEAP_MAX=$KHEAP_MAX"
[ -z "${RAM_HOLE:-}" ] || DEFS="$DEFS -DARM64_RAM_HOLE"
[ -z "${BOOT_RESERVE:-}" ] || DEFS="$DEFS -DARM64_BOOT_RESERVE=$BOOT_RESERVE"
[ -z "${ROM_SLACK:-}" ] || DEFS="$DEFS -DARM64_ROM_SLACK=$ROM_SLACK"
MM="-I $A/mm -I $EKA/include/memmodel/epoc/flexible -I $EKA/memmodel/epoc/flexible -I $EKA/memmodel/epoc/flexible/mmu \
    -I $EKA/include/memmodel/epoc/mmubase -I $EKA/memmodel/epoc/mmubase"
INCS="-I $A/nkern/arm64smp -I $EKA/include/nkernsmp -I $EKA/include -I $EKA/include/kernel -I $A/kernel \
      -I $EKA/include/memmodel/epoc $MM -I $EKA/memmodel/epoc -I $EKA/klib -I $EKA/common \
      -I $KHS/halservices/hal/inc -I $KINC -I $KINC/kernel -I $LPK -I $A/board"
PRE="-include $A/port_prelude.h -include $A/arm64_cpu.h -include e32def.h"
OBJ="$KOUT/obj"; rm -rf "$OBJ"; mkdir -p "$OBJ/k" "$OBJ/b"
fails=0
cc() {	# cc <obj dir> <extra flags> <source>
  local o="$1/$(echo "${3#$EKA/}" | tr '/' '_' | sed 's/\.[^.]*$//').o"
  $CXX $DEFS $INCS $PRE $2 -c "$3" -o "$o" 2>"$o.log" || { echo "FAIL ${3#$EKA/}: $(grep -m1 'error:' "$o.log" | cut -c1-200)"; fails=$((fails+1)); }
}

echo "[ekern] kernel, klib, memory model, nkernSMP, arm64 back end, board core"
TUS="$(cd "$EKA" && ls kernel/*.cpp klib/*.cpp)
common/alloc.cpp common/array.cpp common/des8.cpp common/mem.cpp common/heap_hybrid.cpp common/debugfunction.cpp common/secure.cpp
$(cd "$EKA" && ls memmodel/epoc/*.cpp memmodel/epoc/flexible/*.cpp memmodel/epoc/flexible/mmu/*.cpp \
  memmodel/epoc/mmubase/kblockmap.cpp memmodel/epoc/mmubase/ramalloc.cpp memmodel/epoc/mmubase/defragbase.cpp)"
for tu in $TUS; do
  case "$tu" in kernel/crash*|kernel/smon*|kernel/kdebug.cpp|kernel/array_eabi.cpp|kernel/exstart.cpp|*monitor.cpp) continue;; esac
  cc "$OBJ/k" "" "$EKA/$tu"
done
cc "$OBJ/k" "" "$EKA/kernel/exstart.cpp"
${TC}objcopy --redefine-sym _Z17KernelModuleEntryi=ExStartModuleEntry --redefine-sym _Z13InitExtensionv=ExStartInitExtension \
  "$OBJ/k/kernel_exstart.o"
for spec in nklib.cpp:nkern nkern.cpp:nkernsmp nkerns.cpp:nkernsmp sched.cpp:nkernsmp dfcs.cpp:nkernsmp \
            nk_timer.cpp:nkernsmp nk_irq.cpp:nkernsmp; do
  cc "$OBJ/k" "" "$EKA/${spec##*:}/${spec%%:*}"
done
# the load balancer: core's fixed copy, as the 32-bit boards compile it (ReBalance's heavy-thread share clamped to 0..n;
# the stock file runs its queue empty into __crash() once a CPU is overloaded)
cp "$PHOREPOC_CORE/os/toolchain/shims/nkernsmp_board/nk_bal.cpp" "$EKA/nkernsmp/nk_bal.cpp"
cc "$OBJ/k" "" "$EKA/nkernsmp/nk_bal.cpp"
for b in "$A"/nkern/arm64smp/*.cpp "$A"/backend/*.cpp "$LPK/p64loader.cpp"; do cc "$OBJ/k" "" "$b"; done
# architecture-level kernel addons (PHOREPOC_KERNEL_ADDONS = "path[:flags]|path[:flags]", set by the image recipe from
# the board's REPOS -- e.g. the 32-bit app support's kernel half); compiled like the core (its flags last: e.g. a newer
# -std for code that includes no kernel header), linked into the kernel object. The kernel reaches them only through
# weak hooks (backend/xa_exec.cpp), so a kernel without them is complete.
if [ -n "${PHOREPOC_KERNEL_ADDONS:-}" ]; then
  while IFS= read -r m; do
    [ -n "$m" ] || continue; p=${m%%:*}; f=""; case "$m" in *:*) f=${m#*:};; esac
    cc "$OBJ/k" "-I $(dirname "$p") $f" "$p"
  done <<ADDONS
$(echo "$PHOREPOC_KERNEL_ADDONS" | tr '|' '\n')
ADDONS
fi
# the local-media stack, unmodified, entry points renamed (started by board/am_media.cpp)
# __DEMAND_PAGING__ (DEFS) is for the kernel itself: with it the media drivers would be built for paging from a disk, which no image does (and locmedia.cpp cuts an address)
MED="-I $EKA/drivers/locmedia -I $EKA/drivers/locmedia/traces -I $EKA/include/drivers -U__DEMAND_PAGING__"
if [ "$TL" != 1 ]; then
cc "$OBJ/k" "$MED -DInitExtension=InitExtension_locmedia -DKernelModuleEntry=KernelModuleEntry_locmedia -DCreateLogicalDevice=CreateLogicalDevice_locmedia" "$EKA/drivers/locmedia/locmedia.cpp"
cc "$OBJ/k" "$MED" "$EKA/drivers/locmedia/dmasupport.cpp"
cc "$OBJ/k" "$MED -DInitExtension=InitExtension_medint -DKernelModuleEntry=KernelModuleEntry_medint -DCreatePhysicalDevice=CreatePhysicalDevice_medint" "$EKA/drivers/medint/iram.cpp"
cc "$OBJ/k" "$MED" "$A/board/am_media.cpp"
fi
# the kernel's messages for dmesg
[ "$TL" -gt 0 ] || cc "$OBJ/k" "" "$PHOREPOC_CORE/os/src/pheklog/pheklog.cpp"
if [ "$TL" -gt 0 ]; then
  cc "$OBJ/k" "-fno-access-control -DPHMON_BUILD=\"${BUILD_ID:-unnamed}\"" "$PHOREPOC_CORE/os/src/phemon/kernel/phmon_kernel.cpp"
  cc "$OBJ/k" "" "$A/board/am_headless.cpp"
  [ "${TICKLESS:-1}" = 0 ] || cc "$OBJ/k" "" "$A/board/am_idle.cpp"
fi
cc "$OBJ/k" "" "$A/board/am_power.cpp"
[ "$fails" = 0 ] || { echo "kernel.sh: $fails kernel files failed (logs in $OBJ/k)"; exit 1; }
# what ekern.exe exports to the drivers that are files (.ldd, .pdd): the frozen ordinals of the 2010 kernel, then this
# architecture's additions (append-only, the reasons in the file) -> ekern.lp64.def for the drivers' build
# (recipes/driver.sh) and the export directory the loader reads (board/aboot.cpp, the primary image's header)
grep -v '^#\|^[[:space:]]*$' "$A/ekern_additions.txt" > "$KOUT/ekern.add"
EXPDEFINED="$KOUT/ekern.defined"
${TC}nm --defined-only -g "$OBJ"/k/*.o | awk 'NF == 3 {print $3}' | sort -u > "$KOUT/ekern.syms"
{ sed 's/^[[:space:]]*\([^[:space:]]*\).*/\1/' "$EKA/eabi/ekernsmp.def"; } | tr -d '\r' | sort -u | comm -12 - "$KOUT/ekern.syms" > "$EXPDEFINED"
cat "$KOUT/ekern.add" >> "$EXPDEFINED"
python3 "$PDK/tools/emitter/lp64_def.py" "$EKA/eabi/ekernsmp.def" "$EXPDEFINED" "$KOUT/ekern.lp64.def" "$KOUT/ekern.add"
{ printf '\t.section .rodata\n\t.balign 8\n\t.global EkernExportDir, EkernExportDirCount\nEkernExportDir:\n'
  sed 's/^-$/0/; s/^/\t.quad /' "$KOUT/ekern.lp64.def"
  printf 'EkernExportDirCount:\n\t.quad (. - EkernExportDir) / 8\n'; } > "$KOUT/ekern_exports.S"
${TC}gcc -c "$KOUT/ekern_exports.S" -o "$OBJ/k/ekern_exports.o"
{ declare -p CXX DEFS INCS PRE MED; echo "MCPU=${MCPU:-cortex-a53}"; } > "$KOUT/driver.env"
[ "${EXPORTS_ONLY:-0}" = 0 ] || { echo "the kernel's export list ok: $(wc -l < "$KOUT/ekern.lp64.def") ordinals ($(( $(date +%s) - t0 )) s)"; exit 0; }	# recipes/hv.sh
${TC}ld -r -o "$KOUT/arm64-kernel.o" "$OBJ"/k/*.o
${TC}nm -u "$KOUT/arm64-kernel.o" | awk '{print $2}' | ${TC}c++filt | sort -u > "$KOUT/arm64-kernel.undefined"
echo "arch kernel object ok: $(stat -c %s "$KOUT/arm64-kernel.o") bytes, $(wc -l < "$KOUT/arm64-kernel.undefined") symbols for the board ($(( $(date +%s) - t0 )) s)"
[ -n "$BOARD" ] || { echo "no PHOREPOC_ARM64_BOARD: the board-less build stops at the kernel object"; exit 0; }

echo "[board] $BOARD: aboot core + the board's sources"
cc "$OBJ/b" "-I $MED" "$A/board/aboot.cpp"
for s in $BOARD_SRCS; do
  case "$s" in
    *.c) o="$OBJ/b/$(basename "$s" .c).o"; ${TC}gcc -mcpu=${MCPU:-cortex-a53} -mno-outline-atomics -O2 -ffreestanding -fno-builtin \
           -mgeneral-regs-only $BOARD_CFLAGS -c "$s" -o "$o" 2>"$o.log" || { echo "FAIL $s"; fails=$((fails+1)); } ;;
    *) cc "$OBJ/b" "$MED" "$s" ;;
  esac
done
if [ -n "$BOARD_RENFILES" ]; then
  # a driver's own flags come FIRST: its -I directories win over the kernel's (a board's copy of <drivers/display.h>
  # -- 4 composition buffers, a TLinAddr buffer address -- over the 2010 one, as the 32-bit link_ekern.sh orders them)
  # (every file is compiled, the failures counted at the end: one build shows all of them)
  rm -f "$OBJ/b/.renfail"
  echo "$BOARD_RENFILES" | tr '|' '\n' | while IFS= read -r m; do
    [ -n "$m" ] || continue; p=${m%%:*}; r=${m#*:}
    $CXX $DEFS $r $INCS $MED $PRE -c "$p" -o "$OBJ/b/ren_$(basename "$p" .cpp)$(echo "$r" | cksum | cut -c1-6).o" 2>"$OBJ/b/ren_$(basename "$p").log" \
      || { echo "FAIL $p: $(grep -m1 'error:' "$OBJ/b/ren_$(basename "$p").log" | cut -c1-200)"; echo "$p" >> "$OBJ/b/.renfail"; }
  done
  [ -f "$OBJ/b/.renfail" ] && fails=$((fails+$(wc -l < "$OBJ/b/.renfail")))
fi
[ "$fails" = 0 ] || { echo "kernel.sh: $fails board files failed (logs in $OBJ/b)"; exit 1; }
AS="${TC}gcc -mcpu=${MCPU:-cortex-a53} -mno-outline-atomics $BOARD_DEFS -c"
$AS "$A/nkern/vectors.S" -o "$OBJ/b/vectors.o"
$AS "$A/hyp/el2.S" -o "$OBJ/b/el2.o"	# the resident EL2 part, called by the bootstrap when the loader enters at EL2
$AS "$SMP_S" -o "$OBJ/b/smp_entry.o"
$AS "$BOOT_S" -o "$OBJ/b/boot.o"
ROMO=""
if [ -f "$ROMF" ]; then
  cp "$ROMF" "$OBJ/romfiles.bin"
  (cd "$OBJ" && ${TC}objcopy -I binary -O elf64-littleaarch64 -B aarch64 --rename-section .data=.romfiles,contents,alloc,load,readonly,data romfiles.bin romfiles.o); ROMO="$OBJ/romfiles.o"
fi

echo "[link] ekern.elf + Image"
${TC}ld -T "$LINK_LD" --defsym=PHE_LOAD_PA=${LOAD_PA:-0x40080000} --defsym=PHE_BOOTCFG_OFF=${BOOTCFG_OFF:-0} -z max-page-size=4096 -o "$KOUT/ekern.elf" "$OBJ/b/boot.o" "$OBJ/b/smp_entry.o" "$OBJ/b/vectors.o" \
   $(ls "$OBJ"/b/*.o | grep -v '/boot.o$\|/smp_entry.o$\|/vectors.o$') "$KOUT/arm64-kernel.o" $BOARD_OBJS $ROMO 2>"$KOUT/link.log" \
  || { grep -o "undefined reference to .*" "$KOUT/link.log" | sort -u | head -40; grep -v undefined "$KOUT/link.log" | head -5; exit 1; }
if ${TC}objdump -d "$KOUT/ekern.elf" | grep -qE "\s(cas|casa|casal|casl|ldadd|ldaddal|swp|swpal|ldclr|ldset)[a-z]*\s"; then
  echo "kernel.sh: LSE atomics in the image (not ARMv8.0)"; exit 1; fi
${TC}objcopy -O binary "$KOUT/ekern.elf" "$KOUT/Image"
echo "kernel ok: $(stat -c %s "$KOUT/Image") $KOUT/Image ($(( $(date +%s) - t0 )) s)"
