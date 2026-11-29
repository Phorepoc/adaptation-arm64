#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

# build_euser_lp64.sh -- rungs L7/L8: the REAL euser for AArch64 LP64. The 76 arch-neutral TUs
# euser_census_lp64.sh compiles (euser.mmh's cbase, us_*, ../common, maths, epoc/up_*), the unicode TUs and the arch
# layer (ua_*.cpp), built for user mode (-fno-pic -mcmodel=large: XIP code reaches its data through absolute,
# relocated words), go into euser.dll (a P64Image DLL with an export directory). EXEs (hello7, EXTRA_EXES) link
# against it plus eexe (ua_exe.cpp) and import from it by ordinal (L8; L7 linked libeuser.a statically).
# Uses the tree ekern_census_lp64.sh prepared (<census out>/eka, ovl, kinc). Bounded output.
# Provenance: basis: our euser_census_lp64.sh. derived: adapted (our own). not-read: n/a.
# Usage: build_euser_lp64.sh <census out (e.g. /w/o6/ek)> <out>   -> <out>/euser.dll, hello7.exe (+ EXTRA_EXES)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); CEN=$1; OUT=$2; ARCHD=$HERE/..
OS=$(cd "$HERE/../../.." && pwd)	# the merged os/ tree (core + the adaptations, pdk tools/emitter/paths.py)
EKA=$CEN/eka; mkdir -p "$OUT/obj"; log="$OUT/tu.log"
CXX="aarch64-linux-gnu-g++ -mcpu=${MCPU:-cortex-a53} ${MCPU_EXTRA:-} -ffreestanding -fno-pic -mcmodel=large -fno-stack-protector -nostdinc -std=gnu++03 \
     -fno-exceptions -fno-strict-aliasing -fno-lifetime-dse -fno-delete-null-pointer-checks -fshort-wchar -fno-builtin -fomit-frame-pointer \
     -Wall -Wno-unused -Wno-invalid-offsetof -Wno-return-type -fno-ipa-pure-const -O2 -c"
# (round 15, the H20 debt) RTTI: euser is built -frtti (the typeinfo of CBase, CActive, ... that a -frtti component's
# classes derive from) and carries the AArch64 libsupc++ RTTI runtime (__dynamic_cast, the __cxxabiv1 type_info
# classes) + ua_rtti.cpp (strcmp, sized delete), exported like every other euser global. EUSER_RTTI=0 = the old build
if [ "${EUSER_RTTI:-1}" = 1 ]; then CXX="$CXX -frtti"; else CXX="$CXX -fno-rtti"; fi
# SYMBIAN_DISTINCT_LOCALE_MODEL: variant-wide on S^3, as x32 (X4.72) -- without it TExtendedLocale::LoadLocale(lang, region, collation)
# is the KErrNotSupported stub and ssmlangselcmd fails SSM list 0.0030 command 20 (X64L.27)
DEFS="-D__CPU_ARM64 -D__GCC32__ -D__EPOC32__ -D__SYMBIAN32__ -D_UNICODE -D__EXPORT_MEMCPY__ -D__SMP__ -DSYMBIAN_DISTINCT_LOCALE_MODEL"
INCS="-I $CEN/ovl -I $EKA/euser -I $EKA/euser/unicode -I $EKA/include -I $EKA/common -I $CEN/kinc -I $CEN/kinc/kernel"
PRE="-include $OS/toolchain/x32/port_prelude.h -include $ARCHD/ekern/arm64_cpu.h -include e32def.h"
TUS="$(cd "$EKA/euser" && ls cbase/ub_*.cpp us_*.cpp locmapping.cpp maths/um_*.cpp epoc/up_*.cpp)
../common/array.cpp ../common/des8.cpp ../common/des16.cpp ../common/alloc.cpp ../common/heap_hybrid.cpp
../common/debugfunction.cpp ../common/mem.cpp ../common/secure.cpp unicode/collate.cpp unicode/unicode.cpp unicode/unitable.cpp unicode/Compare.cpp
epoc/x86/uc_realx.cpp"
bad=0; objs=""
for tu in $TUS; do
  o="$OUT/obj/$(echo "$tu" | tr '/.' '__').o"
  if $CXX $DEFS $INCS $PRE "$EKA/euser/$tu" -o "$o" 2>"$log"; then objs="$objs $o"; else
    bad=$((bad+1)); echo "FAIL $tu"; grep "error:" "$log" | head -3; fi
