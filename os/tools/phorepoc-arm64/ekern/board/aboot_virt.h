/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

// aboot_virt.h -- the QEMU virt board of the arm64 ekern board core (aboot.cpp: the default board): the PL011
// console, the DTB's RAM and GICv3, the virt device map. No log to flush, nothing to do on a reset.
// Provenance: cut out of aboot.cpp unchanged (our own; the virt memory map from QEMU's documentation).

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
	// ---- DTB: RAM, GIC
	const u8* fdt = (const u8*)PA2VA(dtb_pa);
	u32 len = 0;
	const u8* mreg = fdt_find(fdt, "memory", 0, "reg", &len);
	const u8* greg = fdt_find(fdt, 0, "arm,gic-v3", "reg", &len);
	if (!mreg || !greg) Die("no /memory or GICv3 node in the DTB");
	ramBase = be64(mreg); ramTop = ramBase + be64(mreg + 8);
	Trace("DTB RAM base", ramBase); Trace("DTB RAM top", ramTop);
	gicd = (volatile u8*)PA2VA(be64(greg)); gicr = (volatile u8*)PA2VA(be64(greg + 16));
	}

static const SBoardMap KBoardMaps[] =
	{
	{ PA2VA(0x08000000UL), 0x08000000UL, 0x00200000UL, 0 },	// GICD + GICR (4 CPUs)
	{ PA2VA(0x09000000UL), 0x09000000UL, KPageSize, 0 },		// PL011
	{ PA2VA(0x09020000UL), 0x09020000UL, KPageSize, 0 },		// fw_cfg (ramfb, plan L9)
	{ PA2VA(0x0A000000UL), 0x0A000000UL, 0x4000, 0 },		// virtio-mmio: 32 transports x 0x200
	};

static inline void BoardOnKernelTables() {}
static inline void BoardEnterKernel() {}
