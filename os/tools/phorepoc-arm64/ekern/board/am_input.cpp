// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// am_input.cpp -- plan L10: keyboard + touch on the AArch64 LP64 board = virtio-input on QEMU virt's virtio-mmio
// transports (-device virtio-keyboard-device -device virtio-tablet-device). The port of the 32-bit virt driver
// (src/phorepoc-arm/virt/input/virtinput.cpp, ours) decided 2026-11-17 (L10 input) (the
// research trio), with its listed changes:
//  - the transport (legacy virtio-mmio: probe, one 16-entry event queue, ISR acknowledge, post / take a buffer) is
//    TVirtioInputQueue; the event part (DVirtInput) turns Linux input events into TRawEvents;
//  - Kern::AddEvent only from the DFC; on KErrOverflow the event's buffer is KEPT (not returned to the device) and the
//    DFC retries 10 ms later -- no event is dropped (the x86 board's way);
//  - pointer events via Set(type, x, y, z = 0) + SetPointerNumber(0) (Z and the pointer number explicit);
//  - the tablet's range from VIRTIO_INPUT_CFG_ABS_INFO, the screen size from the display (am_display.cpp, the values
//    its EDisplayHalScreenInfo reports) -- nothing hard-coded;
//  - keys: Linux codes 1..88 through Syborg's PC set-1 KConvertCode (cut out of syborg_keyboard.h at build time,
//    ekern_census_lp64.sh), the extended rows here, F9 = EStdKeyDevice2 (short power press), F10 =
//    EStdKeyApplication0 (Menu); no driver repeat (value 2 ignored: WSERV repeats);
//  - HAL: the mouse group (1 button, area = the screen) as x86/virt, plus the keyboard group (EKeyboard_Full);
//  - every one of the 32 slots scanned, device id 18, keyboard vs tablet by VIRTIO_INPUT_CFG_EV_BITS (EV_ABS).
// Replaces the am_comm.cpp serial-keys stand-in (plan L9).
// Provenance: basis: src/phorepoc-arm/virt/input/virtinput.cpp (ours); the virtio 1.0 spec (legacy MMIO, the input
// device's config space, OASIS); Linux input-event-codes.h numbers (as data); syborg_keyboard.h's table (EPL-1.0,
// 2010 baseline, extracted at build time). derived: adapted (our own). not-read: n/a.
#include <kernel/kern_priv.h>
#include <e32keys.h>
#include <e32hal.h>
#include <assp.h>	// Interrupt, TIsr
#include <mmboot.h>	// KPrimaryIOBase

static const TUint8 KConvertCode[] =
#include "virt_kbdtable.inc"
;

void Arm64ScreenSize(TInt& aWidth, TInt& aHeight);	// am_display.cpp

const TLinAddr KHwBaseVirtio = KPrimaryIOBase + 0x0A000000u;	// QEMU virt: virtio-mmio transports (aboot maps 16 KB)
const TInt EIntVirtio0 = 48;								// transport n = SPI 16 + n = INTID 48 + n

// ---------------------------------------------------------------------------------------------- the transport
const TUint KVmMagic = 0x000, KVmVersion = 0x004, KVmDeviceId = 0x008, KVmGuestFeatures = 0x020,
			KVmGuestPageSize = 0x028, KVmQueueSel = 0x030, KVmQueueNumMax = 0x034, KVmQueueNum = 0x038,
			KVmQueueAlign = 0x03c, KVmQueuePfn = 0x040, KVmQueueNotify = 0x050, KVmInterruptStatus = 0x060,
			KVmInterruptAck = 0x064, KVmStatus = 0x070, KVmConfig = 0x100;
const TUint32 KVirtioMagic = 0x74726976;	// "virt"
const TUint32 KVirtioDeviceInput = 18;
const TUint KStatusAck = 1, KStatusDriver = 2, KStatusDriverOk = 4;
const TInt KTransports = 32, KTransportSize = 0x200;
const TInt KQueueSize = 16;
const TUint KPage = 0x1000;
const TUint16 KDescFlagWrite = 2;
// virtio_input_config: select, subsel, size, reserved[5], then the union
const TUint KCfgSelect = 0, KCfgSubsel = 1, KCfgSize = 2, KCfgUnion = 8;
const TUint8 KCfgAbsInfo = 0x12, KCfgEvBits = 0x11;

