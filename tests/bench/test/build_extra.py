# Copyright The Phorepoc Authors
# SPDX-License-Identifier: AGPL-3.0-only
"""build_extra.py <key> <mmp> -- the pdk's component build for a bench program that is in no registry."""
import sys
sys.path.insert(0, "/hv/pdk/tools/emitter")
sys.argv = ["build_mmp_x32.py", "--arch", "arm64", sys.argv[1]] + sys.argv[2:]
import build_mmp_x32 as b   # noqa: E402
mmp = sys.argv.pop()
b.C.COMPONENTS[sys.argv[-1]] = dict(mmp=mmp, package_only=True)
r = b.main(sys.argv[1:]) if b.main.__code__.co_argcount else b.main()
sys.exit(r or 0)
