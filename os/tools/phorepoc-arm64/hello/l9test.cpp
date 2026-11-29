// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// l9test.cpp -- rung L9: the test EXE, in the ROM as z:\sys\bin\estart.exe -- the REAL efile (the secondary
// process) starts it, as it starts ESTART at boot (sf_main.cpp). It reads a ROM file through RFs / RFile (the ROM
// file system, srom) and loads a DLL with writable static data through the real loader (RLibrary::Load, Lookup).
// Everything it prints lives above 4 GB (the user window, design decision D4).
// Provenance: basis: none (our own test; the RFs/RFile/RLibrary APIs are the 2010 f32/euser ones). derived: our own.
// not-read: n/a.
#include <e32std.h>
#include <e32svr.h>
#include <f32file.h>

TInt E32Main()
	{
	RDebug::Printf("L9 estart (l9test) running: E32Main at 0x%Lx", (TUint64)(TLinAddr)&E32Main);
	RFs fs;
	TInt r = fs.Connect();
	RDebug::Printf("L9 RFs::Connect: %d", r);
	if (r != KErrNone) return r;
	RFile f;
	r = f.Open(fs, _L("z:\\test\\l9.txt"), EFileRead | EFileShareReadersOnly);
	TBuf8<96> buf;
	if (r == KErrNone) { r = f.Read(buf); f.Close(); }
	RDebug::Printf("L9 RFile z:\\test\\l9.txt: r %d, %d bytes \"%S\" (buffer at 0x%Lx)", r, buf.Length(), &buf,
		(TUint64)(TLinAddr)buf.Ptr());
	TBool fileOk = r == KErrNone && buf.Find(_L8("Phorepoc ROM file")) == 0;

	RLibrary lib;
	TInt rl = lib.Load(_L("l9dll.dll"));
	RDebug::Printf("L9 RLibrary::Load(l9dll.dll): %d", rl);
	TInt v1 = 0, v2 = 0; TAny* data = NULL;
	if (rl == KErrNone)
		{
		TLibraryFunction bump = lib.Lookup(1), addr = lib.Lookup(2);
		RDebug::Printf("L9 Lookup: ordinal 1 at 0x%Lx, ordinal 2 at 0x%Lx", (TUint64)(TLinAddr)bump, (TUint64)(TLinAddr)addr);
		if (bump && addr)
			{
			v1 = (*bump)(); v2 = (*bump)();
			data = (TAny*)(TLinAddr)(*(TAny* (*)())addr)();
			}
		lib.Close();
		}
	const TBool dllOk = rl == KErrNone && v1 == 44 && v2 == 47 && (TLinAddr)data >= 0x100000000ul;
	fs.Close();
#ifdef L9_SDC
	{	// P64-5 (a phone board): local drive 1 = a writable window of the board's SD driver as C:
	RFs c;
	TInt rc = c.Connect();
	TLocalDriveMappingInfoBuf mb;
	TLocalDriveMappingInfo& mi = mb();
	for (TInt i = 0; i < KMaxLocalDrives; ++i) mi.iDriveMapping[i] = -1;	// KDriveInvalid (f32fsys.h)
	mi.iDriveMapping[1] = EDriveC;			// indexed by LOCAL drive
	mi.iOperation = TLocalDriveMappingInfo::EWriteMappingsAndSet;
	TInt rmap = c.SetLocalDriveMapping(mb);
	TInt radd = c.AddFileSystem(_L("efat32.fsy"));
	TFullName fsName(_L("Fat"));
	TInt rmnt = c.MountFileSystem(fsName, EDriveC);
	TInt rfmt = 1;							// 1 = no format needed
	if (rmnt == KErrCorrupt || rmnt == KErrNotReady || rmnt == KErrNotSupported || rmnt == KErrGeneral)
		{	// the window has never held a FAT: a quick format (ESTART's FS_FORMAT_CORRUPT path)
		if (rmnt != KErrNone && rmnt != KErrCorrupt) rmnt = c.MountFileSystem(fsName, EDriveC);
		RFormat f; TInt count = 0;
		rfmt = f.Open(c, _L("C:"), EQuickFormat, count);
		while (rfmt == KErrNone && count) rfmt = f.Next(count);
		f.Close();
		}
	RDebug::Printf("P64-5 C: mapping %d addfs %d mount %d format %d", rmap, radd, rmnt, rfmt);
	TInt boots = 0;
	RFile cf;
	c.MkDirAll(_L("C:\\p64\\"));
	TInt ro = cf.Open(c, _L("C:\\p64\\boots.txt"), EFileRead);
	if (ro == KErrNone)
		{ TBuf8<16> t; cf.Read(t); cf.Close(); TLex8 lx(t); lx.Val(boots); }
	++boots;
	TBuf8<16> t; t.Num(boots);
	TInt rw = cf.Replace(c, _L("C:\\p64\\boots.txt"), EFileWrite);
	if (rw == KErrNone) { rw = cf.Write(t); if (rw == KErrNone) rw = cf.Flush(); cf.Close(); }
	TBuf8<16> back;
	TInt rb = cf.Open(c, _L("C:\\p64\\boots.txt"), EFileRead);
	if (rb == KErrNone) { rb = cf.Read(back); cf.Close(); }
	TVolumeInfo vol; c.Volume(vol, EDriveC);
	RDebug::Printf("P64-5 C: %s: previous file %d, boots now %S (read back \"%S\" r %d), write %d, volume %d MB free %d MB",
		rw == KErrNone && rb == KErrNone && back == t ? "WRITE PASS" : "WRITE FAIL", ro, &t, &back, rb, rw,
		(TInt)(vol.iSize >> 20), (TInt)(vol.iFree >> 20));
	c.Close();
	}
#endif
#ifdef L9_SDBLK
	{	// P64-4 (a phone board): local drive 1 = an SD partition (the board's SD driver, read-only) through the REAL ELOCD
	TBusLocalDrive d;
	TBool changed = EFalse;
	TInt rc = d.Connect(1, changed);
	TBuf8<512> sec;
	TInt rr = rc == KErrNone ? d.Read(0, 512, sec) : rc;
	TLocalDriveCapsV2 caps; TPckg<TLocalDriveCapsV2> capsPckg(caps);
	TInt rcap = rc == KErrNone ? d.Caps(capsPckg) : rc;
	const TBool fat = rr == KErrNone && sec.Length() == 512 && sec[510] == 0x55 && sec[511] == 0xAA;
	TBuf8<11> label; if (fat) label = sec.Mid(sec[0x42] == 0x29 ? 0x47 : 0x2B, 11);	// FAT32 / FAT16 volume label
	TPtrC8 oem(sec.Ptr() + 3, fat ? 8 : 0);
	RDebug::Printf("P64-4 SD %s: connect %d read %d caps %d size %Ld, boot sector OEM \"%S\" label \"%S\"",
		fat ? "BLOCK PASS" : "BLOCK FAIL", rc, rr, rcap, caps.iSize, &oem, &label);
	if (rc == KErrNone) d.Disconnect();
	}
	{	// P64-4b: the same partition mounted through F32 + the REAL FAT file system (efat32.fsy) as E:, root listed
	RFs fs2;
	TInt r2 = fs2.Connect();
	TLocalDriveMappingInfoBuf mb;
	TLocalDriveMappingInfo& mi = mb();
	for (TInt i = 0; i < KMaxLocalDrives; ++i) mi.iDriveMapping[i] = -1;	// KDriveInvalid (f32fsys.h)
	mi.iDriveMapping[1] = EDriveE;			// indexed by LOCAL drive: local drive 1 -> E:
	mi.iOperation = TLocalDriveMappingInfo::EWriteMappingsAndSet;
	TInt rmap = r2 == KErrNone ? fs2.SetLocalDriveMapping(mb) : r2;
	TInt radd = r2 == KErrNone ? fs2.AddFileSystem(_L("efat32.fsy")) : r2;
	TFullName fsName(_L("Fat"));
	TInt rmnt = r2 == KErrNone ? fs2.MountFileSystem(fsName, EDriveE) : r2;
	TVolumeInfo vol;
	TInt rvol = rmnt == KErrNone ? fs2.Volume(vol, EDriveE) : rmnt;
	{	// the LP64 Printf %Ld probe (boot 3046: the first form truncated and the thread went silent)
	const TInt64 a = 0x123456789ALL, b = -2;
	RDebug::Printf("P64 fmt C: %d: %Ld|", 1, a);
	RDebug::Printf("P64 fmt B: %Ld %Ld|", a, b);
	RDebug::Printf("P64 fmt A: %d %d %d %d: size %Ld free %Ld|", 1, 2, 3, 4, a, b);
	RDebug::Printf("P64 fmt probe done");
	}
	RDebug::Printf("P64-4b mapping %d addfs %d mount %d volume %d", rmap, radd, rmnt, rvol);
	RDebug::Printf("P64-4b volume size %d MB free %d MB", (TInt)(vol.iSize >> 20), (TInt)(vol.iFree >> 20));
	TInt entries = 0;
	RDir dir;
	TInt rdir = rmnt == KErrNone ? dir.Open(fs2, _L("E:\\"), KEntryAttMaskSupported) : rmnt;
	if (rdir == KErrNone)
		{
		TEntryArray arr;
		TInt rr2 = dir.Read(arr);
		for (TInt i = 0; i < arr.Count() && i < 12; ++i, ++entries)
			{
			TBuf8<KMaxFileName> n; n.Copy(arr[i].iName);
			RDebug::Printf("P64-4b E:\\%S%s", &n, arr[i].IsDir() ? "\\" : "");
			}
		RDebug::Printf("P64-4b dir read %d, %d entries listed", rr2, entries);
		dir.Close();
		}
	RDebug::Printf("P64-4b FAT MOUNT %s: open root %d", rdir == KErrNone && entries > 0 ? "PASS" : "FAIL", rdir);
	fs2.Close();
	}
#endif
	if (fileOk && dllOk)
		RDebug::Printf("L9 REAL F32 PASS: efile served RFile (\"%S\") and loaded l9dll.dll (writable data at 0x%Lx: %d, %d)",
			&buf, (TUint64)(TLinAddr)data, v1, v2);
	else
		RDebug::Printf("L9 REAL F32 FAIL: file %d dll %d (load %d, %d, %d, data 0x%Lx)", fileOk, dllOk, rl, v1, v2,
			(TUint64)(TLinAddr)data);
	return KErrNone;
	}
