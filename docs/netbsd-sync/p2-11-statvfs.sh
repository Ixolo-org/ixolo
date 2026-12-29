#!/bin/sh
# Phase 2, step 11: statvfs (PHASE2.md decision 3(a)).  netbsd-11's struct
# statvfs has a 64-bit f_spare and f_mntfromlabel, and the functions are
# __statvfs90/__fstatvfs90/__getvfsstat90/__getmntinfo90 and
# __statvfs190/__fstatvfs190.  The VFS requests now carry the structure
# size; a request without one (the libc in binaries built before) gets the
# old layout.  ST_NOTRUNC (MINIX) moves to bit 32 of f_flag: netbsd-11 uses
# all 32 low bits (0x00200000 is MNT_NFS4ACLS).
# Regenerates p2-11-statvfs.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-11-statvfs.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-11-statvfs.tsv \
	--note 'sys/sys/statvfs.h=netbsd-11 keeping MINIX'\''s ST_NOTRUNC, now 0x100000000 (bit 32)' \
	--note 'lib/libc/include/namespace.h=drops the __minix statvfs/fstatvfs/fhstatvfs mappings, as netbsd-11 did' \
	sys/sys/statvfs.h lib/libc/include/namespace.h
