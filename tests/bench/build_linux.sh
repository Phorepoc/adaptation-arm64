#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# build_linux.sh <out> [key=value ...] -- a bench image that starts phevmm with a Linux guest: the ROM with euser, hal, efsrv, efile (the
# secondary process) and phevmm as estart.exe, the guest's files under Z:\phevmm (GUEST=<dir of guest_prep.py>, DISK=<image file>, its
# place Z:\phevmm\disk.img), and the kernel. NO_GUEST=1 = no guest files (for selftest=2). The key=value words are the lines of guest.cfg. Runs like build_kernel.sh.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); O=$1; shift
I=/o/build/arm64img; G=${GUEST:-/o/guest}; mkdir -p "$O"; D=${DRIVERS:-/o/kd/drivers}	# build_drivers.sh
{ echo '# written by build_linux.sh'; echo 'kernel=Z:\phevmm\Image'; [ -n "${NO_INITRD:-}" ] || echo 'initrd=Z:\phevmm\initramfs'
  [ -z "${DISK:-}" ] || echo 'disk=Z:\phevmm\disk.img'; for a in "$@"; do echo "$a"; done; } > "$O/guest.cfg"
A="$O/rom.args"
{ for f in euser.dll hal.dll efsrv.dll efile.exe; do printf -- '--xip\nSys\\Bin\\%s=%s\n' "$f" "$I/$f"; done
  printf -- '--xip\nSys\\Bin\\estart.exe=%s\n' "$I/phevmm.exe"
  for f in phehv.ldd phehv_arm64.pdd phehvtest.ldd; do printf -- '--data\nSys\\Bin\\%s=%s\n' "$f" "$D/$f"; done
  printf -- '--data\nphevmm\\guest.cfg=%s\n' "$O/guest.cfg"
  [ -n "${NO_GUEST:-}" ] || printf -- '--data\nphevmm\\Image=%s\n' "$G/Image"
  [ -n "${NO_GUEST:-}${NO_INITRD:-}" ] || printf -- '--data\nphevmm\\initramfs=%s\n' "$G/initramfs"
  [ -z "${DISK:-}" ] || printf -- '--data\nphevmm\\disk.img=%s\n' "$DISK"
} > "$A"
python3 /hv/pdk/tools/p64rom.py "$A" "$O/rom.bin" --images "$I" --secondary-name efile.exe > "$O/rom.log" 2>&1 || { tail -8 "$O/rom.log"; exit 1; }
ls -la "$O/rom.bin" | awk '{print "rom", $5}'
[ -z "${ROM_ONLY:-}" ] || exit 0
ROMFILES="$O/rom.bin" KOUT="$O/k" bash "$HERE/build_kernel.sh" 2>&1 | tail -3 | cut -c1-300
rm -f "$O/rom.bin" "$O/k/obj/romfiles.bin" "$O/k/obj/romfiles.o" "$O/k/ekern.elf"