struct SVirtqDesc { TUint32 iAddrLo; TUint32 iAddrHi; TUint32 iLen; TUint16 iFlags; TUint16 iNext; };
struct SVirtqUsedElem { TUint32 iId; TUint32 iLen; };
struct SInputEvent { TUint16 iType; TUint16 iCode; TUint32 iValue; };

// page 0 = descriptors (16 x 16 B) + the available ring; page 1 = the used ring; page 2 = the 16 event buffers
class TVirtioInputQueue
	{
public:
	TInt Find(TInt aFrom);					// the next input transport at or after aFrom -> its index
	TInt Setup(TIsr aIsr, TAny* aPtr);		// queue + interrupt + DRIVER_OK
	TUint8 Cfg8(TUint8 aSelect, TUint8 aSubsel, TUint aOffset, TUint8& aSize);
	TUint32 Cfg32(TUint aOffset) { return Reg8(KVmConfig + KCfgUnion + aOffset) | (Reg8(KVmConfig + KCfgUnion + aOffset + 1) << 8)
		| (Reg8(KVmConfig + KCfgUnion + aOffset + 2) << 16) | ((TUint32)Reg8(KVmConfig + KCfgUnion + aOffset + 3) << 24); }
	void Ack() { Reg(KVmInterruptAck) = Reg(KVmInterruptStatus); }
	TBool Peek(TInt& aId);					// the oldest used buffer, not yet taken
	void Take(TInt aId);					// consumed: back to the device
	void Notify() { Reg(KVmQueueNotify) = 0; }
	volatile SInputEvent& Event(TInt aId) { return iEvents[aId]; }
	TInt Index() const { return iIndex; }
private:
	void Post(TInt aDesc);
	inline volatile TUint32& Reg(TUint aOffset) { return *(volatile TUint32*)(iBase + aOffset); }
	inline TUint8 Reg8(TUint aOffset) { return *(volatile TUint8*)(iBase + aOffset); }
	inline void SetReg8(TUint aOffset, TUint8 aV) { *(volatile TUint8*)(iBase + aOffset) = aV; }
private:
	TLinAddr iBase;
	TInt iIndex;
	DPlatChunkHw* iChunk;
	TPhysAddr iPhys;
	volatile SVirtqDesc* iDesc;
	volatile TUint16* iAvail;		// flags, idx, ring[16]
	volatile TUint16* iUsedHdr;		// flags, idx
	volatile SVirtqUsedElem* iUsed;
	volatile SInputEvent* iEvents;
	TUint16 iLastUsed;
	};

TInt TVirtioInputQueue::Find(TInt aFrom)
	{
	for (TInt n = aFrom; n < KTransports; n++)
		{
		TLinAddr b = KHwBaseVirtio + n * KTransportSize;
		if (*(volatile TUint32*)(b + KVmMagic) == KVirtioMagic && *(volatile TUint32*)(b + KVmVersion) == 1
			&& *(volatile TUint32*)(b + KVmDeviceId) == KVirtioDeviceInput)
			{
			iBase = b;
			iIndex = n;
			return n;
			}
		}
	return KErrNotFound;
	}

TUint8 TVirtioInputQueue::Cfg8(TUint8 aSelect, TUint8 aSubsel, TUint aOffset, TUint8& aSize)
	{
	SetReg8(KVmConfig + KCfgSelect, aSelect);
	SetReg8(KVmConfig + KCfgSubsel, aSubsel);
	aSize = Reg8(KVmConfig + KCfgSize);
	return aOffset < aSize ? Reg8(KVmConfig + KCfgUnion + aOffset) : 0;
	}

