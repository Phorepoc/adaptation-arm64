// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// am_comm.cpp -- plan L8: the serial console's driver pair on the AArch64 LP64 board. ECOMM.LDD is the REAL
// drivers/ecomm/d_comm.cpp (built into the kernel, entries renamed: ekern_census_lp64.sh MEDIA=1); the PDD is
// Syborg's REAL serial driver (oss.FCL.sf.adapt.Qemu baseport/syborg/serial/syborg_serial.cpp, compiled unmodified
// below) with its register helpers redirected to a small model of the Syborg UART over QEMU virt's PL011 -- the
// same shape as am_virtblk.cpp (Syborg's NVMemory driver over virtio-blk). Unit 0 = the PL011 (INTID 33, SPI 1).
// The model: DATA = UARTDR (TX waits for TXFF to clear), FIFO_COUNT = 1 while the RX FIFO is not empty (the ISR
// drains it), INT_ENABLE = the RX + RX-timeout interrupts in UARTIMSC (they clear as the FIFO drains; never cleared
// through UARTICR: characters that arrived before Open keep their pending level, else QEMU stops feeding input).
// The kernel's own debug output (Kern::Printf) still writes the PL011 directly (aboot.cpp kputc).
// Provenance: basis: the PL011 TRM (Arm DDI 0183: UARTDR 0x000, UARTFR 0x018 RXFE bit 4 / TXFF bit 5, UARTIMSC
// 0x038 RXIM bit 4 / RTIM bit 6, UARTICR 0x044) and Syborg's serial register map (syborg_serial.h, EPL-1.0).
// derived: our own. not-read: n/a.
#include <kernel/kern_priv.h>
#include <assp.h>
#include <mmboot.h>


static inline volatile TUint32& Pl011(TUint aOffset)
	{
	return *(volatile TUint32*)(KPrimaryIOBase + 0x09000000u + aOffset);	// aboot maps the PL011 page
	}

const TLinAddr KHwBaseUart0 = 0, KHwBaseUart1 = 0, KHwBaseUart2 = 0, KHwBaseUart3 = 0;	// the model ignores the base
const TInt EIntSerial0 = 33;		// QEMU virt: the PL011 = SPI 1
const TInt EIntSerial1 = -1, EIntSerial2 = -1, EIntSerial3 = -1;	// no other units (Interrupt::Bind fails)

static TUint32 PheUartReadReg(TLinAddr, TUint32 aReg);
static void PheUartWriteReg(TLinAddr, TUint32 aReg, TUint32 aVal);
#define ReadReg PheUartReadReg
#define WriteReg PheUartWriteReg
#include "syborg_serial.cpp"

static TUint32 PheUartReadReg(TLinAddr, TUint32 aReg)
	{
	switch (aReg)
		{
	case DCommSyborgSoc::SERIAL_DATA:
		return Pl011(0x000) & 0xff;
	case DCommSyborgSoc::SERIAL_FIFO_COUNT:
		return (Pl011(0x018) & (1u << 4)) ? 0 : 1;
	default:
		return 0;
		}
	}

static TBool PheUartOpen;	// ECOMM owns the receive side (INT_ENABLE written 1)

static void PheUartWriteReg(TLinAddr, TUint32 aReg, TUint32 aVal)
	{
	switch (aReg)
		{
	case DCommSyborgSoc::SERIAL_DATA:
		while (Pl011(0x018) & (1u << 5)) {}
		Pl011(0x000) = aVal & 0xff;
		break;
	case DCommSyborgSoc::SERIAL_INT_ENABLE:
		PheUartOpen = aVal != 0;
		Pl011(0x038) = aVal ? ((1u << 4) | (1u << 6)) : 0;
		break;
	default:
		break;
		}
	}
// (plan L10: the plan-L9 serial-keys stand-in that was here is gone -- keyboard + touch = board/am_input.cpp, virtio-input)
