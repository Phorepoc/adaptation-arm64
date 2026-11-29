# adaptation-arm64

This is the port of the Phorepoc OS kernel, Symbian's EKA2, to 64-bit ARM processors (AArch64). The 2010 release only
ran on 32-bit ARM. Phorepoc runs the kernel and its userland as native 64-bit code (LP64: 64-bit pointers, 32-bit
`TInt`). The type model and the rules the port keeps are in [core](https://github.com/Phorepoc/core)'s `docs/lp64.md`.

On its own this repository doesn't make a bootable system: a SoC and a board repository build on top of it and name
it in their `board.conf` (the pdk's docs/layering.md).

## What's in here

```
os/tools/phorepoc-arm64/nkern/      the nanokernel back end: nkern/arm64 (one CPU), nkern/arm64smp (SMP), their builds,
                                    and the bare-metal test board for QEMU virt (rungs L3, L4)
os/tools/phorepoc-arm64/ekern/      the EKA2 back end (backend/: exceptions, executive calls, the MMU and the flexible
                                    memory model's arm64 layer; mm/ + kernel/: the arch headers), the census and
                                    rung builds (L5-L9)
os/tools/phorepoc-arm64/ekern/board/ the board core (aboot.cpp: the bootstrap hand-off to EKA2, GICv2/v3, the timer
                                    tick, interrupts, fatal exceptions, the page tables) + the QEMU virt board
                                    (aboot_virt.h, virtio block/input, ramfb, PL011, PSCI power). A SoC repository
                                    supplies its own board header (-DPHE_ABOOT_BOARD=<header>)
os/tools/phorepoc-arm64/bootstrap/  the bootstrap (EL2 -> EL1, the first page tables, the high kernel map)
os/tools/phorepoc-arm64/efi/        the UEFI loader (BOOTAA64.EFI) and its ELF -> PE converter
os/tools/phorepoc-arm64/euser/      the arm64 user runtime of euser (entry points, atomics, executive-call stubs)
os/tools/phorepoc-arm64/user/       arm64 pieces of the C libraries (setjmp/longjmp, vfscanf)
os/tools/phorepoc-arm64/hello/      the user-mode rung tests (the first process, the first server, the first DLL)
```

What both 64-bit architectures share (the LP64 `e32def.h` overlay, the kernel's LP64 fix list, the P64Image loader
and the ROM builder) is core's `os/toolchain/lp64/`. At build time `os/` is laid over core's `os/`, so the paths line up with core's.

## Building

You don't build this repository by itself. Check it out next to core, the [pdk](https://github.com/Phorepoc/pdk) and
a board that uses it, and build that board (`phe ... -b <board>`). The compiler is the 64-bit toolchain image
(`aarch64-linux-gnu-gcc`, `-mcpu=cortex-a53 -mno-outline-atomics`: the code runs on ARMv8.0 cores).

## License

Phorepoc-authored files and modified Symbian files are EPL-2.0, with GPL-2.0-or-later as a Secondary License, and
unmodified Symbian files remain EPL-1.0. The license texts are in `LICENSES/`.

Contributions are welcome under the same terms. Add your name to `AUTHORS` in your first pull request.
