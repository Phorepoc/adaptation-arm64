/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */
/* BOOTAA64.EFI -- the Phorepoc LP64 UEFI loader, (lp64-port.md section 5; rp5-kernel-plan 3.1 minus the
 * "<4 GB" ROM constraint). Prints the banner, the memory map, the GOP mode and the DTB, reads \ROM.IMG from the ESP
 * into memory anywhere (64-bit), and checks it is an E32Image/ROM blob. No kernel handoff yet (that is L2).
 *
 * Provenance:
 *   basis:   spec: UEFI Specification 2.10 (system table, boot services, GOP 12.9, simple file system 13.4/13.5,
 *            loaded image 9.1, memory map 7.2) -- all struct layouts written from the spec text
 *   derived: new code (Phorepoc); no EDK2/gnu-efi headers used
 *   not-read: gnu-efi, Linux efistub (GPL) -- not consulted
 */
typedef unsigned long long u64; typedef unsigned int u32; typedef unsigned short u16; typedef unsigned char u8;
typedef u64 UINTN; typedef u64 EFI_STATUS; typedef void *EFI_HANDLE; typedef u16 CHAR16;
typedef struct { u32 a; u16 b, c; u8 d[8]; } EFI_GUID;
#define EFIAPI
#define ERR(s) ((s) >> 63)

typedef struct SIMPLE_TEXT_OUT { void *Reset; EFI_STATUS (*OutputString)(struct SIMPLE_TEXT_OUT *, const CHAR16 *); } SIMPLE_TEXT_OUT;
typedef struct { u8 Hdr[24]; void *RaiseTPL, *RestoreTPL, *AllocatePages, *FreePages;
    EFI_STATUS (*GetMemoryMap)(UINTN *, void *, UINTN *, UINTN *, u32 *);
    EFI_STATUS (*AllocatePool)(u32, UINTN, void **); EFI_STATUS (*FreePool)(void *);
    void *CreateEvent, *SetTimer, *WaitForEvent, *SignalEvent, *CloseEvent, *CheckEvent;
    void *InstallProtocolInterface, *ReinstallProtocolInterface, *UninstallProtocolInterface;
    EFI_STATUS (*HandleProtocol)(EFI_HANDLE, const EFI_GUID *, void **); void *Reserved, *RegisterProtocolNotify,
    *LocateHandle, *LocateDevicePath, *InstallConfigurationTable, *LoadImage, *StartImage, *Exit, *UnloadImage,
    *ExitBootServices, *GetNextMonotonicCount, *Stall, *SetWatchdogTimer, *ConnectController,
    *DisconnectController, *OpenProtocol, *CloseProtocol, *OpenProtocolInformation, *ProtocolsPerHandle,
    *LocateHandleBuffer; EFI_STATUS (*LocateProtocol)(const EFI_GUID *, void *, void **); } BOOT_SERVICES;
typedef struct { EFI_GUID Guid; void *Table; } CONFIG_TABLE;
typedef struct { u8 Hdr[24]; CHAR16 *FirmwareVendor; u32 FirmwareRevision; EFI_HANDLE ConInH; void *ConIn;
    EFI_HANDLE ConOutH; SIMPLE_TEXT_OUT *ConOut; EFI_HANDLE ErrH; void *StdErr; void *RT; BOOT_SERVICES *BS;
    UINTN NTables; CONFIG_TABLE *Tables; } SYSTEM_TABLE;
typedef struct { u32 Revision; EFI_HANDLE Parent; SYSTEM_TABLE *St; EFI_HANDLE DeviceHandle; } LOADED_IMAGE;
typedef struct FILE { u64 Revision; EFI_STATUS (*Open)(struct FILE *, struct FILE **, const CHAR16 *, u64, u64);
    EFI_STATUS (*Close)(struct FILE *); void *Delete; EFI_STATUS (*Read)(struct FILE *, UINTN *, void *);
    void *Write, *GetPosition, *SetPosition; EFI_STATUS (*GetInfo)(struct FILE *, const EFI_GUID *, UINTN *, void *); } FILE;
typedef struct { u64 Revision; EFI_STATUS (*OpenVolume)(void *, FILE **); } SIMPLE_FS;
typedef struct { u32 Version, HRes, VRes, PixelFormat, Masks[4], PixelsPerScanLine; } GOP_INFO;
typedef struct { u32 MaxMode, Mode; GOP_INFO *Info; UINTN SizeOfInfo; u64 FbBase; UINTN FbSize; } GOP_MODE;
typedef struct { void *QueryMode, *SetMode, *Blt; GOP_MODE *Mode; } GOP;

static const EFI_GUID kLoadedImage = {0x5B1B31A1, 0x9562, 0x11d2, {0x8E,0x3F,0x00,0xA0,0xC9,0x69,0x72,0x3B}};
static const EFI_GUID kSimpleFs = {0x964E5B22, 0x6459, 0x11d2, {0x8E,0x39,0x00,0xA0,0xC9,0x69,0x72,0x3B}};
static const EFI_GUID kFileInfo = {0x09576e92, 0x6d3f, 0x11d2, {0x8e,0x39,0x00,0xa0,0xc9,0x69,0x72,0x3b}};
static const EFI_GUID kGop = {0x9042a9de, 0x23dc, 0x4a38, {0x96,0xfb,0x7a,0xde,0xd0,0x80,0x51,0x6a}};
static const EFI_GUID kDtb = {0xb1b621d5, 0xf19c, 0x41a5, {0x83,0x0b,0xd9,0x15,0x2c,0x69,0xaa,0xe0}};

