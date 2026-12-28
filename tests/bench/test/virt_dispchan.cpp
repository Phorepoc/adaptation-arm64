// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0
// virt_dispchan.cpp -- the RDisplayChannel PDD of the emulator board (test/ui_boot.sh), so that the phone's unmodified
// ROM finds the driver its composition output opens ("display0"). A post copies the composed buffer to the ramfb
// framebuffer of board/am_display.cpp on a 16 ms timer, one post pending and one queued.
// Basis: the PDD contract from <drivers/display.h>.
#include <drivers/display.h>
#include <kernel/kern_priv.h>

const TInt KVirtDfcPriority = 7;
void Arm64ScreenSize(TInt& aWidth, TInt& aHeight);	// am_display.cpp
DLogicalDevice* CreateLogicalDevice_disp();			// kernel-lp64 drivers/display/display.cpp

static TDfcQue* TheDispQ;
static TPhysAddr TheCompPhys;						// KDisplayCBMax buffers, kept for the life of the boot
static TUint8* TheScreen;							// the framebuffer's kernel address
static TInt TheW, TheH, TheBufSize;

class DDisplayPddVirt : public DDisplayPdd
	{
public:
	DDisplayPddVirt();
	~DDisplayPddVirt();
	virtual TInt SetLegacyMode() { return KErrNone; }
	virtual TInt SetGceMode() { return PostCompositionBuffer(&iLdd->iCompositionBuffer[0]); }
	virtual TInt SetRotation(RDisplayChannel::TDisplayRotation aRotation);
	virtual TInt PostUserBuffer(TBufferNode* aNode) { Post(aNode); return KErrNone; }
	virtual TInt PostCompositionBuffer(TBufferNode* aNode) { aNode->iFree = EFalse; Post(aNode); return KErrNone; }
	virtual TInt PostLegacyBuffer() { return KErrNone; }
	virtual TInt CloseMsg();
	virtual TInt CreateChannelSetup(TInt aUnit);
	virtual TBool PostPending() { return iPending != NULL; }
	virtual TDfcQue* DfcQ(TInt) { return TheDispQ; }
private:
	void Release(TBufferNode* aNode, TInt aReason);
	void Post(TBufferNode* aNode);
	static void FrameFn(TAny* aSelf);
	static void TimerFn(TAny* aSelf) { ((DDisplayPddVirt*)aSelf)->iFrame.Add(); }
private:
	TBufferNode* iPending;
	TBufferNode* iQueued;
	TBufferNode* iActive;
	DChunk* iChunk;
	TDfc iFrame;
	NTimer iTimer;
	};

DDisplayPddVirt::DDisplayPddVirt()
	: iPending(NULL), iQueued(NULL), iActive(NULL), iChunk(NULL), iFrame(&FrameFn, this, KVirtDfcPriority), iTimer(TimerFn, this)
	{
	}

DDisplayPddVirt::~DDisplayPddVirt()
	{
	iTimer.Cancel();
	iFrame.Cancel();
	if (iChunk)
		Kern::ChunkClose(iChunk);
	}

void DDisplayPddVirt::Release(TBufferNode* aNode, TInt aReason)
	{
	aNode->iState = EBufferFree;
	if (aNode->iType == EBufferTypeUser)
		RequestComplete(RDisplayChannel::EReqPostUserBuffer, aReason);
	else
		aNode->iFree = ETrue;
	}

void DDisplayPddVirt::Post(TBufferNode* aNode)
	{
	aNode->iState = EBufferPending;
	if (!iPending)
		{
		iPending = aNode;
		iTimer.OneShot(NKern::TimerTicks(16));
		return;
		}
	if (iQueued && iQueued != aNode)
		Release(iQueued, KErrCancel);
	iQueued = aNode;
	}

TInt DDisplayPddVirt::SetRotation(RDisplayChannel::TDisplayRotation aRotation)
	{
	if (!(aRotation & iLdd->iDisplayInfo.iAvailableRotations))
		return KErrNotSupported;
	iLdd->iCurrentRotation = aRotation;
	return KErrNone;
	}

TInt DDisplayPddVirt::CloseMsg()
	{
	iTimer.Cancel();
	iFrame.Cancel();
	iPending = iQueued = iActive = NULL;
	return KErrNone;
	}

