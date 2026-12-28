# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
"""guest_prep.py <alpine-virt iso> <out dir> -- takes the kernel and the initial RAM disk out of an Alpine Linux arm64 "virt"
image for the hypervisor bench: a small ISO 9660 reader (ECMA-119), and the EFI zboot wrapper undone ("zimg" at byte 4, the
payload's offset and size at 8 and 12, the compression's name at 24) so that out/Image is a plain arm64 Image.
The files are only test data: they stay out of git and out of every image that is given to anybody.
Run with python3 -I (the image is somebody else's file)."""
import gzip
import os
import struct
import sys


def find(iso, path):
    iso.seek(16 * 2048)
    pvd = iso.read(2048)
    assert pvd[:6] == b"\x01CD001", "no ISO 9660 volume"
    lba, size = struct.unpack_from("<I4xI", pvd, 156 + 2)
    for want in path.split("/"):
        iso.seek(lba * 2048)
        d = iso.read(min(size, 1 << 20))
        i, hit = 0, None
        while i < len(d):
            n = d[i]
            if n == 0:
                i = (i // 2048 + 1) * 2048
                continue
            r = d[i:i + n]
            nl = r[32]
            name = r[33:33 + nl].decode("latin1").split(";")[0].rstrip(".")
            su = r[33 + nl + (1 - nl % 2):]
            k = 0                                       # the Rock Ridge name, when there is one
            rr = b""
            while k + 4 <= len(su) and su[k + 2] >= 4:
                if su[k:k + 2] == b"NM":
                    rr += su[k + 5:k + su[k + 2]]
                k += su[k + 2]
            if want in (rr.decode("latin1"), name) or want.upper() == name:
                hit = struct.unpack_from("<I4xI", r, 2)
            i += n
        assert hit, "not in the image: " + want
        lba, size = hit
    iso.seek(lba * 2048)
    return iso.read(size)


def main():
    src, out = sys.argv[1:3]
    os.makedirs(out, exist_ok=True)
    with open(src, "rb") as iso:
        k = find(iso, "boot/vmlinuz-virt")
        rd = find(iso, "boot/initramfs-virt")
    if k[4:8] == b"zimg":
        off, size = struct.unpack_from("<II", k, 8)
        kind = k[24:56].split(b"\0")[0]
        assert kind == b"gzip", "zboot payload: %r" % kind
        k = gzip.decompress(k[off:off + size])
    elif k[:2] == b"\x1f\x8b":
        k = gzip.decompress(k)
    assert k[56:60] == b"ARM\x64", "not an arm64 Image"
    for name, data in (("Image", k), ("initramfs", rd)):
        with open(os.path.join(out, name), "wb") as f:
            f.write(data)
        print(name, len(data))
    i = k.find(b"Linux version ")
    print(k[i:i + 120].split(b"\n")[0].decode("latin1"))


main()
