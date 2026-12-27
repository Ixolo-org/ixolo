#!/bin/sh
# Batch 13: lib/libc/sys (NetBSD's syscall man pages and glue).  MINIX
# builds its system calls from minix/lib/libc/sys, which this batch leaves
# alone; on MINIX lib/libc/sys/Makefile.inc only adds _minix_posix_stubs.c,
# cpuset.c and seven man pages.  Regenerates 13-libc-sys.tsv from the tree
# before the batch:
#   sh docs/netbsd-sync/13-libc-sys.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/13-libc-sys.tsv \
	--note 'lib/libc/sys/Makefile.inc=upstream 1.259 with the MINIX blocks kept: the new wrappers (accept4, eventfd, ppoll, ...) and man pages are in the !__MINIX branches only (epoll is not wired into Makefile.inc upstream either)' \
	--note 'lib/libc/sys/pipe.2=taken from netbsd-11 with O_CLOFORK noted as not currently implemented on MINIX' \
	--note 'lib/libc/sys/execve.2=upstream text plus the MINIX ENOEXEC wording (malformed headers or segments, alignment or layout), from the static-PIE work; MINIX date kept' \
	--note 'lib/libc/sys/kqueue.2=not merged: kqueue changes need a decision first (HANDOFF)' \
	--note 'lib/libc/sys/__sigaction_siginfo.c=added, not built on MINIX (the sigaction rename comes with libc.so.13, phase 2)' \
	--note 'lib/libc/sys/Lint___sigaction_siginfo.c=added, not built on MINIX' \
	--note 'lib/libc/sys/_minix_posix_stubs.c=MINIX only' \
	lib/libc/sys