TInt TVirtioInputQueue::Setup(TIsr aIsr, TAny* aPtr)
	{
	TInt r = Epoc::AllocPhysicalRam(3 * KPage, iPhys, 12);
	if (r != KErrNone)
		return r;
	r = DPlatChunkHw::New(iChunk, iPhys, 3 * KPage, EMapAttrSupRw | EMapAttrFullyBlocking);
	if (r != KErrNone)
		return r;
	TLinAddr lin = iChunk->LinearAddress();
	memclr((TAny*)lin, 3 * KPage);
	iDesc = (volatile SVirtqDesc*)lin;
	iAvail = (volatile TUint16*)(lin + KQueueSize * sizeof(SVirtqDesc));
	iUsedHdr = (volatile TUint16*)(lin + KPage);
	iUsed = (volatile SVirtqUsedElem*)(lin + KPage + 4);
	iEvents = (volatile SInputEvent*)(lin + 2 * KPage);
	Reg(KVmStatus) = 0;
	Reg(KVmStatus) = KStatusAck;
	Reg(KVmStatus) = KStatusAck | KStatusDriver;
	Reg(KVmGuestFeatures) = 0;
	Reg(KVmGuestPageSize) = KPage;
	Reg(KVmQueueSel) = 0;
	if (Reg(KVmQueueNumMax) < (TUint)KQueueSize)
		return KErrNotSupported;
	Reg(KVmQueueNum) = KQueueSize;
	Reg(KVmQueueAlign) = KPage;
	Reg(KVmQueuePfn) = (TUint32)(iPhys / KPage);
	for (TInt i = 0; i < KQueueSize; i++)
		{
		const TUint64 a = (TUint64)iPhys + 2 * KPage + i * sizeof(SInputEvent);	// LP64: RAM above 4 GB
		iDesc[i].iAddrLo = (TUint32)a;
		iDesc[i].iAddrHi = (TUint32)(a >> 32);
		iDesc[i].iLen = sizeof(SInputEvent);
		iDesc[i].iFlags = KDescFlagWrite;
		iDesc[i].iNext = 0;
		Post(i);
		}
	const TInt irq = EIntVirtio0 + iIndex;
	r = Interrupt::Bind(irq, aIsr, aPtr);
	if (r == KErrNone)
		r = Interrupt::Enable(irq);
	Reg(KVmStatus) = KStatusAck | KStatusDriver | KStatusDriverOk;
	Notify();
	return r;
	}

void TVirtioInputQueue::Post(TInt aDesc)
	{
	TUint16 idx = iAvail[1];
	iAvail[2 + idx % KQueueSize] = (TUint16)aDesc;
	__e32_memory_barrier();
	iAvail[1] = (TUint16)(idx + 1);
	}

TBool TVirtioInputQueue::Peek(TInt& aId)
	{
	__e32_memory_barrier();
	if (iLastUsed == iUsedHdr[1])
		return EFalse;
	aId = iUsed[iLastUsed % KQueueSize].iId;
	return ETrue;
	}

void TVirtioInputQueue::Take(TInt aId)
	{
	iLastUsed++;
	Post(aId);
	}

// ---------------------------------------------------------------------------------------------- the events
const TUint16 KEvSyn = 0, KEvKey = 1, KEvAbs = 3;
const TUint16 KAbsX = 0, KAbsY = 1, KBtnLeft = 0x110, KBtnTouch = 0x14a;

class DVirtInput : public DBase
	{
public:
	DVirtInput();
	TInt Create(TInt aFrom);
	static void Isr(TAny* aPtr);
	static void EventDfc(TAny* aPtr);
	static void RetryTick(TAny* aPtr);
private:
	TInt Handle(volatile SInputEvent& aE);	// KErrOverflow = keep the buffer, retry later
	TInt Key(TUint aCode, TBool aDown);
	TInt Pointer(TRawEvent::TType aType);
	void ReadRange(TUint8 aAxis, TInt& aMin, TInt& aMax);
private:
	TVirtioInputQueue iQ;
	TBool iTablet;
	TInt iMinX, iMaxX, iMinY, iMaxY;	// the tablet's ABS range (VIRTIO_INPUT_CFG_ABS_INFO)
	TInt iX, iY;					// the last position, in pixels
	TBool iDown, iMoved;
	TDfc iDfc;
	NTimer iRetry;
	};

DVirtInput::DVirtInput()
	: iDfc(EventDfc, this, Kern::DfcQue0(), 1), iRetry(RetryTick, this)
	{
	}

void DVirtInput::ReadRange(TUint8 aAxis, TInt& aMin, TInt& aMax)
	{
	TUint8 size;
	iQ.Cfg8(KCfgAbsInfo, aAxis, 0, size);
	if (size >= 8)
		{
		aMin = (TInt)iQ.Cfg32(0);
		aMax = (TInt)iQ.Cfg32(4);
		}
	if (aMax <= aMin)
		{
		aMin = 0;
		aMax = 0x7fff;		// QEMU virtio-tablet's documented range, if the config does not answer
		}
	}

