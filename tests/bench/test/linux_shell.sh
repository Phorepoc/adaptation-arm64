#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# linux_shell.sh -- from Git Bash: Linux as a guest under Phorepoc on QEMU, 2 processors, to the shell of Alpine's initial RAM disk (it
# has no disk, so it ends in the recovery shell), some commands, power off, drivers freed. Before it, once: guest_prep.py, and
# test.sh (kernel, driver files, the user side). About 2 minutes; log /o/lx-shell/log in the volume. "4 of 4 steps" = passed.
export CFG='mem=256
cpus=2
console=serial
stats=5
cmdline=console=ttyAMA0 earlycon=pl011,0x9000000'
export STEPS='~ #=>nproc; uname -a; date -u; cat /proc/interrupts\n
~ #=>sleep 21\n
~ #=>poweroff -f\n
drivers freed: 0.*before [0-9]+ KB=>'
export SHOW='\[vm\]|panic|CPU1|^ *[0-9.]+ [0-9]$|aarch64 Linux|FAULT|IPI|arch_timer|UTC|rtc|Power down'
bash "$(dirname "$0")/../lx.sh" lx-shell "${SECS:-110}"
