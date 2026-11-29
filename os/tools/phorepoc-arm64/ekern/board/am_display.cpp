// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// am_display.cpp -- plan L9: the AArch64 LP64 board's display: QEMU's `ramfb` (-device ramfb) as a linear XRGB8888
// framebuffer in guest RAM, programmed once through the fw_cfg file "etc/ramfb" (fw_cfg DMA), and the display HAL
// (EHalGroupDisplay) the user side reads: UserSvr::ScreenInfo, HAL EDisplayMode/EDisplayMemoryAddress, the generic
// screen driver of the 2010 EDISP (drivers/edisp/epoc/generic: CScreenDriverTemplate draws the text console into
// the framebuffer) and SCDV/WSERV later.
// The ramfb programming is the 32-bit virt port's (src/phorepoc-arm/virt/ramfb/virtfb.cpp, ours) with a 64-bit
// framebuffer address; the HAL is the shape of the x86 board's xk_display.cpp (ours) with one mode (32 bpp).
// Provenance: basis: QEMU docs/specs/fw_cfg.rst + hw/display/ramfb.c (the RAMFBCfg layout), the EHalGroupDisplay
// contract (e32hal.h / videodriver.h, EPL-1.0); our virtfb.cpp and xk_display.cpp. derived: our own. not-read: n/a.
#include <kernel/kern_priv.h>
#include <videodriver.h>
#include <mmboot.h>

#ifndef AM_FB_W
#define AM_FB_W 640
#endif
#ifndef AM_FB_H
#define AM_FB_H 480
#endif

static const TLinAddr KFwCfg = KPrimaryIOBase + 0x09020000u;	// QEMU virt fw_cfg (MMIO); aboot maps the page
const TUint KFwCfgData = 0, KFwCfgSelector = 8, KFwCfgDmaHi = 16, KFwCfgDmaLo = 20;
const TUint KFwCfgFileDir = 0x19;
const TUint KFwCfgDmaError = 1, KFwCfgDmaSelect = 0x08, KFwCfgDmaWrite = 0x10;
const TUint32 KDrmFormatXrgb8888 = 0x34325258;	// 'XR24' = EColor16MU

static inline TUint32 Be32(TUint32 a) { return __builtin_bswap32(a); }

struct TRamfbPage			// one physical page: the fw_cfg DMA descriptor + the RAMFBCfg, both big endian
	{
	TUint32 iControl, iLength, iAddressHi, iAddressLo;
	TUint32 iFbAddrHi, iFbAddrLo, iFourcc, iFlags, iWidth, iHeight, iStride;
	};

static DPlatChunkHw* TheFbChunk;
static TPhysAddr TheFbPhys;
static TInt TheDisplayState = 1;
static TInt TheFbBytes;					// the framebuffer's size (EDisplayHalGetDisplayMemoryHandle commits a chunk over it)
static DMutex* TheMemMutex;				// serialises the first EDisplayHalGetDisplayMemoryHandle calls
static TInt DisplayMemoryHandle(TAny* a1);
TBool Arm64DisplayInUse;		// a user-side client has called the display HAL

// the screen size the display HAL reports (EDisplayHalScreenInfo), for the input driver (am_input.cpp: the tablet's
// range scaled to the screen, the mouse HAL's area)
void Arm64ScreenSize(TInt& aWidth, TInt& aHeight) { aWidth = AM_FB_W; aHeight = AM_FB_H; }

static volatile TUint8& Fw8(TUint aOffset) { return *(volatile TUint8*)(KFwCfg + aOffset); }
static volatile TUint32& Fw32(TUint aOffset) { return *(volatile TUint32*)(KFwCfg + aOffset); }

// the fw_cfg file directory: a big-endian count, then 64-byte entries { be32 size; be16 select; be16 reserved; name[56] }
static TInt RamfbSelector()
	{
	*(volatile TUint16*)(KFwCfg + KFwCfgSelector) = (TUint16)((KFwCfgFileDir >> 8) | (KFwCfgFileDir << 8));
	TUint32 count = 0;
	for (TInt i = 0; i < 4; i++)
		count = (count << 8) | Fw8(KFwCfgData);
	for (TUint32 n = 0; n < count && n < 256; n++)
		{
		TUint8 e[64];
		for (TInt i = 0; i < 64; i++)
			e[i] = Fw8(KFwCfgData);
		const char* name = (const char*)e + 8;
		const char want[] = "etc/ramfb";
		TInt k = 0;
		while (want[k] && name[k] == want[k])
			k++;
		if (!want[k] && !name[k])
			return (e[4] << 8) | e[5];
		}
	return KErrNotFound;
	}

