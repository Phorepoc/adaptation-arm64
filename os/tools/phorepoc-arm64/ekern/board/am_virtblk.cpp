// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// am_virtblk.cpp -- plan L7: the AArch64 LP64 copy of src/phorepoc-arm/virt/blk/virtblk.cpp (ours, the 32-bit virt
// port): changes = the device base/INTID from the QEMU virt map, a 64-bit transfer-buffer address (TPhysAddr above
// 4 GB), and VirtBlkPresent() so a boot without a disk keeps going. Linked into the kernel (ekern_census MEDIA=1)
// with the driver's entry points renamed, started by am_media.cpp.
// Provenance: basis: src/phorepoc-arm/virt/blk/virtblk.cpp (ours); the virtio 1.0 spec (legacy MMIO, OASIS) for the
// registers. derived: adapted (our own). not-read: n/a.
//
// The 32-bit original: a persistent C: on QEMU `virt` = Syborg's REAL NVMemory
// media driver (oss.FCL.sf.adapt.Qemu/baseport/syborg/mednvmemory/syborg_mednvmemory.cpp, compiled unmodified below)
// on a virtio-blk disk (-drive if=none,id=c,file=.. -device virtio-blk-device,drive=c). The driver only knows the
// Syborg NVMemory registers (a shared transfer buffer + offset/size/direction/execute, an interrupt, STATUS = the
// sectors moved), so its ReadReg/WriteReg are redirected to a small model of that device over one legacy virtio-mmio
// queue: EXECUTE submits one 3-descriptor request (header, the transfer buffer, the status byte), the completion
// interrupt reaches the driver's own Isr, whose STATUS read acknowledges it. Same shape as ramfb/virtfb.cpp.
#include "locmedia.h"
#include "platform.h"
#include <kernel/kern_priv.h>
#include <assp.h>
#include <mmboot.h>	// KPrimaryIOBase
#include "syborg_mednvmemory.h"

const TUint KHwNVMemoryDevice = 0;
const TLinAddr KHwBaseVirtio = KPrimaryIOBase + 0x0A000000u;	// QEMU virt: virtio-mmio transports (aboot maps 16 KB)
const TInt EIntVirtio0 = 48;								// QEMU virt: transport n = SPI 16 + n = INTID 48 + n		// the driver's base argument: unused by the model

// legacy virtio-mmio registers (as input/virtinput.cpp)
const TUint KVmMagic = 0x000, KVmVersion = 0x004, KVmDeviceId = 0x008, KVmGuestFeatures = 0x020,
			KVmGuestPageSize = 0x028, KVmQueueSel = 0x030, KVmQueueNumMax = 0x034, KVmQueueNum = 0x038,
			KVmQueueAlign = 0x03c, KVmQueuePfn = 0x040, KVmQueueNotify = 0x050, KVmInterruptStatus = 0x060,
			KVmInterruptAck = 0x064, KVmStatus = 0x070, KVmConfig = 0x100;
const TUint32 KVirtioMagic = 0x74726976;	// "virt"
const TUint32 KVirtioDeviceBlock = 2;
const TUint KStatusAck = 1, KStatusDriver = 2, KStatusDriverOk = 4;
const TInt KTransports = 32, KTransportSize = 0x200;
const TInt KQueueSize = 4;
const TUint KPage = 0x1000;
const TUint16 KDescFlagNext = 1, KDescFlagWrite = 2;
const TUint32 KBlkTypeIn = 0, KBlkTypeOut = 1;

struct SVirtqDesc { TUint32 iAddrLo; TUint32 iAddrHi; TUint32 iLen; TUint16 iFlags; TUint16 iNext; };
struct SVirtqUsedElem { TUint32 iId; TUint32 iLen; };
struct SBlkReq { TUint32 iType; TUint32 iReserved; TUint32 iSectorLo; TUint32 iSectorHi; TUint8 iStatus; };

// page 0 = descriptors + available ring, page 1 = used ring, page 2 = the request header + status byte
static struct
	{
	TLinAddr iBase;
	TInt iIrq;
	TPhysAddr iPhys;
	volatile SVirtqDesc* iDesc;
	volatile TUint16* iAvail;
	volatile TUint16* iUsedHdr;
	volatile SBlkReq* iReq;
	TUint16 iLastUsed;
	TPhysAddr iShared;
	TUint32 iOffset, iSize, iDirection;
	} B;

static inline volatile TUint32& VmReg(TUint aOffset) { return *(volatile TUint32*)(B.iBase + aOffset); }

static TInt VirtBlkFind()
	{
	for (TInt n = 0; n < KTransports; n++)
		{
		TLinAddr b = KHwBaseVirtio + n * KTransportSize;
		if (*(volatile TUint32*)(b + KVmMagic) == KVirtioMagic && *(volatile TUint32*)(b + KVmVersion) == 1
			&& *(volatile TUint32*)(b + KVmDeviceId) == KVirtioDeviceBlock)
			return n;
		}
	return -1;
	}

TBool VirtBlkPresent() { return VirtBlkFind() >= 0; }

