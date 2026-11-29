#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# ekern_census_lp64.sh -- rung L5, first work item: the compile census of the arch-NEUTRAL EKA2 kernel (ekern +
# the flexible memory model) for AArch64 LP64, with the REAL LP64 type model (the e32def.h overlay + lp64_fixes.py)
# and NO -fpermissive: under C++ a pointer cast to a narrower integer is an ERROR, so the error list IS the LP64
# kernel audit list. Same TU list as tools/phorepoc-x86/port/ekern_census_x32.sh (ekern.mmp + memmodel.mmp), minus
# the arch dirs (kernel/x86, kernel/arm ...: the arm64 siblings are later L5 work). Compile-only, never stops,
# bounded output.
# Provenance: basis: our ekern_census_x32.sh. derived: adapted (our own). not-read: n/a.
# Usage (toolchain-arm64): ekern_census_lp64.sh <base holding kernel/eka + halservices> <out>
set -u
HERE=$(cd "$(dirname "$0")" && pwd); BASE=$1; OUT=$2; ARCHD=$HERE/..
OS=$(cd "$HERE/../../.." && pwd)	# the merged os/ tree (core + the adaptations, pdk tools/emitter/paths.py)
EKA=$OUT/eka; rm -rf "$EKA" "$OUT/ovl" "$OUT/logs"; mkdir -p "$EKA" "$OUT/ovl" "$OUT/logs"
cp -r "$BASE/kernel/eka/." "$EKA/"
rm -rf "$OUT/generated"; cp -r "$BASE/generated" "$OUT/generated"     # toolchain/generated: genexec.pl output
python3 "$OS/toolchain/lp64/lp64_fixes.py" "$EKA" || { echo "lp64_fixes.py FAILED"; exit 1; }
python3 "$OS/toolchain/lp64/mk_lp64_e32def.py" "$EKA/include/e32def.h" "$OUT/ovl/e32def.h"
# toolchain/kinc (exec_enum.h ... + the <kernel/heap_hybrid.h> forwarder), re-pointed at the copied tree
rm -rf "$OUT/kinc"; cp -r "$BASE/kinc" "$OUT/kinc"; echo "#include \"$EKA/include/heap_hybrid.h\"" > "$OUT/kinc/kernel/heap_hybrid.h"
# MMU geometry + arch inlines: our arm64 siblings (ekern/mm: mmboot.h, mmtypes.h, xmmu.h); ekern/kernel: assp.h
# (set MMGEO to try another geometry).
MMGEO=${MMGEO:-$HERE/mm}
CXX="aarch64-linux-gnu-g++ -mcpu=${MCPU:-cortex-a53} ${MCPU_EXTRA:-} -ffreestanding -fno-pic -fno-stack-protector -nostdinc -std=gnu++03 \
     -fno-exceptions -fno-rtti -fno-lifetime-dse -fno-strict-aliasing -fno-delete-null-pointer-checks \
     -Wall -Wno-unused -Wno-invalid-offsetof -mgeneral-regs-only -O2 -mcmodel=large"
DEFS="-D__CPU_ARM64 -D__GCC32__ -D__EPOC32__ -D__SYMBIAN32__ -D__KERNEL_MODE__ -D__IN_KERNEL__ -D_UNICODE \
      -D__SMP__ -DMONITOR_THREAD_CPU_TIME -D__MEMMODEL_FLEXIBLE__ -DMM_FLEXIBLE ${EKDEBUG:+-D_DEBUG} ${EXTRA_DEFS:-}"
# (round 23) SCREEN=<w>x<h>: the ramfb size (board/am_display.cpp, default 640x480) -- the Avkon boot needs a size
# a layout pack exists for (360x640 = nHD, layoutinst_nhd4), else CAknEnv loads no layout (CdlEng 7)
if [ -n "${SCREEN:-}" ]; then DEFS="$DEFS -DAM_FB_W=${SCREEN%x*} -DAM_FB_H=${SCREEN#*x}"; fi
MMINC="-I $MMGEO -I $EKA/include/memmodel/epoc/flexible -I $EKA/memmodel/epoc/flexible -I $EKA/memmodel/epoc/flexible/mmu \
       -I $EKA/include/memmodel/epoc/mmubase -I $EKA/memmodel/epoc/mmubase"
INCS="-I $OUT/ovl -I $ARCHD/nkern/arm64smp -I $EKA/include/nkernsmp -I $EKA/include -I $EKA/include/kernel -I $HERE/kernel \
      -I $EKA/include/memmodel/epoc $MMINC -I $EKA/memmodel/epoc -I $EKA/klib -I $EKA/common \
      -I $BASE/halservices/hal/inc -I $OUT/kinc -I $OUT/kinc/kernel"