static SIMPLE_TEXT_OUT *Out;
static void puts16(const char *s) {               /* ASCII -> UCS-2, CR before LF */
    CHAR16 b[128]; int n = 0;
    for (; *s; s++) { if (*s == '\n') b[n++] = '\r'; b[n++] = (CHAR16)*s; if (n > 120) { b[n] = 0; Out->OutputString(Out, b); n = 0; } }
    b[n] = 0; Out->OutputString(Out, b);
}
static void hex(u64 v) { char b[19]; b[0] = '0'; b[1] = 'x'; for (int i = 0; i < 16; i++) b[2 + i] = "0123456789ABCDEF"[(v >> (60 - 4 * i)) & 15]; b[18] = 0; puts16(b); }
static void dec(u64 v) { char b[21]; int i = 20; b[i] = 0; do { b[--i] = '0' + v % 10; v /= 10; } while (v); puts16(b + i); }
static int guideq(const EFI_GUID *a, const EFI_GUID *b) { const u8 *x = (const u8 *)a, *y = (const u8 *)b; for (int i = 0; i < 16; i++) if (x[i] != y[i]) return 0; return 1; }

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    BOOT_SERVICES *bs = st->BS; Out = st->ConOut;
    puts16("\nPHOREPOC LOADER (LP64 AArch64, )\n");
    puts16("loader at "); hex((u64)(UINTN)&efi_main); puts16("\n");

    /* memory map */
    UINTN msz = 0, key, dsz; u32 dver; void *map = 0;
    bs->GetMemoryMap(&msz, 0, &key, &dsz, &dver);
    msz += 4 * dsz;
    if (ERR(bs->AllocatePool(2 /*LoaderData*/, msz, &map)) || ERR(bs->GetMemoryMap(&msz, map, &key, &dsz, &dver))) { puts16("MEMMAP FAIL\n"); return 1; }
    u64 conv = 0, top = 0; UINTN n = msz / dsz;
    for (UINTN i = 0; i < n; i++) {
        u8 *d = (u8 *)map + i * dsz; u32 t = *(u32 *)d; u64 ps = *(u64 *)(d + 8), np = *(u64 *)(d + 24);
        if (t == 7) conv += np * 4096;                       /* EfiConventionalMemory */
        if (ps + np * 4096 > top && t != 11 && t != 12) top = ps + np * 4096;   /* skip MMIO */
    }
    puts16("MEMMAP "); dec(n); puts16(" descriptors, conventional "); dec(conv >> 20); puts16(" MiB, RAM top "); hex(top); puts16("\n");

    /* GOP */
    GOP *gop = 0;
    if (!ERR(bs->LocateProtocol(&kGop, 0, (void **)&gop)) && gop) {
        GOP_INFO *gi = gop->Mode->Info;
        puts16("GOP mode "); dec(gop->Mode->Mode); puts16(": "); dec(gi->HRes); puts16("x"); dec(gi->VRes);
        puts16(" fmt "); dec(gi->PixelFormat); puts16(" stride "); dec(gi->PixelsPerScanLine); puts16(" fb "); hex(gop->Mode->FbBase); puts16("\n");
        u32 *fb = (u32 *)(UINTN)gop->Mode->FbBase;            /* a banner bar: proves the framebuffer is Phorepoc's */
        if (gi->PixelFormat < 3 && fb)   /* 3 = PixelBltOnly (virtio-gpu): no linear framebuffer, Blt only */
        for (u32 y = 0; y < 32 && y < gi->VRes; y++) for (u32 x = 0; x < gi->HRes; x++) fb[y * gi->PixelsPerScanLine + x] = 0x00206BC4;
    } else puts16("GOP none\n");

    /* DTB */
    for (UINTN i = 0; i < st->NTables; i++) if (guideq(&st->Tables[i].Guid, &kDtb)) {
        u8 *d = st->Tables[i].Table; u32 m = (u32)d[0] << 24 | (u32)d[1] << 16 | (u32)d[2] << 8 | d[3];
        u32 sz = (u32)d[4] << 24 | (u32)d[5] << 16 | (u32)d[6] << 8 | d[7];
        puts16("DTB at "); hex((u64)(UINTN)d); puts16(m == 0xd00dfeed ? " magic ok, " : " BAD MAGIC, "); dec(sz); puts16(" bytes\n");
    }

    /* \ROM.IMG from the ESP the loader came from */
    LOADED_IMAGE *li; SIMPLE_FS *fs; FILE *root, *f;
    if (ERR(bs->HandleProtocol(image, &kLoadedImage, (void **)&li)) || ERR(bs->HandleProtocol(li->DeviceHandle, &kSimpleFs, (void **)&fs))
        || ERR(fs->OpenVolume(fs, &root))) { puts16("ESP FAIL\n"); return 1; }
    static const CHAR16 name[] = u"\\ROM.IMG";
    if (ERR(root->Open(root, &f, name, 1 /*read*/, 0))) { puts16("ROM.IMG not found\n"); return 1; }
    u8 info[512]; UINTN isz = sizeof info;
    if (ERR(f->GetInfo(f, &kFileInfo, &isz, info))) { puts16("ROM.IMG info fail\n"); return 1; }
    UINTN rsz = *(u64 *)(info + 8); void *rom;
    if (ERR(bs->AllocatePool(2, rsz, &rom)) || ERR(f->Read(f, &rsz, rom))) { puts16("ROM.IMG read fail\n"); return 1; }
    u32 *w = rom;
    puts16("ROM.IMG "); dec(rsz); puts16(" bytes at "); hex((u64)(UINTN)rom);
    if (rsz > 124 && w[4] == 0x34364850) { puts16(", P64Image cpu "); hex(((u16 *)rom)[61]); puts16((w[11] & 0x8000) ? " LP64" : " not-LP64"); }
    puts16("\nPHOREPOC LOADER DONE (L2 = the bootstrap handoff, next)\n");
    return 0;
}
