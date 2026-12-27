#!/usr/bin/env bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0

# recipes/uefi.sh OUT -- the firmware that a virtual machine starts when it has no kernel of its own: OUT/uefi.fd, for
# \resource\phevmm\uefi.fd of an image (core os/src/phevmm), and OUT/licences, the texts that go with it. It is EDK2's platform
# ArmVirtQemuKernel (BSD-2-Clause-Patent, with a part of OpenSSL, Apache-2.0) at a fixed commit with the patch in recipes/uefi.
# WORK = where the source and the object files stay (1.7 GB). Needs an aarch64 gcc, iasl (acpica-tools), the uuid headers, make, g++, python3.
set -eu
COMMIT=09876a7a36445b4ee292264c069fb64ec8590a70
URL=https://github.com/tianocore/edk2.git
OUT="${1:?uefi.sh OUT}"; WORK="${WORK:?a directory for the source}"; A="$(cd "$(dirname "$0")" && pwd)"
mkdir -p "$OUT/licences" "$WORK"; OUT="$(cd "$OUT" && pwd)"
[ -d "$WORK/edk2/.git" ] || { git init -q "$WORK/edk2"; git -C "$WORK/edk2" remote add origin "$URL"; }
cd "$WORK/edk2"
if [ "$(git rev-parse -q --verify HEAD || true)" != "$COMMIT" ]; then
	git fetch -q --depth 1 origin "$COMMIT"
	git checkout -q -f FETCH_HEAD
fi
# only what this platform and the build tools name
git submodule update -q --init --depth 1 BaseTools/Source/C/BrotliCompress/brotli MdeModulePkg/Library/BrotliCustomDecompressLib/brotli \
	MdePkg/Library/BaseFdtLib/libfdt MdePkg/Library/MipiSysTLib/mipisyst MdePkg/Library/ArmTransferListLib/libtl \
	CryptoPkg/Library/OpensslLib/openssl CryptoPkg/Library/MbedTlsLib/mbedtls SecurityPkg/DeviceSecurity/SpdmLib/libspdm \
	MdeModulePkg/Universal/RegularExpressionDxe/oniguruma TcgTpmPkg/Library/TpmLib/TPM
for p in "$A"/uefi/*.patch; do
	git apply --reverse --check "$p" 2>/dev/null || git apply "$p"
done
G="${GCC_AARCH64_PREFIX:-}"
if [ -z "$G" ]; then
	for g in /usr/bin/aarch64-*-gcc /opt/*/bin/aarch64-*-gcc; do if [ -x "$g" ]; then G="${g%gcc}"; break; fi; done
fi
[ -n "$G" ] || { echo "uefi.sh: no aarch64 gcc" >&2; exit 1; }
export GCC_AARCH64_PREFIX="$G" WORKSPACE="$PWD" PACKAGES_PATH="$PWD" PYTHON_COMMAND=python3
export EDK_TOOLS_PATH="$PWD/BaseTools" CONF_PATH="$PWD/Conf" PATH="$PWD/BaseTools/BinWrappers/PosixLike:$PATH"
[ -x BaseTools/Source/C/bin/GenFv ] || make -s -j"${JOBS:-4}" -C BaseTools > "$OUT/tools.log" 2>&1 || { tail -5 "$OUT/tools.log" >&2; exit 1; }
mkdir -p Conf
for f in build_rule tools_def target; do [ -s "Conf/$f.txt" ] || cp "BaseTools/Conf/$f.template" "Conf/$f.txt"; done
build -q -n "${JOBS:-4}" -a AARCH64 -t GCC -b RELEASE -p ArmVirtPkg/ArmVirtQemuKernel.dsc > "$OUT/build.log" 2>&1 || { tail -5 "$OUT/build.log" >&2; exit 1; }
F="$(find Build/ArmVirtQemuKernel-*/RELEASE_* -name '*.fd' | head -n 1)"
[ -n "$F" ] || { echo "uefi.sh: no firmware file" >&2; exit 1; }
cp "$F" "$OUT/uefi.fd"
cp License.txt "$OUT/licences/edk2.txt"
cp CryptoPkg/Library/OpensslLib/openssl/LICENSE.txt "$OUT/licences/openssl.txt"
ls -l "$OUT/uefi.fd"
