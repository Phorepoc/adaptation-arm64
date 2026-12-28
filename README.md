# adaptation-arm64

The AArch64 (arm64) LP64 kernel of Phorepoc: 64-bit pointers on the same EKA2 kernel, boards and ROM recipe as the
32-bit images. The architecture code only: the SoC hooks live in the SoC repositories, the board facts (pins, RAM
range, devices) in the board repositories.

## Layout

- `os/kernel/arm64/nkern/` -- the nanokernel back ends: `arm64smp/` (the SMP scheduler, atomics, utilities, the
  platform header; what the kernel builds), `arm64/` (the uniprocessor back end, kept for single-core bring-up) and
  `vectors.S` (the EL1 exception vectors).
- `os/kernel/arm64/backend/` -- the EKA2 back end: exceptions and exec calls (`xa_exec.cpp`), user memory access and
  threads (`xa_kernel.cpp`), the MMU (`xa_mmu.cpp`), the nanokernel glue (`xa_nkern.cpp`) and the variant
  (`xa_variant.cpp`: the ASSP interface over the GIC and the generic timer).
- `os/kernel/arm64/mm/` -- the memory-model geometry (`mmboot.h`, `mmtypes.h`, `xmmu.h`): the user and kernel maps in
  two 4 GiB windows above the low 4 GiB, 4 KB pages.
- `os/kernel/arm64/kernel/assp.h`, `arm64_cpu.h`, `port_prelude.h` -- the ASSP class, the CPU inlines, the compiler
  prelude.
