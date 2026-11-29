// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// hello8.cpp -- rung L8: two processes and IPC on the LP64 base. This EXE is the ROM's secondary process (the
// efile.exe role), so it is the one process the kernel lets use the E32Loader execs. It runs:
//   - a minimal loader server ("!Loader", the XIP path of f32's sf_ldr.cpp / sf_lepoc.cpp E32Image::LoadProcess:
//     find the image in the ROM root directory, TProcessCreateInfo from its TRomImageHeader as Epoc::RomProcessInfo
//     fills it, E32Loader::ProcessCreate + ProcessLoaded, the final handle back in the client's TLdrInfo);
//   - then, as an ordinary client, RProcess::Create("l8srv.exe") (euser's RLoader -> our loader), a session to the
//     server L8SRV and one message whose descriptors live in this process's heap (above 4 GB, D4); the server reads
//     the request and writes its reply across the address spaces.
// Marker: "L8 IPC PASS: ..." = the reply arrived and the server process exited with type Kill, reason 0.
// Provenance: basis: f32 sfile/sf_ldr.cpp + sf_lepoc.cpp (EPL-1.0, 2010 baseline: the XIP load sequence),
// kernel/eka/memmodel/epoc/putils.cpp Epoc::RomProcessInfo (the field mapping). derived: our own (a minimal subset,
// ROM images only). not-read: n/a.
#include <e32std.h>
#include <e32svr.h>
#include <e32debug.h>
#include <e32rom.h>
#include <e32uid.h>
#include <e32ldr.h>
#include <e32ldr_private.h>

// ---- the loader: the ROM root directory walk (TRomDir: iSize, then TRomEntry records, 8-aligned under LP64)
static const TRomImageHeader* FindRom(const TDesC& aName)
	{
	TPtrC leaf = aName.Mid(aName.LocateReverse('\\') + 1);
	const TRomHeader& rh = *(const TRomHeader*)UserSvr::RomHeaderAddress();
	const TRomRootDirectoryList& rl = *(const TRomRootDirectoryList*)rh.iRomRootDirectoryList;
	const TRomDir& d = *(const TRomDir*)rl.iRootDir[0].iAddressLin;
	const TUint8* p = (const TUint8*)&d.iEntry;
	const TUint8* end = p + d.iSize;
	while (p < end)
		{
		const TRomEntry& e = *(const TRomEntry*)p;
		TPtrC name((const TText*)e.iName, e.iNameLength);
		if (name.CompareF(leaf) == 0)
			return (const TRomImageHeader*)e.iAddressLin;
		p += (_FOFF(TRomEntry, iName) + 2 * e.iNameLength + 7) & ~7;
		}
	return NULL;
	}

static TInt LoadProcess(const RMessage2& aMsg)
	{
	TLdrInfo li;
	TPckg<TLdrInfo> lp(li);
	TBuf<KMaxFileName> name;
	TBuf<256> cmd;
	TInt r = aMsg.Read(0, lp);
	if (r == KErrNone) r = aMsg.Read(1, name);
	if (r == KErrNone) r = aMsg.Read(2, cmd);
	if (r != KErrNone)
		return r;
	const TRomImageHeader* h = FindRom(name);
	if (!h)
		return KErrNotFound;
	if (h->iUid1 != (TUint32)KExecutableImageUidValue)
		return KErrNotSupported;
	TProcessCreateInfo info;		// Epoc::RomProcessInfo's mapping
	TPtrC leaf = name.Mid(name.LocateReverse('\\') + 1);
	info.iFileName.Copy(_L8("z:\\sys\\bin\\"));
	info.iFileName.Append(leaf);
	info.iRootNameOffset = 11;
	info.iRootNameLength = leaf.Length();
	const TInt dot = leaf.LocateReverse('.');
	info.iExtOffset = 11 + (dot < 0 ? leaf.Length() : dot);
	info.iUids = *(const TUidType*)&h->iUid1;
	info.iCodeSize = h->iCodeSize; info.iTextSize = h->iTextSize;
	info.iDataSize = h->iDataSize; info.iBssSize = h->iBssSize; info.iTotalDataSize = h->iTotalDataSize;
	info.iEntryPtVeneer = h->iEntryPoint; info.iFileEntryPoint = h->iEntryPoint;
	info.iDepCount = h->iDllRefTable ? h->iDllRefTable->iNumberOfEntries : 0;
	info.iExportDir = h->iExportDir; info.iExportDirCount = h->iExportDirCount;
	info.iCodeLoadAddress = (TLinAddr)h;
	info.iCodeRunAddress = h->iCodeAddress;
	info.iDataLoadAddress = h->iDataAddress;
	info.iDataRunAddress = h->iDataBssLinearBase;
	info.iExceptionDescriptor = h->iExceptionDescriptor;
	info.iHeapSizeMin = h->iHeapSizeMin; info.iHeapSizeMax = h->iHeapSizeMax;
	info.iStackSize = Max(h->iStackSize, li.iMinStackSize);
	info.iPriority = h->iPriority;
	info.iHandle = NULL;
	info.iS = h->iS;
	info.iModuleVersion = h->iModuleVersion;
	info.iAttr = ECodeSegAttGlobal | (h->iFlags & KRomImageABIMask);
	RThread client;
	r = aMsg.Client(client);
	if (r != KErrNone)
		return r;
	info.iClientHandle = client.Handle();
	info.iClientProcessHandle = 0;
	info.iFinalHandle = 0;
	info.iOwnerType = li.iOwnerType;
	TPtrC8 cmd8((const TUint8*)cmd.Ptr(), cmd.Size());
	r = E32Loader::ProcessCreate(info, cmd.Length() ? &cmd8 : NULL);
	if (r == KErrNone)
		{
		// A64_TODO: ProcessImports -- the dependencies' code segs (euser.dll) are not created and added: the ROM
		// images are pre-linked and euser has no writable data
		r = E32Loader::ProcessLoaded(info);
		RProcess p;
		p.SetHandle(info.iProcessHandle);
		if (r == KErrNone)
			{
			li.iHandle = info.iFinalHandle;
			r = aMsg.Write(0, lp);
			}
		else
			p.Kill(0);
		p.Close();
		}
	client.Close();
	RDebug::Printf("[ldr] %S: %d", &info.iFileName, r);
	return r;
	}

