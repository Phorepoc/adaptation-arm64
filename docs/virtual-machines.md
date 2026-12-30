# Virtual machines

A Phorepoc device with a 64-bit ARM processor can run another operating system beside its own: a guest with its own processors, memory, disks, network and screen. This document describes how it is built. It runs on Cortex-A53 hardware with a GIC-400 and in QEMU; the interface leaves room for a PC back end (VT-x, AMD-V), which does not exist yet.

## The kernel stays a micro kernel

1. **Resident in the kernel image:** only what cannot be loaded later. That is the part at EL2, which only the bootstrap can install (`os/kernel/arm64/hyp/el2.S`: about 420 lines of assembly, no policy, no allocation), and two functions of the interrupt controller code, `Arm64GicVirt` and `Arm64PpiEnable`.
2. **Everything else is a file.** `phehv.ldd` (kernel-lp64, the same for every architecture) and `phehv_arm64.pdd` (`os/drivers/hv`) are loaded by the monitor program and freed at its end. A back end is a physical device named `PheHv.<name>`; the kernel's own device framework asks each one's `Validate` whether the machine has the hardware.
3. **Nothing changes in the nanokernel or the kernel sources.** What the driver needs from the kernel is a list of exports, `os/kernel/arm64/ekern_additions.txt`.
4. **The devices of a guest are emulated in a user program.** A mistake there ends one program and not the device. The interrupt controller and PSCI are the exception: every timer tick of a guest goes through them.

| Where | What | Code |
|---|---|---|
| EL2 | vectors, a map of the RAM, six calls: version, map a GB, run, three for the TLB | `os/kernel/arm64/hyp/el2.S` |
| EL1, architecture | exits, stage 2 tables, the guest's GICv2, PSCI, WFI, trapped registers | `os/drivers/hv/` -> `phehv_arm64.pdd` |
| EL1, neutral | handles, guest memory, processor threads, the capability check | kernel-lp64 `os/drivers/hv/` -> `phehv.ldd` |
| User | the monitor `phevmm`: firmware or kernel, device tree, virtio devices, serial port, clock | core `os/src/phevmm` |
| User | the network of the guests, `phevmnet.dll` | core `os/src/phevmm` |
| User | the app "Virtual machines", `phemachines`, and the window for a guest's screen, `phevmview` | core `os/src/phemachines` |

## The interface

`phehv.h` and `phehv_arch.h` in kernel-lp64.

| Call | Meaning | Arm | A PC, planned |
|---|---|---|---|
| Caps | is there a hypervisor, why not, limits | EL2 part on every CPU, GICH known | CPUID, `IA32_FEATURE_CONTROL` or `VM_CR.SVMDIS` |
| NewMachine | the guest's physical address space | stage 2 table, VMID | EPT and VPID, or NPT and ASID |
| MapMemory | a memory slot of pinned pages | stage 2 entries | EPT or NPT entries |
| NewVcpu | a processor, run by one thread of the monitor | context page | VMCS or VMCB, local APIC |
| Run | runs in the calling thread until the monitor is needed | HVC to EL2 | VMLAUNCH and VMRESUME, or VMRUN |
| Kick | makes Run return | IPI, or wakes the waiting thread | the same |
| SetReg, GetReg | start state, debugging | own register ids | own register ids |
| SetIrq | a device's interrupt | SPI 32 + line | IOAPIC pin |

Run returns for a device access (address, size, data; the answer to a read goes in with the next Run), power off, reset, a call the kernel does not know, and failure. Everything else is answered in the kernel. The set follows the shape of FreeBSD's vmm; no code was taken.

## Processors and the scheduler

- A processor of a guest is an ordinary thread of the monitor inside Run. Priorities, time slices, the load balancer and `kill` work as for any thread.
- Interrupts are masked from the choice of the guest's pending interrupts to the return from the guest. A physical interrupt always ends the run, is taken by the kernel right after, and the reschedule happens there.
- The kernel's time slice timer is the virtual timer, which the guest needs. For the run it moves to the EL2 physical timer. `tests/bench/test/no_slice_timer.sh` is the control: without it a guest that never exits is not interrupted.
- While the guest's own timer interrupt is asserted, it is masked in the distributor; the guest's end of interrupt comes back through a maintenance interrupt and the line is sampled again.
- All 32 FP registers are switched on every run, both ways.
- An idle guest (WFI) blocks its thread until an interrupt, a kick or its timer.

