#!/bin/sh
# Phase 3, batch 6: libpthread, part 2 of 3: pthread_cancelstub.c, plus
# the membar_acquire()/membar_release() barriers part 1 worked around.
# pthread_cancelstub.c is netbsd-11's 1.51 (sorted stubs, __typeof
# declarations, restrict, accept4(2) and tcdrain(3) as cancellation
# points) with the MINIX blocks put back.  On MINIX, TESTCANCEL keeps
# testing the plain pt_cancel flag until the pthread_cancel(3) rework
# (part 3) makes it a word of PT_CANCEL_* bits.
# Regenerates p3-06-libpthread.tsv from the tree before the batch:
#   sh docs/netbsd-sync/p3-06-libpthread.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p3-06-libpthread.tsv \
	--hold 'lib/libpthread/pthread_cond.c=1.78 is the pthread_cancel rework (part 3)' \
	--note 'lib/libpthread/pthread_cancelstub.c=netbsd-11 1.51 plus the MINIX blocks: CANCELPOINT_ENTER/LEAVE (signal-based cancellation), preadv/pwritev, the MINIX sigwait loop, ppoll alias; aio_suspend, fsync_range, recvmmsg, sendmmsg left out (no such calls); accept4 calls _sys_accept4 (no paccept system call); TESTCANCEL tests the pre-rework pt_cancel flag until part 3' \
	--note 'common/lib/libc/arch/x86_64/atomic/atomic.S=netbsd-11 1.31.2.1 (ours was 1.17, unmodified): adds membar_acquire, membar_release, atomic_or_64' \
	--note 'sys/sys/atomic.h=netbsd-11: membar_acquire/membar_release no longer hidden under __minix' \
	--note 'lib/libpthread/pthread_once.c=netbsd-11 (the part 1 stand-ins are gone)' \
	--note 'lib/libc/string/strerror_r.c=netbsd-11 (the membar_exit stand-in is gone)' \
	--note 'tests/lib/libc/membar=added from netbsd-11 (t_dekker, t_seqlock, t_spinlock)' \
	lib/libpthread common/lib/libc/arch/x86_64/atomic/atomic.S sys/sys/atomic.h \
	lib/libc/string/strerror_r.c tests/lib/libc/membar
