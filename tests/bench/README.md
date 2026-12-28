# The bench for virtual machines

Builds small images of the arm64 kernel for QEMU's `virt` machine with EL2 and runs guests in them. QEMU emulates neither caches nor speculation, so cache and TLB maintenance and the errata handling can only be proven on a device.

It needs Docker and, beside this repository, `kernel-lp64`, `core` and `pdk`. The 2010 sources are expected in `core/symbian`; `BASE=<folder>` names another place, `HV=<folder>` another place for the repositories. Everything runs in `ghcr.io/phorepoc/arm`; results go to the Docker volume `hv` (`/o`). The scripts run from a Linux shell or Git Bash.

| Command | What |
|---|---|
| `bash test.sh` | kernel, driver files, `phevmm`, and an image that runs the self test, with EL2 and without it. Expected: `[hv] SELFTEST PASS`, `drivers freed: 0`, and a refusal without EL2 |
| `bash hv.sh gp 100 python3 -I guest_prep.py <Alpine virt ISO for aarch64> /o/guest` | once: takes a guest's kernel and initial RAM disk out of the image. The guest is test data and stays out of git |
| `bash test/linux_shell.sh` | Linux with two processors to its shell, `nproc`, power off, drivers freed |
| `bash test/linux_disk.sh` | Alpine Linux from a virtio disk to its login (the ISO in `<HV>/dl/alpine`) |
| `bash hv.sh cost 175 bash test/cost.sh base new` | what the kernel pays when no guest runs; `<HV>/base` holds checkouts to compare with |
| `bash hv.sh nat 45 bash test/native_linux.sh 35` | the same guest directly on QEMU, as a reference |
| `bash test/no_slice_timer.sh` | the control that must fail: a kernel whose time slice does not interrupt a guest. It edits `el2.S` for the run |
| `bash hv.sh mut 100 bash test/mutate.sh` | does the host test notice faults |
| `bash test/ui_boot_bench.sh new 240` | a complete 64-bit phone image in the emulator, with screen, touch, keyboard and disk. It takes the file list of a finished phone build from the volume `PHONE_V`; `DISPLAY_INC` = the folder of its `drivers/display.h` in the container |

The pure logic has tests on the host: `../hyp/run.sh` here (stage 2 tables, interrupt controller) and `os/src/phevmm/tests` in core (virtio, device tree, loader, qcow2).

`board/` is the board layer: `virt2_aboot.h` and the drivers for the serial line, `ramfb`, virtio input and a virtio disk.
