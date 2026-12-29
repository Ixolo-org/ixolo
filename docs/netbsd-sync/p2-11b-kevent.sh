#!/bin/sh
# Phase 2, step 11b: kqueue (decided 2026-12-29, option B).  netbsd-11's
# struct kevent has uint64_t ext[4] (72 bytes), kevent() is __kevent100,
# and there are EVFILT_FS (7) and EVFILT_EMPTY (9).  The VFS_KEVENT request
# carries the element size; a request without one (the libc in binaries
# built before) uses the old 40-byte layout.  VFS passes ext[2..3] through
# and leaves ext[0..1] 0; EVFILT_FS and EVFILT_EMPTY are refused (EINVAL),
# like the other filters MINIX does not implement.
# Regenerates p2-11b-kevent.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-11b-kevent.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-11b-kevent.tsv \
	--note 'lib/libc/sys/kqueue.2=netbsd-11, keeping the MINIX notes (EVFILT_PROC exit, BUGS: EV_CLEAR on sockets)' \
	sys/sys/event.h lib/libc/sys/kqueue.2