TInt DDisplayPddVirt::CreateChannelSetup(TInt aUnit)
	{
	iLdd->iUnit = aUnit;
	RDisplayChannel::TDisplayInfo& d = iLdd->iDisplayInfo;
	d.iAvailableRotations = RDisplayChannel::ERotationNormal | RDisplayChannel::ERotation90CW | RDisplayChannel::ERotation270CW;
	d.iNormal.iWidth = TheW;
	d.iNormal.iHeight = TheH;
	d.iNormal.iOffsetBetweenLines = TheW * 4;
	d.iFlipped.iWidth = TheH;
	d.iFlipped.iHeight = TheW;
	d.iFlipped.iOffsetBetweenLines = TheH * 4;
	d.iNumCompositionBuffers = KDisplayCBMax;
	d.iBitsPerPixel = 32;
	d.iRefreshRateHz = 60;
	d.iPixelFormat = EUidPixelFormatXRGB_8888;
	iLdd->iCurrentRotation = RDisplayChannel::ERotationNormal;
	TChunkCreateInfo info;
	info.iType = TChunkCreateInfo::ESharedKernelMultiple;
	info.iMaxSize = KDisplayCBMax * TheBufSize;
	info.iMapAttr = EMapAttrCachedMax;
	info.iOwnsMemory = EFalse;
	info.iDestroyedDfc = NULL;
	DChunk* chunk = NULL;
	TLinAddr lin = 0;
	TUint32 attr = 0;
	TInt r = Kern::ChunkCreate(info, chunk, lin, attr);
	if (r == KErrNone)
		{
		r = Kern::ChunkCommitPhysical(chunk, 0, info.iMaxSize, TheCompPhys);
		if (r != KErrNone)
			Kern::ChunkClose(chunk);
		}
	Kern::Printf("[dispchan] channel open %dx%d -> %d", TheW, TheH, r);
	if (r != KErrNone)
		return r;
	iChunk = chunk;
	memclr((TAny*)lin, info.iMaxSize);
	for (TInt i = 0; i < KDisplayCBMax; ++i)
		{
		TBufferNode& b = iLdd->iCompositionBuffer[i];
		b.iType = EBufferTypeComposition;
		b.iBufferId = i;
		b.iFree = ETrue;
		b.iState = EBufferFree;
		b.iAddress = lin + i * TheBufSize;
		b.iPhysicalAddress = (TUint32)TheCompPhys + i * TheBufSize;
		b.iChunk = chunk;
		b.iHandle = 0;
		b.iOffset = i * TheBufSize;
		b.iSize = TheBufSize;
		b.iPendingRequest = 0;
		}
	iLdd->iCompositionBuffIdx = 0;
	iFrame.SetDfcQ(TheDispQ);
	return KErrNone;
	}

// a frame: the previous buffer is released, the pending one is copied to the screen and becomes the active one
void DDisplayPddVirt::FrameFn(TAny* aSelf)
	{
	DDisplayPddVirt* self = (DDisplayPddVirt*)aSelf;
	DDisplayLdd* ldd = self->iLdd;
	if (self->iActive && self->iActive != self->iPending)
		{
		TBufferNode* a = self->iActive;
		self->Release(a, KErrNone);
		TInt idx = ldd->iPendingIndex[RDisplayChannel::EReqGetCompositionBuffer];
		TClientRequest* req = ldd->iPendingReq[RDisplayChannel::EReqGetCompositionBuffer][idx].iTClientReq;
		if (req && req->IsReady())
			{
			a->iState = EBufferCompose;
			self->RequestComplete(RDisplayChannel::EReqGetCompositionBuffer, KErrNone);
			}
		}
	self->iActive = NULL;
	if (self->iPending)
		{
		memcpy(TheScreen, (const TAny*)self->iPending->iAddress, TheW * TheH * 4);
		self->iActive = self->iPending;
		self->iActive->iState = EBufferActive;
		self->iPending = NULL;
		self->RequestComplete(RDisplayChannel::EReqWaitForPost, KErrNone);
		}
	if (self->iQueued)
		{
		TBufferNode* next = self->iQueued;
		self->iQueued = NULL;
		self->Post(next);
		}
	}

class DDisplayPddFactoryVirt : public DPhysicalDevice
	{
public:
	DDisplayPddFactoryVirt()
		{ iVersion = TVersion(KDisplayChMajorVersionNumber, KDisplayChMinorVersionNumber, KDisplayChBuildVersionNumber); }
	virtual TInt Install()
		{
		TBuf<32> name(RDisplayChannel::Name());
		_LIT(KPddExtension, ".pdd");
		name.Append(KPddExtension);
		return SetName(&name);
		}
	virtual void GetCaps(TDes8&) const {}
	virtual TInt Create(DBase*& aChannel, TInt, const TDesC8*, const TVersion&)
		{ aChannel = new DDisplayPddVirt; return aChannel ? KErrNone : KErrNoMemory; }
	virtual TInt Validate(TInt aUnit, const TDesC8*, const TVersion& aVer)
		{ return aUnit == 0 && Kern::QueryVersionSupported(iVersion, aVer) ? KErrNone : KErrNotSupported; }
	};

// the board's weak display hook: the framebuffer first (am_display.cpp's Arm64StartDisplay is compiled as
// Arm64StartDisplay_virt, board/nga.inc), then the channel
void Arm64StartDisplay_virt();
void Arm64StartDisplay()
	{
	Arm64StartDisplay_virt();
	Arm64ScreenSize(TheW, TheH);
	TheBufSize = Kern::RoundToPageSize(TheW * TheH * 4);
	TScreenInfoV01 si;
	TPckg<TScreenInfoV01> sp(si);
	TInt r = Kern::HalFunction(EHalGroupDisplay, EDisplayHalScreenInfo, &sp, NULL);
	TheScreen = (TUint8*)si.iScreenAddress;
	NKern::ThreadEnterCS();
	_LIT8(KDispQ, "DispChan");
	if (r == KErrNone)
		r = Kern::DfcQCreate(TheDispQ, 29, &KDispQ);
	if (r == KErrNone)
		r = Epoc::AllocPhysicalRam(KDisplayCBMax * TheBufSize, TheCompPhys);
	if (r == KErrNone)
		{
		DPhysicalDevice* p = new DDisplayPddFactoryVirt;
		r = p ? Kern::InstallPhysicalDevice(p) : KErrNoMemory;
		}
	if (r == KErrNone)
		{
		DLogicalDevice* l = CreateLogicalDevice_disp();
		r = l ? Kern::InstallLogicalDevice(l) : KErrNoMemory;
		}
	NKern::ThreadLeaveCS();
	Kern::Printf("[dispchan] RDisplayChannel over the ramfb -> %d", r);
	}
