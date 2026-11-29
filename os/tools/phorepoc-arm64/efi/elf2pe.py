#!/usr/bin/env python3
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

"""elf2pe.py: an AArch64 ET_DYN (linked at 0x1000) -> a PE32+ EFI application (rung L1).

Provenance:
  basis:   spec: Microsoft PE/COFF Specification (rev 11+): DOS stub, COFF header, PE32+ optional header,
           section table, base relocations (IMAGE_REL_BASED_DIR64 = 10); UEFI 2.10 2.1.1 (subsystem 10, machine 0xAA64);
           AAELF64 5.7 (R_AARCH64_RELATIVE = 1027)
  derived: new code (our own)
  not-read: gnu-efi, binutils pei backend (GPL) -- not consulted
Usage: elf2pe.py <in.elf> <out.efi> <entry-symbol>
"""
import os
import struct
import sys

# p64image.py (the ELF reader) is the pdk's: PHOREPOC_PDK = the pdk checkout
sys.path.insert(0, os.path.join(os.environ.get("PHOREPOC_PDK", os.path.join(sys.path[0], "../../../../../pdk")), "tools", "emitter"))
from p64image import Elf64  # noqa: E402

BASE = 0x1000


def main():
    elf = Elf64(sys.argv[1])
    loads = elf.loads()
    end = max(p[3] + p[6] for p in loads)
    if min(p[3] for p in loads) < BASE:
        sys.exit("link with -Wl,-Ttext-segment=0x1000")
    img = bytearray(end)
    for p in loads:
        img[p[3]:p[3] + p[5]] = elf.b[p[2]:p[2] + p[5]]
    relocs = []
    for off, typ, si, add, _ in elf.dynrelocs():
        if typ in (1027, 257, 1025, 1026):            # RELATIVE, ABS64, GLOB_DAT, JUMP_SLOT against a local definition
            val = add
            if typ != 1027:
                shndx, sval, name = elf.dynsym_value(_, si)
                if shndx == 0:
                    sys.exit("elf2pe: undefined symbol " + name)
                val = sval + add
            struct.pack_into("<Q", img, off, val)       # ImageBase 0: the stored value is the link address
            relocs.append(off)
        elif typ:
            sys.exit("elf2pe: unsupported dynamic relocation %d" % typ)
    body = img[BASE:]
    body += b"\0" * ((-len(body)) % 0x1000)
    text_size = len(body)
    # .reloc: blocks per 4K page, DIR64 entries
    rel = bytearray()
    pages = {}
    for o in sorted(relocs):
        pages.setdefault(o & ~0xFFF, []).append(0xA000 | (o & 0xFFF))
    for pg, ents in pages.items():
        if len(ents) % 2:
            ents.append(0)
        rel += struct.pack("<II", pg, 8 + 2 * len(ents)) + struct.pack("<%dH" % len(ents), *ents)
    rel_size = len(rel)
    rel += b"\0" * ((-len(rel)) % 0x1000 or (0x1000 if not rel else 0))
    reloc_rva = BASE + text_size
    image_size = reloc_rva + len(rel)
    entry = elf.symbols()[sys.argv[3]]

    dos = bytearray(0x80)
    dos[0:2] = b"MZ"
    struct.pack_into("<I", dos, 0x3C, 0x80)
    coff = struct.pack("<4sHHIIIHH", b"PE\0\0", 0xAA64, 3, 0, 0, 0, 240, 0x0206)  # EXECUTABLE|LINE_NUMS|DEBUG_STRIPPED
    opt = struct.pack("<HBBIIIII", 0x20B, 0, 0, text_size, len(rel), 0, entry, BASE)
    opt += struct.pack("<QIIHHHHHHIIIIHHQQQQII", 0, 0x1000, 0x1000, 0, 0, 0, 0, 0, 0, 0, image_size, 0x1000, 0,
                       10, 0, 0x10000, 0x10000, 0x10000, 0x10000, 0, 16)
    dirs = [(0, 0)] * 16
    dirs[5] = (reloc_rva, rel_size)
    opt += b"".join(struct.pack("<II", *d) for d in dirs)
    assert len(opt) == 240
    # two sections, RX and RW: AAVMF applies W^X per section (one RWX section came out read-only: a store faulted)
    dstart = [p for p in loads if p[1] & 2][0][3] & ~0xFFF
    xs, ds = dstart - BASE, text_size - (dstart - BASE)
    sec = struct.pack("<8sIIIIIIHHI", b".text", xs, BASE, xs, 0x1000, 0, 0, 0, 0, 0x60000020)
    sec += struct.pack("<8sIIIIIIHHI", b".data", ds, dstart, ds, 0x1000 + xs, 0, 0, 0, 0, 0xC0000040)
    sec += struct.pack("<8sIIIIIIHHI", b".reloc", rel_size, reloc_rva, len(rel), 0x1000 + text_size, 0, 0, 0, 0, 0x42000040)
    hdr = dos + coff + opt + sec
    hdr += b"\0" * (0x1000 - len(hdr))
    open(sys.argv[2], "wb").write(bytes(hdr) + bytes(body) + bytes(rel))
    print("elf2pe: %s entry 0x%x, %d base relocs, %d bytes" % (sys.argv[2], entry, len(relocs), 0x1000 + text_size + len(rel)))


if __name__ == "__main__":
    main()
