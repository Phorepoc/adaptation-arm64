# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
"""run_linux.py <Image> <log> <seconds> [regex=>text ...] -- boots a bench image in QEMU `virt` (GICv2, EL2, 4 Cortex-A53) with the
serial line on a pipe and plays a dialogue: when the output after the last step matches a regex, the text is typed (\\n and \\x01 are
understood; an empty text only waits). Each step is printed with its time since QEMU's start; the log has a time on every line.
Ends after the last step, on a fatal line, or when the time is up; QEMU always ends with it.
Environment: MEM (default 1G), SMP (4), VIRT (on), QEMU_EXTRA."""
import os
import re
import select
import subprocess
import sys
import time

img, log, limit = sys.argv[1], sys.argv[2], float(sys.argv[3])
steps = [a.split("=>", 1) for a in sys.argv[4:]]
cmd = ["qemu-system-aarch64", "-M", "virt,gic-version=2,virtualization=" + os.environ.get("VIRT", "on"), "-cpu", "cortex-a53",
       "-smp", os.environ.get("SMP", "4"), "-m", os.environ.get("MEM", "1G"), "-display", "none", "-monitor", "none", "-serial", "stdio",
       "-kernel", img, "-net", "none"] + os.environ.get("QEMU_EXTRA", "").split()
FATAL = re.compile(rb"SYSTEM FAULT|FATAL:|Kernel panic - not syncing|\[aboot\] DIE")
p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, bufsize=0)
t0 = time.time()
buf, seen, line, step, ok, end = b"", 0, b"", 0, True, None
total = 0
with open(log, "wb") as f:
    while time.time() - t0 < limit and total < 8 << 20:
        r, _, _ = select.select([p.stdout], [], [], 0.2)
        if r:
            d = os.read(p.stdout.fileno(), 65536)
            if not d:
                end = "QEMU ended"
                break
            total += len(d)
            buf += d
            line += d
            *full, line = line.split(b"\n")
            for x in full:
                f.write(b"%8.2f %s\n" % (time.time() - t0, x.rstrip(b"\r")))
            f.flush()
        if step < len(steps):
            m = re.compile(steps[step][0].encode()).search(buf, seen)
            if m:
                print("%7.2f s  step %d: %s" % (time.time() - t0, step + 1, m.group(0)[:100].decode("latin1").strip()))
                seen = m.end()
                text = steps[step][1].encode().decode("unicode_escape").encode("latin1")
                for c in text:
                    p.stdin.write(bytes([c]))
                    time.sleep(0.01)
                step += 1
        if step == len(steps) and steps:
            end = "all steps done"
            break
        if FATAL.search(buf, max(0, seen)):
            end = "fatal line"
            t0 -= 0
            time.sleep(0.5)
            break
    f.write(line + b"\n")
p.kill()
p.wait()
print("%7.2f s  %s; %d of %d steps, %d bytes of output" % (time.time() - t0, end or "time is up", step, len(steps), total))
sys.exit(0 if step == len(steps) else 1)