TInt DVirtInput::Create(TInt aFrom)
	{
	TInt n = iQ.Find(aFrom);
	if (n < 0)
		return n;
	TUint8 size;
	iQ.Cfg8(KCfgEvBits, (TUint8)KEvAbs, 0, size);
	iTablet = size > 0;			// an EV_ABS bitmap = the tablet; none = the keyboard
	if (iTablet)
		{
		ReadRange((TUint8)KAbsX, iMinX, iMaxX);
		ReadRange((TUint8)KAbsY, iMinY, iMaxY);
		}
	TInt r = iQ.Setup(Isr, this);
	Kern::Printf("[virtinput] %s on virtio-mmio transport %d (INTID %d): %d", iTablet ? "tablet" : "keyboard", n,
		EIntVirtio0 + n, r);
	if (iTablet)
		Kern::Printf("[virtinput] tablet range x %d..%d y %d..%d", iMinX, iMaxX, iMinY, iMaxY);
	return r == KErrNone ? n : r;
	}

void DVirtInput::Isr(TAny* aPtr)
	{
	DVirtInput& d = *(DVirtInput*)aPtr;
	d.iQ.Ack();
	d.iDfc.Add();
	}

void DVirtInput::RetryTick(TAny* aPtr)
	{
	((DVirtInput*)aPtr)->iDfc.Add();
	}

void DVirtInput::EventDfc(TAny* aPtr)
	{
	DVirtInput& d = *(DVirtInput*)aPtr;
	TBool returned = EFalse;
	TInt id;
	while (d.iQ.Peek(id))
		{
		if (d.Handle(d.iQ.Event(id)) == KErrOverflow)
			{
			d.iRetry.OneShot(10, ETrue);	// the event queue is full: keep this buffer, try again in 10 ms
			break;
			}
		d.iQ.Take(id);
		returned = ETrue;
		}
	if (returned)
		d.iQ.Notify();
	}

TInt DVirtInput::Handle(volatile SInputEvent& aE)
	{
	const TUint16 type = aE.iType, code = aE.iCode;
	const TUint32 value = aE.iValue;
	if (type == KEvKey && (code == KBtnLeft || code == KBtnTouch) && value <= 1)
		{
		const TBool down = value == 1;		// the tablet's button = the finger on the touch screen
		TInt r = Pointer(down ? TRawEvent::EButton1Down : TRawEvent::EButton1Up);
		if (r == KErrNone)
			iDown = down;
		return r;
		}
	if (type == KEvKey && value <= 1)		// 1 = press, 0 = release (2 = autorepeat: WSERV repeats itself)
		return Key(code, value == 1);
	if (type == KEvAbs && (code == KAbsX || code == KAbsY))
		{
		TInt w, h;
		Arm64ScreenSize(w, h);
		const TInt lo = code == KAbsX ? iMinX : iMinY, hi = code == KAbsX ? iMaxX : iMaxY;
		const TInt span = code == KAbsX ? w : h;
		TInt v = (TInt)(((TInt64)((TInt)value - lo) * (span - 1) + (hi - lo) / 2) / (hi - lo));
		if (v < 0) v = 0;
		if (v > span - 1) v = span - 1;
		if (code == KAbsX) iX = v; else iY = v;
		iMoved = ETrue;
		return KErrNone;
		}
	if (type == KEvSyn && iMoved)			// a drag; a hover (no finger) is not a touch-screen event
		{
		if (iDown)
			{
			TInt r = Pointer(TRawEvent::EPointerMove);
			if (r != KErrNone)
				return r;
			}
		iMoved = EFalse;
		}
	return KErrNone;
	}