done
# the arch layer: ua_arm64.cpp; TRealX = the x86 port's portable C++ (x64user/xu_realx.cpp, ours); the BTrace/exec
# C++ half = euser/epoc/x86/uc_exec.cpp with its one x86-ism replaced (the caller's PC read off the stack,
# "(&a0)[-1]", becomes __builtin_return_address(0); the data pointer goes in as TUintPtr: F65 widened SExecExtension)
sed 's|(&a0)\[-1\]; // return address on X86|(TUintPtr)__builtin_return_address(0); // LP64 arm64: the caller|; s|ext.iA3 = (TUint32)aData;|ext.iA3 = (TUintPtr)aData;|'     "$EKA/euser/epoc/x86/uc_exec.cpp" > "$OUT/ua_exec.cpp"
grep -q "(&a0)" "$OUT/ua_exec.cpp" && { echo "ua_exec.cpp: x86 PC reads left"; exit 1; }
for a in "$HERE/ua_exec_stubs.cpp" "$HERE/ua_arm64.cpp" "$HERE/ua_atomics.cpp" "$HERE/ua_lp64mark.cpp" "$OS/toolchain/x32/x64user/xu_realx.cpp" "$OUT/ua_exec.cpp"; do
  o="$OUT/obj/$(basename "$a" .cpp).o"
  $CXX $DEFS $INCS -I "$EKA/euser/epoc/x86" $PRE "$a" -o "$o" 2>"$log" || { echo "FAIL $a"; grep "error" "$log" | head -8; exit 1; }
  objs="$objs $o"
done
if [ "${EUSER_RTTI:-1}" = 1 ]; then
  o="$OUT/obj/ua_rtti.o"; $CXX $DEFS $INCS $PRE "$HERE/ua_rtti.cpp" -o "$o" 2>"$log" || { echo "FAIL ua_rtti.cpp"; grep error "$log" | head -5; exit 1; }
  objs="$objs $o"
  SUPC=$(aarch64-linux-gnu-g++ -print-file-name=libsupc++.a); mkdir -p "$OUT/supc"
  (cd "$OUT/supc" && aarch64-linux-gnu-ar x "$SUPC" dyncast.o tinfo.o tinfo2.o class_type_info.o si_class_type_info.o vmi_class_type_info.o array_type_info.o enum_type_info.o function_type_info.o fundamental_type_info.o pbase_type_info.o pmem_type_info.o pointer_type_info.o)	# (round 19) + the rest of the ABI type_info classes: a -frtti libstdcpp throws/catches pointers (__pointer_type_info) and the builtin types' typeinfo
  for x in dyncast tinfo tinfo2 class_type_info si_class_type_info vmi_class_type_info array_type_info enum_type_info function_type_info fundamental_type_info pbase_type_info pmem_type_info pointer_type_info; do objs="$objs $OUT/supc/$x.o"; done
