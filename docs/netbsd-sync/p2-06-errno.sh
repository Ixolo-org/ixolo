#!/bin/sh
# Phase 2, step 6: <sys/errno.h> gets netbsd-11's EOWNERDEAD (97) and
# ENOTRECOVERABLE (98), and ELAST becomes 98 (PHASE2.md).  The generated
# errlist already had entries up to MINIX's codes 200-217 (97-199 were
# "Undefined error"), so sys_nerr stays 218 and sys_errlist is unchanged in
# size; libc++ had already defined both names as ELAST+1 and ELAST+2, the
# same values.  The C message catalogue takes netbsd-11's wording.
# Regenerates p2-06-errno.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-06-errno.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-06-errno.tsv \
	--note 'sys/sys/errno.h=netbsd-11 keeping MINIX'\''s _SIGN (negative codes in servers) and its codes 200-217' \
	--note 'lib/libc/nls/C.msg=netbsd-11 (no RCS id): the two new errors and upstream'\''s wording fixes' \
	sys/sys/errno.h lib/libc/nls/C.msg lib/libc/gen/errlist.awk
