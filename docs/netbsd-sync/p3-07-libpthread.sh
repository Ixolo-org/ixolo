#!/bin/sh
# Phase 3, batch 7: libpthread, part 3 of 3: the pthread_cancel(3) rework
# (pt_cancel as an atomic word of PT_CANCEL_* bits), pthread.c 1.187.2.1
# and pthread_cond.c 1.78.
# Regenerates p3-07-libpthread.tsv from the tree before the batch:
#   sh docs/netbsd-sync/p3-07-libpthread.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p3-07-libpthread.tsv \
	--note 'lib/libpthread/pthread.c=netbsd-11 cancel rework; MINIX still delivers asynchronous cancellation, and that of a thread in a cancellation point, with __SIGCANCEL, decided from the pt_cancel word; __libc_thr_cancelp() returns NULL while disabled or asynchronous so that libc (unchanged) tests the word for nonzero' \
	--note 'lib/libpthread/pthread_cond.c=netbsd-11 1.78 plus the MINIX blocks (process-shared, lazy magic, EINTR variant for sem_wait)' \
	--note 'lib/libpthread/pthread_int.h=netbsd-11 pt_cancel word; the MINIX fields and process-shared objects stay' \
	--note 'lib/libpthread/pthread_cancelstub.c=netbsd-11 TESTCANCEL; MINIX CANCELPOINT_ENTER/LEAVE test the word' \
	--note 'tests/lib/libpthread/t_cancellation.c=netbsd-11 but cancelself_async and notestcancel_loop_async do not expect lib/59135 on MINIX, which carries out asynchronous cancellation' \
	lib/libpthread tests/lib/libpthread/t_cancellation.c