fi
[ $bad -eq 0 ] || exit 1
$CXX $DEFS $INCS $PRE "$HERE/ua_exe.cpp" -o "$OUT/obj/ua_exe.o" 2>"$log" || { echo "FAIL ua_exe.cpp"; grep error "$log" | head -5; exit 1; }
$CXX $DEFS $INCS $PRE "$HERE/ua_dll.cpp" -o "$OUT/obj/ua_dll.o" 2>"$log" || { echo "FAIL ua_dll.cpp"; grep error "$log" | head -5; exit 1; }
# eedll.lib = edll.mmp's epoc sources too: up_dll_tls.cpp (Dll::Tls / SetTls / FreeTls keyed by THIS DLL's module
# handle), an archive member pulled into each DLL that calls it (link it before euser.elf); without it a DLL bound to
# euser's copy and every DLL shared euser's TLS slot (L9: ECOM's CGlobalData)
$CXX $DEFS $INCS $PRE "$EKA/euser/epoc/up_dll_tls.cpp" -o "$OUT/obj/ua_dll_tls.o" 2>"$log" || { echo "FAIL up_dll_tls.cpp"; grep error "$log" | head -5; exit 1; }
rm -f "$OUT/libeedll.a"; aarch64-linux-gnu-ar rcs "$OUT/libeedll.a" "$OUT/obj/ua_dll_tls.o"
rm -f "$OUT/libeuser.a"; aarch64-linux-gnu-ar rcs "$OUT/libeuser.a" $objs
echo "euser LP64: $(echo $objs | wc -w) objects -> libeuser.a"
LF="-nostdlib -shared -Wl,-Bsymbolic -Wl,-z,noseparate-code -Wl,-z,max-page-size=4096 -Wl,-z,norelro -Wl,-z,notext -Wl,--hash-style=sysv"
# euser.dll (L8): every object, every global exported; ordinals frozen to the 2010 eabi/euseru.def order, our LP64
# additions after it (freeze_def.py)
aarch64-linux-gnu-g++ $LF -Wl,-e,_E32Dll -Wl,--whole-archive "$OUT/libeuser.a" -Wl,--no-whole-archive \
    -o "$OUT/euser.elf" 2> "$OUT/link.log" || { grep -v warning "$OUT/link.log" | head -10; exit 1; }
aarch64-linux-gnu-nm -D --defined-only "$OUT/euser.elf" | awk '{print $3}' | LC_ALL=C sort > "$OUT/euser.syms"
# (round 16) euser.lp64.add = the frozen LP64-addition ordinals (append-only): an export added later never moves
# another one, so importers built earlier stay valid. A grown list comes out as $OUT/euser.lp64.def.add
python3 "$HERE/freeze_def.py" "$EKA/eabi/euseru.def" "$OUT/euser.syms" "$OUT/euser.lp64.def" "$HERE/euser.lp64.add"
python3 "${PHOREPOC_PDK:?}/tools/emitter/p64image.py" build "$OUT/euser.elf" "$OUT/euser.dll" --entry _E32Dll --uid3 0x100039e5 \
    --export-file "$OUT/euser.lp64.def"
echo "euser.dll: $(wc -l < "$OUT/euser.lp64.def") exports"
# an EXE against euser.dll: the EXE's objects + eexe (ua_exe.o) linked to euser.elf as a shared object; every
# reference into euser becomes a P64Image import (euser.dll, by ordinal)
link_exe() {	# <source> <name> <uid3>
  $CXX $DEFS $INCS $PRE "$1" -o "$OUT/$2.o"
  aarch64-linux-gnu-g++ $LF -Wl,-T,$HERE/initarray.ld -Wl,--gc-sections -Wl,-e,_E32Startup -Wl,-u,_E32Startup "$OUT/$2.o" "$OUT/obj/ua_exe.o" \
      "$OUT/euser.elf" -o "$OUT/$2.elf" 2> "$OUT/link.log" \
    || { grep -o "undefined reference to .*" "$OUT/link.log" | sort -u | head -20; grep -v undefined "$OUT/link.log" | head -5; exit 1; }
  python3 "${PHOREPOC_PDK:?}/tools/emitter/p64image.py" build "$OUT/$2.elf" "$OUT/$2.exe" --exe --entry _E32Startup --uid3 "$3" \
      --import "euser.dll=$OUT/euser.lp64.def"
  echo "LINK OK: $2.exe"
}
link_exe "$ARCHD/hello/hello7.cpp" hello7 0xE0640007
uid=8; for x in ${EXTRA_EXES:-}; do link_exe "$ARCHD/hello/$x.cpp" "$x" "0xE064000$uid"; uid=$((uid+1)); done
