#!/bin/sh
# Phase 3, batch 5: libpthread 1.6, part 1 of 3 (the mechanical part).
# Everything from netbsd-11 except the pthread_cancel(3) rework
# (pthread.c 1.186/1.187, pthread_int.h 1.113/1.114, pthread_cond.c 1.78)
# and the pthread_cancelstub.c changes: those are parts 3 and 2, because
# MINIX delivers cancellation with signals and has to be ported onto them.
# tests/lib/libpthread is taken whole from netbsd-11 and runs on MINIX now.
# The *.expsym files are for netbsd-11's bsd.lib.mk symbol check, which our
# share/mk lacks (phase 6).
# Regenerates p3-05-libpthread.tsv from the tree before the batch:
#   sh docs/netbsd-sync/p3-05-libpthread.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p3-05-libpthread.tsv \
	--hold 'lib/libpthread/pthread_cancelstub.c=part 2 (sorted stubs, typeof, missing cancellation points)' \
	--hold 'lib/libpthread/pthread_cond.c=1.78 is the pthread_cancel rework (part 3)' \
	--note 'lib/libpthread/shlib_version=netbsd-11 (1.6, minor bump); set lists updated, 1.4 marked obsolete' \
	--note 'lib/libpthread/pthread.c=1.185 (already ours through the netbsd-10 pullups) plus the 1.188 __libc_thr_detach/__libc_thr_join aliases; 1.186/1.187 (pthread_cancel rework) wait for part 3; RCS id left at 1.181.2.3' \
	--note 'lib/libpthread/pthread_int.h=1.112 (<machine/lwp_private.h>); 1.113/1.114 (pthread_cancel rework) wait for part 3' \
	--note 'lib/libpthread/Makefile=netbsd-11 plus the MINIX blocks (libc/stdlib include path, pthread_pshared.c, our sem.c)' \
	--note 'lib/libpthread/pthread_once.c=netbsd-11; under __minix membar_acquire/membar_release are membar_consumer/membar_producer (libc does not export the new names yet; same barriers on x86)' \
	--note 'lib/libpthread/pthread.h=netbsd-11: pthread_detach, pthread_join and pthread_attr_{init,setdetachstate,destroy} map to the __libc_thr_* stubs libc already has' \
	--note 'sys/arch/x86/include/lwp_private.h=added from netbsd-11; __lwp_getprivate_fast() moved here from amd64 <machine/mcontext.h>' \
	--note 'sys/arch/amd64/include/lwp_private.h=added from netbsd-11' \
	--note 'libexec/ld.elf_so/tls.c=includes <machine/lwp_private.h>, as in netbsd-11' \
	--note 'tests/lib/libpthread/Makefile=netbsd-11; t_compat_cancel left out on MINIX (NetBSD compat syscalls)' \
	--note 'tests/lib/libpthread/weak/Makefile=netbsd-11; MINIX sets LDSTATIC=-dynamic before bsd.prog.mk reads it' \
	lib/libpthread tests/lib/libpthread \
	sys/arch/x86/include/lwp_private.h sys/arch/amd64/include/lwp_private.h