static TInt ModeInfo(TInt aMode, TVideoInfoV01& a)
	{
	const TBool flipped = (TUint32)aMode & 0x80000000u;
	aMode = (TInt)((TUint32)aMode & 0x7fffffffu);
	if (aMode != 0 || !TheFbChunk)
		return KErrArgument;
	memclr(&a, sizeof(a));
	a.iIsPixelOrderRGB = ETrue;
	a.iIsPixelOrderLandscape = ETrue;
	a.iDisplayMode = 0;
	a.iSizeInPixels.iWidth = AM_FB_W;
	a.iSizeInPixels.iHeight = AM_FB_H;
	a.iIsPalettized = EFalse;
	a.iBitsPerPixel = 32;
	a.iVideoAddress = TheFbChunk->LinearAddress();
	a.iOffsetBetweenLines = AM_FB_W * 4;
	a.iSizeInTwips.iWidth = AM_FB_W * 15;		// 96 dpi
	a.iSizeInTwips.iHeight = AM_FB_H * 15;
	if (flipped)
		{
		TInt w = a.iSizeInPixels.iWidth; a.iSizeInPixels.iWidth = a.iSizeInPixels.iHeight; a.iSizeInPixels.iHeight = w;
		w = a.iSizeInTwips.iWidth; a.iSizeInTwips.iWidth = a.iSizeInTwips.iHeight; a.iSizeInTwips.iHeight = w;
		a.iOffsetBetweenLines = AM_FB_H * 4;
		}
	return KErrNone;
	}

static TInt DisplayHal(TAny*, TInt aFunction, TAny* a1, TAny* a2)
	{
	TInt zero = 0, one = 1;
	Arm64DisplayInUse = ETrue;
	switch (aFunction)
		{
	case EDisplayHalScreenInfo:
		{
		TPckgBuf<TScreenInfoV01> v;
		v().iWindowHandleValid = EFalse;
		v().iWindowHandle = NULL;
		v().iScreenAddressValid = TheFbChunk != NULL;
		v().iScreenAddress = TheFbChunk ? (TAny*)TheFbChunk->LinearAddress() : NULL;
		v().iScreenSize.iWidth = AM_FB_W;
		v().iScreenSize.iHeight = AM_FB_H;
		Kern::InfoCopy(*(TDes8*)a1, v);
		return KErrNone;
		}
	case EDisplayHalMode:
		kumemput32(a1, &zero, sizeof(zero));
		return KErrNone;
	case EDisplayHalModeCount:
		kumemput32(a1, &one, sizeof(one));
		return KErrNone;
	case EDisplayHalSetMode:
		return (TIntPtr)a1 == 0 ? KErrNone : KErrArgument;
	case EDisplayHalColors:
		{
		TInt n = 1 << 24;
		kumemput32(a1, &n, sizeof(n));
		return KErrNone;
		}
	case EDisplayHalState:
		kumemput32(a1, &TheDisplayState, sizeof(TheDisplayState));
		return KErrNone;
	case EDisplayHalSetState:
		TheDisplayState = a1 ? 1 : 0;
		return KErrNone;
	case EDisplayHalBacklightOn:
		kumemput32(a1, &one, sizeof(one));
		return KErrNone;
	case EDisplayHalSetBacklightOn:
	case EDisplayHalGetDisplayMemoryHandle:
		return DisplayMemoryHandle(a1);
	case EDisplayHalWsRegisterSwitchOnScreenHandling:
	case EDisplayHalWsSwitchOnScreen:
		return KErrNone;
	case EDisplayHalCurrentModeInfo:
	case EDisplayHalSpecifiedModeInfo:
		{
		TInt mode = 0;
		if (aFunction == EDisplayHalSpecifiedModeInfo)
			{
			kumemget32(&mode, a1, sizeof(mode));
			a1 = a2;
			}
		TPckgBuf<TVideoInfoV01> v;
		TInt r = ModeInfo(mode, v());
		if (r == KErrNone)
			Kern::InfoCopy(*(TDes8*)a1, v);
		return r;
		}
	default:
		return KErrNotSupported;
		}
	}

// EDisplayHalGetDisplayMemoryHandle (NGA step 1, the x86 port's xk_display.cpp DisplayMemoryHandle): the NGA stack
// (openwfsupport's surface stream, the GCE screen driver's direct screen access, the composition back end) wants an
// RChunk over the screen pixels. The ramfb framebuffer is a DPlatChunkHw, which has no DChunk to hand out, so a shared
// kernel chunk is committed over the SAME physical pages with the same attributes: what is written through it is what
// QEMU scans out, with no second copy. One chunk for the life of the boot, made by the first call; each call opens a
// handle for the caller's process (to a1).
static DChunk* TheMemChunk;
static TInt DisplayMemoryHandle(TAny* a1)
	{
	if (!TheFbChunk || !TheMemMutex)
		return KErrNotSupported;
	NKern::ThreadEnterCS();
	TInt r = KErrNone;
	Kern::MutexWait(*TheMemMutex);
	if (!TheMemChunk)
		{
		TChunkCreateInfo info;
		info.iType = TChunkCreateInfo::ESharedKernelMultiple;
		info.iMaxSize = TheFbBytes;
		info.iMapAttr = (TUint)EMapAttrBufferedNC;	// as the framebuffer's own mapping
		info.iOwnsMemory = EFalse;					// the pages stay the framebuffer's
		info.iDestroyedDfc = NULL;
		DChunk* c = NULL;
		TLinAddr lin;
		TUint32 attr;
		r = Kern::ChunkCreate(info, c, lin, attr);
		if (r == KErrNone)
			{
			r = Kern::ChunkCommitPhysical(c, 0, TheFbBytes, TheFbPhys);
			if (r != KErrNone)
				Kern::ChunkClose(c);
			else
				{
				TheMemChunk = c;
				Kern::Printf("[display] memory handle: a chunk over the ramfb framebuffer, %d bytes", TheFbBytes);
				}
			}
		if (r != KErrNone)
			Kern::Printf("[display] memory handle: chunk over the ramfb framebuffer FAILED %d", r);
		}
	if (r == KErrNone && a1)		// a1 == NULL: the boot's own call (Arm64StartDisplay), the chunk only
		{
		const TInt h = Kern::MakeHandleAndOpen(NULL, TheMemChunk);
		if (h < 0)
			r = h;
		else
			kumemput32(a1, &h, sizeof(h));
		}
	Kern::MutexSignal(*TheMemMutex);
	NKern::ThreadLeaveCS();
	return r;
	}

