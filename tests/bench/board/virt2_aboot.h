// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0
// virt2_aboot.h -- the board header (adaptation-arm64 board/aboot.cpp, PHE_ABOOT_BOARD) of the hypervisor bench: QEMU
// `virt` with gic-version=2 (GICv2 with the virtualization extensions, PHE_GICV2): GICD
// 0x08000000, GICC 0x08010000, GICH 0x08030000, GICV 0x08040000, maintenance PPI 25.
// Basis: the virt memory map from QEMU's documentation.
#define BOARD_GICH_PA 0x08030000UL
#define BOARD_GICV_PA 0x08040000UL
static volatile u32* const uart = (volatile u32*)PA2VA(0x09000000UL);
static void kputc(char c) { while (uart[0x18 / 4] & (1 << 5)) {} uart[0] = (u32)c; }

static inline void BoardPrintEnter(const char*, u64) {}
static inline void BoardPrintLeave() {}
static void Flush() {}
static void EarlyFlush() {}
static inline void BoardStartTick() {}
static inline void BoardTickEarly(TSubScheduler&, u64, const u64*) {}
static inline void BoardTickNote() {}
static inline void BoardTickLate(u64) {}
static void BoardSafeReset() {}
static inline void BoardEarlyInit() {}

static void BoardPlatform(u64 dtb_pa, u64& ramBase, u64& ramTop)
	{
	const u8* fdt = (const u8*)PA2VA(dtb_pa);
	u32 len = 0;
	const u8* mreg = fdt_find(fdt, "memory", 0, "reg", &len);
	const u8* greg = fdt_find(fdt, 0, "arm,cortex-a15-gic", "reg", &len);
	if (!mreg || !greg) Die("no /memory or GICv2 node in the DTB");
	ramBase = be64(mreg); ramTop = ramBase + be64(mreg + 8);
	Trace("DTB RAM base", ramBase); Trace("DTB RAM top", ramTop);
	gicd = (volatile u8*)PA2VA(be64(greg)); gicc = (volatile u8*)PA2VA(be64(greg + 16));
	}

static const SBoardMap KBoardMaps[] =
	{
	{ PA2VA(0x08000000UL), 0x08000000UL, 0x00060000UL, 0 },	// GICD, GICC, GICH, GICV (64 KB each, GICV 128 KB)
	{ PA2VA(0x09000000UL), 0x09000000UL, KPageSize, 0 },		// PL011
	{ PA2VA(0x09020000UL), 0x09020000UL, KPageSize, 0 },		// fw_cfg (ramfb, test/ui_boot.sh)
	{ PA2VA(0x0A000000UL), 0x0A000000UL, 0x4000, 0 },		// virtio-mmio: 32 transports x 0x200
	};

static inline void BoardOnKernelTables() {}
static inline void BoardEnterKernel() {}
