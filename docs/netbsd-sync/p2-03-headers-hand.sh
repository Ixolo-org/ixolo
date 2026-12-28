#!/bin/sh
# Phase 2, step 3: the hand merges that keep MINIX's parts (PHASE2.md).
# Regenerates p2-03-headers-hand.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-03-headers-hand.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).
#
# include/Makefile and sys/sys/Makefile are not in this step: netbsd-11's
# INCS lists install kernel headers MINIX does not have and drop ones it
# keeps, so they go with the kernel-only headers (PHASE2 step 12).

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-03-headers-hand.tsv \
	--note 'sys/sys/cdefs.h=netbsd-11 keeping MINIX'\''s __dso_protected as default visibility (GNU ld rejects protected exported data with copy relocations); netbsd-11'\''s __lint__ condition added; __has_builtin fallback added for ssp.h' \
	--note 'include/assert.h=kept MINIX'\''s static_assert: C11 to C17 only, never C++ or C23, where it is a keyword (netbsd-11 also defines it for C23 and C++)' \
	--note 'sys/sys/signal.h=netbsd-11 keeping SIGRTMAX 62 and __SIGCANCEL 63 (decided 2026-12-27) and SA_SIGINFO on amd64 only; SA_NOCLDWAIT stays visible as before, though PM ignores it' \
	--note 'include/signal.h=netbsd-11 except sigaction(): still __sigaction14 until the libc.so.13 step renames it to __sigaction_siginfo; __sigaction_siginfo and __sigtramp_check_np behind !__minix' \
	--note 'sys/sys/mman.h=netbsd-11 plus MINIX'\''s MAP_UNINITIALIZED..MAP_USERMEM; unimplemented PROT_MPROTECT*, MAP_REMAPDUP, MFD_*, and memfd_create() behind !__minix' \
	--note 'sys/sys/wait.h=netbsd-11, with wait6() behind !__minix: PM has waitid() and wait4() but no wait6() yet; WOPTSCHECKED is gone, so trace lists it only if defined' \
	--note 'include/ssp/ssp.h=netbsd-11, but under __minix keeps the __ssp_protected_<fun> renaming declaration: without it clang sees the read/readlink/getcwd wrappers as trivially recursive and never emits them (test 139)' \
	--note 'include/Makefile=kept (PHASE2 step 12)' \
	--note 'sys/sys/Makefile=kept (PHASE2 step 12)' \
	sys/sys/cdefs.h include/ssp/ssp.h include/assert.h sys/sys/poll.h \
	include/sched.h sys/sys/mman.h sys/sys/ttycom.h sys/sys/wait.h \
	include/time.h sys/sys/time.h include/signal.h sys/sys/signal.h \
	include/Makefile sys/sys/Makefile