// called once from the ExStart extension entry (am_media.cpp), in a thread context
void Arm64StartDisplay()
	{
	const TInt size = Kern::RoundToPageSize(AM_FB_W * AM_FB_H * 4);
	NKern::ThreadEnterCS();
	TInt r = Epoc::AllocPhysicalRam(size, TheFbPhys);
	if (r == KErrNone)
		r = DPlatChunkHw::New(TheFbChunk, TheFbPhys, size, EMapAttrUserRw | EMapAttrBufferedNC);
	TheFbBytes = size;
	if (r == KErrNone)
		{
		_LIT(KMemMutexName, "DisplayMem");
		r = Kern::MutexCreate(TheMemMutex, KMemMutexName, KMutexOrdGeneral0);
		}
	TPhysAddr pagePhys = 0;
	DPlatChunkHw* page = NULL;
	if (r == KErrNone)
		r = Epoc::AllocPhysicalRam(Kern::RoundToPageSize(1), pagePhys);
	if (r == KErrNone)
		r = DPlatChunkHw::New(page, pagePhys, Kern::RoundToPageSize(1), EMapAttrSupRw | EMapAttrFullyBlocking);
	NKern::ThreadLeaveCS();
	if (r != KErrNone)
		{
		Kern::Printf("[display] no framebuffer: %d", r);
		TheFbChunk = NULL;
		return;
		}
	memclr((TAny*)TheFbChunk->LinearAddress(), size);
	const TInt sel = RamfbSelector();
	if (sel < 0)
		Kern::Printf("[display] no fw_cfg etc/ramfb (QEMU without -device ramfb): framebuffer in RAM only");
	else
		{
		volatile TRamfbPage& p = *(volatile TRamfbPage*)page->LinearAddress();
		p.iFbAddrHi = Be32((TUint32)((TUint64)TheFbPhys >> 32));
		p.iFbAddrLo = Be32((TUint32)TheFbPhys);
		p.iFourcc = Be32(KDrmFormatXrgb8888);
		p.iFlags = 0;
		p.iWidth = Be32(AM_FB_W);
		p.iHeight = Be32(AM_FB_H);
		p.iStride = Be32(AM_FB_W * 4);
		p.iControl = Be32((sel << 16) | KFwCfgDmaSelect | KFwCfgDmaWrite);
		p.iLength = Be32(28);
		const TUint64 cfg = (TUint64)pagePhys + _FOFF(TRamfbPage, iFbAddrHi);
		p.iAddressHi = Be32((TUint32)(cfg >> 32));
		p.iAddressLo = Be32((TUint32)cfg);
		__asm__ __volatile__("dsb sy" : : : "memory");
		Fw32(KFwCfgDmaHi) = Be32((TUint32)((TUint64)pagePhys >> 32));
		Fw32(KFwCfgDmaLo) = Be32((TUint32)pagePhys);		// starts the transfer (synchronous in QEMU)
		const TUint32 control = Be32(p.iControl);
		Kern::Printf("[display] ramfb %dx%d XRGB8888 @ PA %lx (fw_cfg selector %d) -> %s", AM_FB_W, AM_FB_H,
					 (TUint64)TheFbPhys, sel, control & KFwCfgDmaError ? "DMA ERROR" : (control ? "pending" : "ok"));
		}
	r = Kern::AddHalEntry(EHalGroupDisplay, DisplayHal, NULL);
	Kern::Printf("[display] framebuffer lin %lx, AddHalEntry(EHalGroupDisplay) -> %d",
				 (TUint64)TheFbChunk->LinearAddress(), r);
	// round 40: make the NGA memory chunk now (the non-NGA WSERV never asks), so the boot log proves the commit over the
	// ramfb pages; a later EDisplayHalGetDisplayMemoryHandle only opens a handle on it
	r = DisplayMemoryHandle(NULL);
	}
