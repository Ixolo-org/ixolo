#!/bin/sh
# Phase 2, step 12: ucontext flags (audit SYNC-003; decided 2026-12-29,
# option B).  sys/ucontext.h is netbsd-11's (the _UC_MD_BIT* names); MINIX's
# own flags keep their meaning on MD bits amd64 leaves free: _UC_IGNSIGM bit
# 18, _UC_SWAPPED bit 21, _UC_IGNFPU bit 30 (_UC_SWAPPED and _UC_IGNFPU sat
# on netbsd-11's _UC_SETSTACK and _UC_CLRSTACK).  amd64 mcontext.h takes
# netbsd-11's flag definitions (_UC_SETSTACK/_UC_CLRSTACK/_UC_TLSBASE as
# _UC_MD_BIT16/17/19, new _UC_XSAVE bit 20, no _UC_VM) and keeps MINIX's
# register layout, which is the kernel's stack frame.
# Regenerates p2-12-ucontext.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-12-ucontext.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-12-ucontext.tsv \
	--note 'sys/sys/ucontext.h=netbsd-11, plus the MINIX flags on _UC_MD_BIT18/21/30' \
	--note 'sys/arch/amd64/include/mcontext.h=MINIX register layout (kernel stack frame); netbsd-11 flag definitions' \
	sys/sys/ucontext.h sys/arch/amd64/include/mcontext.h