static TInt VirtBlkInit()
	{
	if (B.iBase)
		return KErrNone;
	TInt n;
	for (n = 0; n < KTransports; n++)
		{
		B.iBase = KHwBaseVirtio + n * KTransportSize;
		if (VmReg(KVmMagic) == KVirtioMagic && VmReg(KVmVersion) == 1 && VmReg(KVmDeviceId) == KVirtioDeviceBlock)
			break;
		}
	if (n == KTransports)
		Kern::Fault("virtblk: no virtio-blk disk (-device virtio-blk-device)", 0);
	B.iIrq = EIntVirtio0 + n;
	DPlatChunkHw* chunk;
	TInt r = Epoc::AllocPhysicalRam(3 * KPage, B.iPhys, 12);
	if (r == KErrNone)
		r = DPlatChunkHw::New(chunk, B.iPhys, 3 * KPage, EMapAttrSupRw | EMapAttrFullyBlocking);
	if (r != KErrNone)
		Kern::Fault("virtblk: queue memory", r);
	TLinAddr lin = chunk->LinearAddress();
	memclr((TAny*)lin, 3 * KPage);
	B.iDesc = (volatile SVirtqDesc*)lin;
	B.iAvail = (volatile TUint16*)(lin + KQueueSize * sizeof(SVirtqDesc));
	B.iUsedHdr = (volatile TUint16*)(lin + KPage);
	B.iReq = (volatile SBlkReq*)(lin + 2 * KPage);
	VmReg(KVmStatus) = 0;
	VmReg(KVmStatus) = KStatusAck;
	VmReg(KVmStatus) = KStatusAck | KStatusDriver;
	VmReg(KVmGuestFeatures) = 0;
	VmReg(KVmGuestPageSize) = KPage;
	VmReg(KVmQueueSel) = 0;
	if (VmReg(KVmQueueNumMax) < (TUint)KQueueSize)
		Kern::Fault("virtblk: queue too small", VmReg(KVmQueueNumMax));
	VmReg(KVmQueueNum) = KQueueSize;
	VmReg(KVmQueueAlign) = KPage;
	VmReg(KVmQueuePfn) = B.iPhys / KPage;
	VmReg(KVmStatus) = KStatusAck | KStatusDriver | KStatusDriverOk;
	Kern::Printf("[virtblk] virtio-blk on transport %d (irq %d): %d sectors", n, B.iIrq, VmReg(KVmConfig));
	return KErrNone;
	}

static TInt VirtBlkIrq()
	{
	VirtBlkInit();
	return B.iIrq;
	}

// one request = the 3-descriptor chain 0 -> 1 -> 2
static void VirtBlkExecute()
	{
	TPhysAddr req = B.iPhys + 2 * KPage;
	B.iReq->iType = B.iDirection == NVMEM_TRANSACTION_WRITE ? KBlkTypeOut : KBlkTypeIn;
	B.iReq->iReserved = 0;
	B.iReq->iSectorLo = B.iOffset;
	B.iReq->iSectorHi = 0;
	B.iReq->iStatus = 0xff;
	B.iDesc[0].iAddrLo = (TUint32)req;
	B.iDesc[0].iAddrHi = (TUint32)(req >> 32);
	B.iDesc[0].iLen = 16;
	B.iDesc[0].iFlags = KDescFlagNext;
	B.iDesc[0].iNext = 1;
	B.iDesc[1].iAddrLo = (TUint32)B.iShared;
	B.iDesc[1].iAddrHi = (TUint32)(B.iShared >> 32);
	B.iDesc[1].iLen = B.iSize * KDiskSectorSize;
	B.iDesc[1].iFlags = KDescFlagNext | (B.iDirection == NVMEM_TRANSACTION_WRITE ? 0 : KDescFlagWrite);
	B.iDesc[1].iNext = 2;
	B.iDesc[2].iAddrLo = (TUint32)(req + 16);
	B.iDesc[2].iAddrHi = (TUint32)((req + 16) >> 32);
	B.iDesc[2].iLen = 1;
	B.iDesc[2].iFlags = KDescFlagWrite;
	TUint16 idx = B.iAvail[1];
	B.iAvail[2 + idx % KQueueSize] = 0;
	__e32_memory_barrier();
	B.iAvail[1] = (TUint16)(idx + 1);
	__e32_memory_barrier();
	VmReg(KVmQueueNotify) = 0;
	}

static TUint32 VirtBlkReadReg(TUint32 /*aBase*/, TUint32 aReg)
	{
	VirtBlkInit();
	switch (aReg)
		{
	case R_NVMEM_NV_MEMORY_SIZE:
		return VmReg(KVmConfig);		// capacity in 512-byte sectors (low word)
	case R_NVMEM_STATUS:				// the Isr's read: acknowledge, retire the request, report what moved
		VmReg(KVmInterruptAck) = VmReg(KVmInterruptStatus);
		__e32_memory_barrier();
		B.iLastUsed = B.iUsedHdr[1];
		return B.iReq->iStatus == 0 ? B.iSize : 0;
	default:
		return 0;
		}
	}

static void VirtBlkWriteReg(TUint32 /*aBase*/, TUint32 aReg, TPhysAddr aVal)	// 64-bit: the buffer address
	{
	VirtBlkInit();
	switch (aReg)
		{
	case R_NVMEM_SHARED_MEMORY_BASE: B.iShared = aVal; break;
	case R_NVMEM_TRANSACTION_OFFSET: B.iOffset = (TUint32)aVal; break;
	case R_NVMEM_TRANSACTION_SIZE: B.iSize = (TUint32)aVal; break;
	case R_NVMEM_TRANSACTION_DIRECTION: B.iDirection = (TUint32)aVal; break;
	case R_NVMEM_TRANSACTION_EXECUTE: VirtBlkExecute(); break;
	default: break;
		}
	}

#define ReadReg VirtBlkReadReg
#define WriteReg VirtBlkWriteReg
#define EIntNVMemoryDevice VirtBlkIrq()
#include "syborg_mednvmemory.cpp"
