// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0
// am_comm.cpp -- the serial console's physical driver: Syborg's own serial driver (oss.FCL.sf.adapt.Qemu
// baseport/syborg/serial/syborg_serial.cpp, compiled unmodified below) with its register helpers redirected to a small model of the
// Syborg UART over the PL011 of QEMU's `virt`. Unit 0 = the PL011 (INTID 33, SPI 1).
// The model: DATA = UARTDR (sending waits until TXFF is clear), FIFO_COUNT = 1 while the receive FIFO is not empty (the interrupt routine
// drains it), INT_ENABLE = the receive and receive timeout interrupts in UARTIMSC (they clear as the FIFO drains, never through UARTICR:
// characters that came before the port was opened keep their pending level, else QEMU stops feeding input).
// The kernel's own debug output still writes the PL011 directly (virt2_aboot.h kputc).
// Sources: the PL011 manual (Arm DDI 0183) and Syborg's serial register map (syborg_serial.h).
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