- `os/kernel/arm64/board/` -- the generic board core: `aboot.cpp` (the hand-off from the bootstrap to EKA2: the
  kernel page tables, super page, ROM header, kernel-lp64's ROM builder, the IRQ entry, the tick), `am_media.cpp`
  (starts the local-media stack and the board's drives), `am_power.cpp` (PSCI off / restart), `variantmediadef.h`.
- `os/kernel/arm64/bootstrap/` -- the generic bootstrap for the arm64 Linux boot protocol (`boot.S`: EL2 -> EL1, the
  first translation tables, the MMU), the AP entry for PSCI CPU_ON (`smp_entry.S`) and the link script. Its hook points
  (`boot_hooks.inc`) take a SoC's `soc_boot.inc` and a board's `board_boot.inc` from the board layer's include path:
  `EL2_SETUP` (the EL2 state the firmware leaves UNKNOWN), `BOOT_EXTRA_MAPS` (more 1 GB blocks in the first tables)
  and `BOOT_MARK n` (progress marks before the console). The link address is the board's `LOAD_PA`.
- `os/kernel/arm64/hyp/el2.S` -- the only part of virtual machines that is in the kernel image: what a CPU keeps at EL2 when the
  loader starts it there (vectors, a map of the RAM, the world switch), installed by the bootstrap, passive until a guest runs.
- `os/drivers/hv/` -- everything else of virtual machines, as driver files that a monitor program loads and frees: `phehv_arm64.pdd`
  (`hv_arm64.cpp`, the stage 2 tables `stage2.h`, the guest's GICv2 `vgic2.h`), the arm64 back end of kernel-lp64's `phehv.ldd`; and
  `phehvtest.ldd` (`selftest.cpp`, `selftest_guest.S`), its test, not for normal images. `tests/hyp/run.sh` tests the pure logic on the
  host. A board whose GICv2 has the virtualization extensions defines `BOARD_GICH_PA` and `BOARD_GICV_PA` in its header and maps GICH
  in `KBoardMaps`; without them, or entered at EL1, the driver refuses the machine.
  The design: `docs/virtual-machines.md`; images and guests in QEMU: `tests/bench`.
- `os/kernel/arm64/efi/` -- a UEFI loader (`loader.c`) and the ELF-to-PE step for it (`elf2pe.py`).
- `os/kernel/arm64/ekern_additions.txt` -- what the kernel exports after the ordinals of the 2010 kernel, append-only.
- `recipes/kernel.sh` -- the build. It also writes the kernel's export list and compiler flags for
- `recipes/hv.sh` -- the drivers and the monitor program of virtual machines for a board's image: a list of files for its ROM.
- `recipes/driver.sh` -- the build of a kernel driver as a file (`.ldd`, `.pdd`): a 64-bit image that imports `ekern.exe` by ordinal, which
  `User::LoadLogicalDevice` and `User::LoadPhysicalDevice` load from the ROM file system or a drive. Such a driver needs no place in the
  kernel image and no hook in the board core.

## The build and the board layer

`recipes/kernel.sh` builds the kernel view (the pinned kernel source, core's LP64 type model, kernel-lp64), the exec
tables, then ekern + the flexible memory model + nkernSMP + the arm64 back end + the board core into one relocatable
object, `arm64-kernel.o`. That step needs no board. With `PHOREPOC_ARM64_BOARD=<dir>` it then links a bootable
`Image` from the board layer's `board.env`:

- `BOARD_HEADER`: the board header `aboot.cpp` includes (PHE_ABOOT_BOARD). It provides `kputc`,
  `BoardPrintEnter/Leave`, `Flush`, `EarlyFlush`, `BoardSafeReset`, `BoardStartTick`, `BoardTickEarly/Note/Late`,
  `BoardEarlyInit`, `BoardPlatform` (the RAM range and the interrupt controller bases), `KBoardMaps` (its device
  maps), `BoardOnKernelTables`, `BoardEnterKernel`; optionally `ap_main`, `BOARD_ROM_LIST_MAX` and
  `BOARD_PSCI_CONDUIT` (`EPsciSmc` / `EPsciHvc`, `board/psci.h`: used when the loader passes no device tree with a
  `/psci` method; the architecture layer names no conduit of its own).
- `BOARD_DEFS`, `BOARD_SRCS` (its `.c` files built with `BOARD_CFLAGS` only), `BOARD_RENFILES` (drivers with their own
  flags or renamed entry points: its media, display, serial),
  `BOARD_OBJS`.
- `LOAD_PA`: where its loader places the image (default 0x40080000); `MCPU`: its CPU (default cortex-a53).
- `BOOT_S`, `SMP_S`, `LINK_LD`: its own bootstrap when the hook points are not enough (default:
  `os/kernel/arm64/bootstrap`).

Weak hooks the core calls when a board defines them: `Arm64StartInput`, `Arm64StartDisplay`, `BoardDiskPresent`,
`Arm64BoardFatal`, `Arm64CrashFlush`, the media and serial factories (`InitExtension_nvmem`, `CreatePhysicalDevice_uart`
...), and kernel-lp64's `Lp64BuiltinDevice`.

What a phone board supplies through this interface: its board header (UART, interrupt controller, the fixed RAM range
when there is no device tree, the status LED pins), the SD block driver as the media factory, the display stack and
the touch input. The SoC hooks (interrupt controller variant, clocks, the SoC's SD and display engines) come from the
SoC repository; the board facts from the board repository.

The QEMU `virt` board (virtio block, input and framebuffer devices, the PL011 serial pair) is not part of this
repository. It is a board and belongs in a board repository of its own, where it can also serve as a CI smoke test.

## Differences from the 32-bit kernels (CPU-forced)

- AArch64 EL1 with 4-level translation tables; user and kernel maps above the low 4 GiB.
- The ROM is built at boot by kernel-lp64's ROM builder from the PORF list (64-bit images are P64Image).
- ARMv8.0 code only (`-mcpu=cortex-a53 -mno-outline-atomics`); the recipe refuses an image with LSE atomics.

## Status

The kernel sources are the ones the private 64-bit bring-up booted. Open: TODO markers in the back end (kernel-mode
fault recovery, the cache maintenance for DMA, warm-reset detection).
