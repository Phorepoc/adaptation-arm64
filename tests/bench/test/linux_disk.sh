#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# linux_disk.sh -- from Git Bash: Alpine Linux as a guest, from its ISO image as a read-only virtio disk to its login, a read of the whole
# disk with its checksum, power off through its init. Before it: as linux_shell.sh. 4 to 7 minutes, the emulator is slow; log
# /o/lx-disk/log in the volume. All steps done = passed.
ISO=${ISO:-alpine-virt-3.25.1-aarch64.iso}
export DISK=/hv/dl/alpine/$ISO
export CFG='mem=512
cpus=2
console=serial
stats=10
cmdline=console=ttyAMA0 modules=virtio_mmio,virtio_blk,loop,squashfs'
export STEPS='localhost login:=>root\n
localhost:~#=>cat /etc/alpine-release; nproc; mount | grep vda; grep virtio /proc/interrupts; sha256sum /dev/vda\n
/dev/vda=>\n
localhost:~#=>poweroff\n
drivers freed: 0.*before [0-9]+ KB=>'
export SHOW='\[vm\] [^p]|panic|virtio[0-9]|iso9660|login|^ *[0-9.]+ [0-9][0-9.]*$|Welcome|Power down|FAULT|DIE|  /dev/vda'
export MEM=${MEM:-3G}
bash "$(dirname "$0")/../lx.sh" lx-disk "${SECS:-400}"
