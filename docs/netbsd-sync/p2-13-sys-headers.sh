#!/bin/sh
# Phase 2, step 13: sys headers with small userland differences.
# These sys/sys and sys/net headers are mostly NetBSD kernel internals;
# their userland view changes only in a few lines (RCS ids, includes,
# declarations MINIX code does not use).  They are taken whole from
# netbsd-11.  disklabel.h, dkio.h and the netinet headers first planned
# for this step came in with step 7 (#639).
# Regenerates p2-13-sys-headers.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-13-sys-headers.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-13-sys-headers.tsv \
	sys/net/pfil.h \
	sys/net/radix.h \
	sys/sys/condvar.h \
	sys/sys/file.h \
	sys/sys/kmem.h \
	sys/sys/ksyms.h \
	sys/sys/kthread.h \
	sys/sys/pcu.h \
	sys/sys/percpu.h \
	sys/sys/protosw.h \
	sys/sys/ptree.h \
	sys/sys/resourcevar.h \
	sys/sys/rndio.h \
	sys/sys/selinfo.h \
	sys/sys/tty.h
