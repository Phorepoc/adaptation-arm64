#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# native_linux.sh <seconds> -- the reference for the guest's times: the same Linux Image and initramfs (guest_prep.py) directly on
# the emulator, without Phorepoc, with 2 CPUs and 256 MB. Runs in the container; prints the milestones.
set -u
G=${GUEST:-/o/guest}; L=/o/log/native.txt; T=$1
# the output goes through a filter that puts the wall clock time on each line
timeout -k 3 "$T" qemu-system-aarch64 -M virt,gic-version=2,virtualization=${VIRT:-off} -cpu cortex-a53 -smp 2 -m 256M -display none -monitor none \
	-serial stdio -net none -kernel "$G/Image" -initrd "$G/initramfs" -append "console=ttyAMA0" </dev/null 2>&1 |
	python3 -c 'import sys, time
t = time.time()
for l in sys.stdin.buffer:
    print("%8.2f %s" % (time.time() - t, l.decode("latin1").rstrip()), flush=True)' > $L
grep -aE 'Run /init|Mounting boot media|virtio-ports|recovery|BusyBox' $L | cut -c1-120