# the shared LP64 kernel pieces (p64rom.inc: the ROM builder board/aboot.cpp includes; public: core os/toolchain/lp64/kernel)
LP64K=${LP64K:-$OS/toolchain/lp64/kernel}
INCS="$INCS -I $LP64K"
PRE="-include $OS/toolchain/x32/port_prelude.h -include $HERE/arm64_cpu.h -include e32def.h"
TUS="$(cd "$EKA" && ls kernel/*.cpp klib/*.cpp)
common/alloc.cpp common/array.cpp common/des8.cpp common/mem.cpp common/heap_hybrid.cpp
common/debugfunction.cpp common/secure.cpp
$(cd "$EKA" && ls memmodel/epoc/*.cpp memmodel/epoc/flexible/*.cpp memmodel/epoc/flexible/mmu/*.cpp \
  memmodel/epoc/mmubase/kblockmap.cpp memmodel/epoc/mmubase/ramalloc.cpp memmodel/epoc/mmubase/defragbase.cpp)"
pass=0; fail=0; : > "$OUT/failed.txt"; : > "$OUT/errors.txt"; : > "$OUT/warnings.txt"
# LINK=1 (+ NKOBJ=<dir of build_smp.sh objects>): keep the objects of the TUs ekern.mmp really lists, ld -r them with
# the LP64 nkernsmp + arm64smp objects and list the UNDEFINED symbols = the arm64 ekern backend surface.
LINK=${LINK:-0}; OBJ=$OUT/obj; [ "$LINK" = 1 ] && { rm -rf "$OBJ"; mkdir -p "$OBJ"; }
for tu in $TUS; do
  case "$tu" in kernel/crash*|kernel/smon*|kernel/kdebug.cpp|kernel/array_eabi.cpp) continue;; esac
  o=/dev/null
  if [ "$LINK" = 1 ]; then
    case "$tu" in kernel/exstart.cpp|*monitor.cpp) ;; *) o="$OBJ/$(echo "$tu" | tr '/' '_').o";; esac
  fi
  log="$OUT/logs/$(echo "$tu" | tr '/' '_').log"
  if $CXX $DEFS $INCS $PRE -c "$EKA/$tu" -o "$o" 2>"$log"; then
    pass=$((pass+1)); grep -h "warning:" "$log" >> "$OUT/warnings.txt"
  else
    fail=$((fail+1)); echo "$tu" >> "$OUT/failed.txt"
    printf "FAIL %-46s %3d errors | %s\n" "$tu" "$(grep -c "error:" "$log")" \
      "$(grep -m1 "error:" "$log" | sed 's/.*error: //' | cut -c1-90)"
    grep "error:" "$log" >> "$OUT/errors.txt"
  fi
done
sort -u "$OUT/errors.txt" > "$OUT/errors.uniq.txt"
echo "=== ekern LP64 census (aarch64, flexible, SMP, no -fpermissive): $pass OK, $fail FAIL ==="
echo "--- distinct error sites: $(wc -l < "$OUT/errors.uniq.txt"); by class ---"
sed -E "s/^[^ ]+ error: //; s/'[^']*'/'X'/g" "$OUT/errors.uniq.txt" | sort | uniq -c | sort -rn | head -20
echo "--- pointer<->integer width ERROR sites by file (top 25) ---"
grep -E "loses precision" "$OUT/errors.uniq.txt" | cut -d: -f1 | sed "s|$EKA/||" | sort | uniq -c | sort -rn | head -25
echo "pointer-truncation sites TOTAL: $(grep -c "loses precision" "$OUT/errors.uniq.txt")"

if [ "$LINK" = 1 ]; then
  NK=${NKOBJ:?NKOBJ = the build_smp.sh output dir}
  # EXSTART=1 (L6): exstart.cpp (the secondary-process launcher, an extension of its own in a real ROM) linked in,
  # its KernelModuleEntry/InitExtension renamed so it can be the ROM's extension entry (ekern/board/aboot.cpp)
  if [ "${EXSTART:-0}" = 1 ]; then
    $CXX $DEFS $INCS $PRE -c "$EKA/kernel/exstart.cpp" -o "$OBJ/kernel_exstart.o" 2>"$OUT/logs/exstart.log" ||       { echo "EXSTART FAIL"; grep -m8 "error:" "$OUT/logs/exstart.log"; }
    aarch64-linux-gnu-objcopy --redefine-sym _Z17KernelModuleEntryi=ExStartModuleEntry       --redefine-sym _Z13InitExtensionv=ExStartInitExtension "$OBJ/kernel_exstart.o"
  fi
  # the arm64 backend (ekern/backend/xa_*.cpp): our siblings of kernel/x86 + memmodel/.../x86
  # MEDIA=1 (plan L7): the REAL local-media stack linked in as built-in extensions, unmodified (the x86 port's
  # X4.17 pattern): ELOCD (locmedia + dmasupport) and the internal RAM drive (medint/iram.cpp), entry symbols renamed
  if [ "${MEDIA:-0}" = 1 ]; then
    MED="-I $EKA/drivers/locmedia -I $EKA/drivers/locmedia/traces -I $EKA/include/drivers -I $HERE/board"
    # MEDIA_NVMEM_E (the phone): the same media driver compiled a second time as E: (am_sdblk.cpp -DA64SDBLK_E)
    NVE=none; [ -z "${MEDIA_NVMEM_E:-}" ] || NVE="$MEDIA_NVMEM_E:-DA64SDBLK_E -DInitExtension=InitExtension_nvmemE -DKernelModuleEntry=KernelModuleEntry_nvmemE -DCreatePhysicalDevice=CreatePhysicalDevice_nvmemE"
    for m in "locmedia/locmedia.cpp:-DInitExtension=InitExtension_locmedia -DKernelModuleEntry=KernelModuleEntry_locmedia -DCreateLogicalDevice=CreateLogicalDevice_locmedia" \
             "locmedia/dmasupport.cpp:" \
             "medint/iram.cpp:-DInitExtension=InitExtension_medint -DKernelModuleEntry=KernelModuleEntry_medint -DCreatePhysicalDevice=CreatePhysicalDevice_medint" \
             "${MEDIA_NVMEM:-@board/am_virtblk.cpp}:-DInitExtension=InitExtension_nvmem -DKernelModuleEntry=KernelModuleEntry_nvmem -DCreatePhysicalDevice=CreatePhysicalDevice_nvmem" \
             "$NVE" \
             "ecomm/d_comm.cpp:-DKernelModuleEntry=KernelModuleEntry_ecomm -DCreateLogicalDevice=CreateLogicalDevice_ecomm" \
             "@board/am_comm.cpp:-DKernelModuleEntry=KernelModuleEntry_uart -DCreatePhysicalDevice=CreatePhysicalDevice_uart"; do
      [ "$m" != none ] || continue
      src=${m%%:*}; ren=${m#*:}; mlog="$OUT/logs/media_$(basename "$src")$(case $ren in *A64SDBLK_E*) echo _e ;; esac).log"
      case "${MEDIA_NOCOMM:-0}:$src" in 1:ecomm/*|1:@board/am_comm.cpp) continue ;; esac	# the phone: no PL011 serial pair
      case $src in @*) path="$HERE/${src#@}" ;; *) path="$EKA/drivers/$src" ;; esac	# @ = ours (the virtio-blk C:, Syborg's NVMemory driver)
      $CXX $DEFS $INCS $MED -I "$HERE/board/media" -I "$BASE/adapt-qemu/syborg/mednvmemory" -I "$BASE/adapt-qemu/syborg/serial" $PRE $ren -c "$path" -o "$OBJ/media_$(basename "$src" .cpp)$(case $ren in *A64SDBLK_E*) echo _e ;; esac).o" 2>"$mlog" || \
        { echo "MEDIA FAIL $src: $(grep -c "error:" "$mlog") errors"; grep -m8 "error:" "$mlog"; }
    done
  fi
  # RENFILES (P64-6): more built-in drivers with their entry symbols renamed: "path:-Dren ...|path:-Dren ..." (absolute
  # paths; the board's display stack: a64fb.cpp = Syborg's framebuffer PDD, display.cpp = the RDisplayChannel LDD)
  if [ -n "${RENFILES:-}" ]; then
    echo "$RENFILES" | tr '|' '\n' | while IFS= read -r m; do
      [ -n "$m" ] || continue
      path=${m%%:*}; ren=${m#*:}; mlog="$OUT/logs/ren_$(basename "$path").log"
      $CXX $DEFS $INCS -I "$EKA/include/drivers" -I "$HERE/board" $PRE $ren -c "$path" -o "$OBJ/ren_$(basename "$path" .cpp).o" 2>"$mlog" || \
        { echo "BACKEND FAIL $(basename "$path"): $(grep -c "error:" "$mlog") errors"; grep -m8 "error:" "$mlog"; }
    done
  fi
  # NGA step 1 (round 40, the x86 port's 33e46cc): the REAL 2010 surface manager driver (surfacemgrcommon, unmodified,
  # entry points renamed), started by board/am_media.cpp (extension + LDD). Its <graphics/...> headers are the graphics
  # package's exported ones (setup copies them to $BASE/surfmgr/graphics). Only with MEDIA=1 (the S60 boots).
  if [ "${MEDIA:-0}" = 1 ] && [ -d "$BASE/surfmgr/src" ]; then
    # a private copy for the F97/F98 rows (lp64_fixes.py, tree root = surfacemgrcommon)
    rm -rf "$OUT/sm"; mkdir -p "$OUT/sm"; cp -r "$BASE/surfmgr" "$OUT/sm/surfmgr"	# one level down: rows with ../ paths (F77 ../generated) must not reach $OUT
    python3 "$OS/toolchain/lp64/lp64_fixes.py" "$OUT/sm/surfmgr" | sed 's/^/surfmgr /' || echo "SURFMGR lp64_fixes FAILED"
    SMI="-I $OUT/sm/surfmgr/inc -I $OUT/sm/surfmgr"
    for m in "surfacemanagerdriver.cpp:-DInitExtension=InitExtension_surfmgr -DKernelModuleEntry=KernelModuleEntry_surfmgr -DCreateLogicalDevice=CreateLogicalDevice_surfmgr" \
             "extension.cpp:"; do
      src=${m%%:*}; ren=${m#*:}; mlog="$OUT/logs/surfmgr_$src.log"
      $CXX $DEFS $INCS $SMI $PRE $ren -c "$OUT/sm/surfmgr/src/$src" -o "$OBJ/surfmgr_${src%.cpp}.o" 2>"$mlog" || \
        { echo "SURFMGR FAIL $src: $(grep -c "error:" "$mlog") errors"; grep -m8 "error:" "$mlog"; }
    done
  fi
  # plan L10 (board/am_input.cpp): Syborg's PC set-1 -> EStdKey table, cut out of syborg_keyboard.h (EPL-1.0) as the
  # 32-bit virt and x86 builds do (tools/kernel/link_ekern.sh)
  mkdir -p "$OUT/kbd"
  awk '/KConvertCode\[\] *=/{on=1;next} on&&/^ *};/{print "}";exit} on{print}' \
    "$BASE/adapt-qemu/syborg/keyboard/syborg_keyboard.h" > "$OUT/kbd/virt_kbdtable.inc" 2>/dev/null || true
  BF="$HERE/board/*.cpp"; [ -z "${BOARDFILES:-}" ] || BF=$BOARDFILES	# BOARDFILES: a board subset (a phone board: aboot + am_power)
  for b in "$HERE"/backend/*.cpp "$LP64K"/p64loader.cpp ${EKBOARD:+$BF}; do
    case $b in */am_virtblk.cpp|*/am_comm.cpp) continue ;; esac	# MEDIA=1 builds them (renamed entries)
    blog="$OUT/logs/backend_$(basename "$b").log"
    $CXX $DEFS $INCS -I "$OUT/kbd" $PRE -c "$b" -o "$OBJ/backend_$(basename "$b" .cpp).o" 2>"$blog" || \
      { echo "BACKEND FAIL $(basename "$b"): $(grep -c "error:" "$blog") errors"; grep -m8 "error:" "$blog"; }
  done
  aarch64-linux-gnu-ld -r -o "$OUT/ekern_all.o" "$OBJ"/*.o $NK/nklib.o $NK/nkern.o $NK/nkerns.o $NK/sched.o     $NK/dfcs.o $NK/nk_timer.o $NK/nk_irq.o $NK/nk_bal.o $NK/arm64s_atomics.o $NK/arm64s_ncutils.o     $NK/arm64s_ncsched.o 2> "$OUT/ld-r.log" || { echo "ld -r FAILED:"; head -20 "$OUT/ld-r.log"; }
  aarch64-linux-gnu-nm -u "$OUT/ekern_all.o" | awk '{print $2}' | aarch64-linux-gnu-c++filt | sort -u > "$OUT/undefined.txt"
  echo "=== ekern + nkernsmp relocatable link: $(wc -l < "$OUT/undefined.txt") UNDEFINED symbols -> $OUT/undefined.txt ==="
  echo "multiple-definition lines: $(grep -c 'multiple definition' "$OUT/ld-r.log")"
fi