## Memory

A guest's memory is a chunk of the monitor program. The driver pins it when the machine is made, so it is never paged or moved and stays with the machine until the last handle closes, and maps it through stage 2 to the guest, in 2 MB blocks where the physical pages allow them. The kernel does not map it: a guest costs RAM, not kernel addresses. A quarter of the RAM, 768 MB at most, stays free for the system; a machine that does not fit is refused, with the size that would fit. One guest can have 2047 MB at most. Before the first run the kernel cleans the chunk from the caches, because a guest starts with its caches off.

## What a guest finds

- **Start:** UEFI firmware (EDK2 ArmVirtQemuKernel with a display for machines without PCI, `recipes/uefi.sh`), so that ordinary installers and ready disk images start; or a Linux kernel with an initial RAM disk directly.
- **Disks:** up to four, virtio. Raw images, qcow2 (also made and enlarged by the monitor), ISO images read only.
- **Network:** virtio, a small network of its own behind the device's address (libslirp), over whatever connection the device has. Ports of the device can lead into the guest.
- **Screen and input:** virtio graphics, keyboard and pointer, shown in a window with an on-screen keyboard; or a console in the Terminal.
- **A user for a ready cloud image:** the app writes the small settings disk (label CIDATA) that such images read at their first start.

`machine.cfg` in the folder of a machine holds its settings; `phevmm.cpp` in core lists the keys.

## Security

- A guest reaches its memory slots and the virtual interrupt controller page. Everything else exits. The physical timer, the PMU, debug registers, SMC and implementation-defined registers are trapped.
- The kernel is trusted by EL2: a guest is kept away from the system, the system is not kept away from a guest.
- Opening the device needs the capability WriteDeviceData (`HvMayOpen()` in `phehv_ldd.cpp`).
- Known gap: the EL2 map uses blocks of 1 GB, and the block of the kernel image is writable and executable. A fault in the kernel could write the code at EL2.

## What it costs when no guest runs

`tests/bench/test/cost.sh` compares two checkouts of the kernel under QEMU with `-icount`, where time is the number of executed instructions and repeats exactly:

| | without | with |
|---|---|---|
| two thread switches through two semaphores, same CPU, three rounds | 3855, 3850, 3851 | 3855, 3850, 3851 |
| 100 million rounds of a loop with 1000 tick interrupts a second | 400189, 400184, 400177 us | 400186, 400184, 400177 us |
| kernel text and constants / data | 1914304 / 9908 bytes | 1933872 / 16116 bytes |

An emulator says nothing about caches and the TLB.

## A new board

A GICv2 with the virtualization extensions: define `BOARD_GICH_PA` and `BOARD_GICV_PA` in the board header and map GICH in `KBoardMaps`. The loader must start the image at EL2 on every CPU. Without either, the driver refuses with error -5 and `phevmm --caps` says why. GICv3 hosts are not supported yet: their list registers are system registers and need two more calls at EL2. 32-bit guests are not supported; 32-bit programs inside a 64-bit guest are.

An image recipe calls `recipes/hv.sh` for the drivers and programs.

## Cortex-A53 errata

- **1530924:** a speculative address translation during a switch between translation regimes may leave a wrong TLB entry. `el2.S` turns stage 1 walks off while the EL1 registers are half switched.
- **843819:** instruction fetches may go anywhere when translation is off at EL2 or EL3 while HCR_EL2.VM is set. That state does not occur: EL2's MMU stays on, and HCR_EL2.VM is 0 whenever the kernel runs.

VTTBR_EL2 is unknown after a reset, and TLB maintenance matches by the VMID in it even with stage 2 off. The bootstrap therefore writes 0 on every CPU, with or without virtual machines.

## Not done yet

A shared folder, programs of the guest started from the Phorepoc shell, memory taken back from an idle guest, a clean end of running guests when the device is switched off, stored firmware settings, a back end for PCs.