TInt DVirtInput::Key(TUint aCode, TBool aDown)
	{
	TInt std = EStdKeyNull;
	switch (aCode)
		{
		case 96: std = EStdKeyEnter; break;			// keypad Enter
		case 102: std = EStdKeyHome; break;
		case 103: std = EStdKeyUpArrow; break;
		case 104: std = EStdKeyPageUp; break;
		case 105: std = EStdKeyLeftArrow; break;
		case 106: std = EStdKeyRightArrow; break;
		case 107: std = EStdKeyEnd; break;
		case 108: std = EStdKeyDownArrow; break;
		case 109: std = EStdKeyPageDown; break;
		case 110: std = EStdKeyInsert; break;
		case 111: std = EStdKeyDelete; break;
		case 97: std = EStdKeyRightCtrl; break;
		case 100: std = EStdKeyRightAlt; break;
		default:
			if (aCode < sizeof(KConvertCode))
				std = KConvertCode[aCode];
			break;
		}
	if (std == EStdKeyF9)
		std = EStdKeyDevice2;			// the phone's power key, a short press
	else if (std == EStdKeyF10)
		std = EStdKeyApplication0;		// the Menu key
	if (std == EStdKeyNull)
		return KErrNone;
	TRawEvent ev;
	ev.Set(aDown ? TRawEvent::EKeyDown : TRawEvent::EKeyUp, std);
	TInt r = Kern::AddEvent(ev);
	if (r == KErrNone)
		Kern::Printf("[virtinput] key 0x%x %s", std, aDown ? "down" : "up");
	return r;
	}

TInt DVirtInput::Pointer(TRawEvent::TType aType)
	{
	TRawEvent ev;
	ev.Set(aType, iX, iY, 0);		// Z = 0 explicitly
	ev.SetPointerNumber(0);			// and the pointer number (WSERV drops an event with a bad one)
	TInt r = Kern::AddEvent(ev);
	if (r == KErrNone && aType != TRawEvent::EPointerMove)
		Kern::Printf("[virtinput] pointer %s at %d,%d", aType == TRawEvent::EButton1Down ? "down" : "up", iX, iY);
	return r;
	}

// ---------------------------------------------------------------------------------------------- the HAL groups
// the mouse group, as the x86 board's (xk_keyboard.cpp): EMouseHalMouseInfo makes UserHal::MachineInfo report a
// pointer device (EXYInputMouse), without which WSERV ignores the tablet's events
static TInt MouseHal(TAny*, TInt aFunction, TAny* a1, TAny*)
	{
	switch (aFunction)
		{
	case EMouseHalMouseInfo:
		{
		TInt w, h;
		Arm64ScreenSize(w, h);
		TPckgBuf<TMouseInfoV01> v;
		v().iMouseButtons = 1;
		v().iOffsetToDisplay.iX = 0;
		v().iOffsetToDisplay.iY = 0;
		v().iMouseAreaSize.iWidth = w;
		v().iMouseAreaSize.iHeight = h;
		Kern::InfoCopy(*(TDes8*)a1, v);
		return KErrNone;
		}
	case EMouseHalMouseState:
		{
		TBool on = ETrue;
		kumemput32(a1, &on, sizeof(TBool));
		return KErrNone;
		}
	case EMouseHalSetMouseState:
		return KErrNone;
	default:
		return KErrNotSupported;
		}
	}

static TInt KeyboardHal(TAny*, TInt aFunction, TAny* a1, TAny*)
	{
	switch (aFunction)
		{
	case EKeyboardHalKeyboardInfo:
		{
		TPckgBuf<TKeyboardInfoV01> v;
		v().iDeviceKeys = 0;
		v().iAppsKeys = 0;
		v().iKeyboardType = EKeyboard_Full;
		Kern::InfoCopy(*(TDes8*)a1, v);
		return KErrNone;
		}
	case EKeyboardHalKeyboardState:
		{
		TBool on = ETrue;
		kumemput32(a1, &on, sizeof(TBool));
		return KErrNone;
		}
	case EKeyboardHalSetKeyboardState:
		return KErrNone;
	default:
		return KErrNotSupported;
		}
	}

void Arm64StartInput()		// from am_media.cpp, after the drivers are installed
	{
	TInt r = Kern::AddHalEntry(EHalGroupMouse, MouseHal, NULL);
	TInt k = Kern::AddHalEntry(EHalGroupKeyboard, KeyboardHal, NULL);
	if (r != KErrNone || k != KErrNone)
		Kern::Printf("[virtinput] HAL: mouse %d keyboard %d", r, k);
	TInt devices = 0;
	for (TInt from = 0; from < KTransports; )
		{
		DVirtInput* d = new DVirtInput;
		TInt n = d ? d->Create(from) : KErrNoMemory;
		if (n < 0)
			{
			delete d;
			break;
			}
		++devices;
		from = n + 1;
		}
	Kern::Printf("[virtinput] %d virtio-input device(s)", devices);
	}
