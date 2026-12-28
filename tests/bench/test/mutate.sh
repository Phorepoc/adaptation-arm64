#!/bin/bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# mutate.sh -- does tests/hyp notice broken logic? Applies one fault at a time to copies of stage2.h / vgic2.h (in the
# container's /tmp) and expects the host test to fail.
A=/hv/adaptation-arm64; T=/tmp/m
try() { # name file sed-expression
	rm -rf $T; mkdir -p $T/os/drivers $T/tests; cp -r $A/os/drivers/hv $T/os/drivers/; cp -r $A/tests/hyp $T/tests/
	sed -i "$3" $T/os/drivers/hv/$2
	cmp -s $T/os/drivers/hv/$2 $A/os/drivers/hv/$2 && { echo "NOT APPLIED $1"; return; }
	if timeout 60 sh $T/tests/hyp/run.sh >/tmp/m.out 2>&1; then echo "MISSED $1"; else echo "caught $1: $(grep -m1 'FAIL\|rror' /tmp/m.out | cut -c1-110)"; fi
}
try "an untaken edge is lost at an exit" vgic2.h 's/(q.iEdge || (iGiven\[aCpu\]\[k\] & KGivenLatched))/(iGiven[aCpu][k] \& 0)/'
try "no maintenance request for a second edge" vgic2.h 's/|| (aActive \&\& q.iPending)//'
try "active interrupts forgotten" vgic2.h 's/q.iActive = (lr & KLrActive) != 0;/q.iActive = 0;/'
try "priority ignored" vgic2.h 's/|| q.iPrio < Irq(aCpu, best).iPrio//'
try "one SGI sender dropped" vgic2.h 's/~(1 << src);/0;/'
try "no access flag" stage2.h 's/aAttr | KAf |/aAttr |/'
try "blocks at unaligned physical addresses" stage2.h 's/((aIpa | aPa) & (KBlock - 1))/(aIpa \& (KBlock - 1))/'
try "a page written into a block" stage2.h 's/if (e && e != v) return KS2Exists;//'