static TInt LoaderThread(TAny*)
	{
	RServer2 srv;
	TInt r = srv.CreateGlobal(_L("!Loader"));
	RThread::Rendezvous(r);
	if (r != KErrNone)
		return r;
	for (;;)
		{
		RMessage2 m;
		TRequestStatus st;
		srv.Receive(m, st);
		User::WaitForRequest(st);
		const TInt f = m.Function();
		if (f == RMessage2::EConnect || f == RMessage2::EDisConnect)
			m.Complete(KErrNone);
		else if (f == ELoadProcess)
			m.Complete(LoadProcess(m));
		else
			m.Complete(KErrNotSupported);
		}
	}

// ---- the client
class RL8Session : public RSessionBase
	{
public:
	TInt Connect() { return CreateSession(_L("L8SRV"), TVersion(1, 0, 0), 1); }
	TInt Ping(const TDesC8& aIn, TDes8& aOut) { return SendReceive(1, TIpcArgs(&aIn, &aOut)); }
	};

static TInt IpcTest()
	{
	RThread ldr;
	TInt r = ldr.Create(_L("Loader"), LoaderThread, 0x2000, &User::Allocator(), NULL);
	if (r != KErrNone) return r;
	TRequestStatus rs;
	ldr.Rendezvous(rs);
	ldr.Resume();
	User::WaitForRequest(rs);
	if (rs.Int() != KErrNone) return rs.Int();

	RProcess p;
	r = p.Create(_L("l8srv.exe"), KNullDesC);
	RDebug::Printf("L8 RProcess::Create: %d", r);
	if (r != KErrNone) return r;
	TRequestStatus ps, ls;
	p.Rendezvous(ps);
	p.Logon(ls);
	p.Resume();
	User::WaitForRequest(ps);
	if (ps.Int() != KErrNone) return ps.Int();

	// both descriptors in this process's heap (D4: above 4 GB)
	HBufC8* in = HBufC8::New(64);
	HBufC8* out = HBufC8::New(128);
	if (!in || !out) return KErrNoMemory;
	TPtr8 outp = out->Des();
	in->Des().Copy(_L8("ping from the client"));
	RL8Session s;
	r = s.Connect();
	if (r == KErrNone)
		r = s.Ping(*in, outp);
	s.Close();
	User::WaitForRequest(ls);
	const TBool above = (TUintPtr)in > 0xFFFFFFFFu && (TUintPtr)out > 0xFFFFFFFFu;
	const TBool ok = r == KErrNone && above && outp.Length() > 0 && p.ExitType() == EExitKill && p.ExitReason() == 0;
	RDebug::Printf("L8 IPC %s: reply \"%S\" (request at 0x%Lx, reply buffer at 0x%Lx; r %d; server exit type %d reason %d)",
		ok ? "PASS" : "FAIL", &outp, (TUint64)(TUintPtr)in, (TUint64)(TUintPtr)out, r, p.ExitType(), p.ExitReason());
	p.Close();
	delete in;
	delete out;
	return ok ? KErrNone : KErrGeneral;
	}

GLDEF_C TInt E32Main()
	{
	UserSvr::FsRegisterThread();	// as efile does: makes this the process the E32Loader execs accept (K::TheFileServerProcess)
	User::SetProcessCritical(User::ENotCritical);
	User::SetCritical(User::EProcessPermanent);		// the main thread: its exit ends the process
	TInt r = IpcTest();
	if (r != KErrNone)
		RDebug::Printf("L8 IPC FAIL: %d", r);
	return KErrNone;
	}
