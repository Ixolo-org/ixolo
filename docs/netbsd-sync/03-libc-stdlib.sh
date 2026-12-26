#!/bin/sh
# Batch 03: lib/libc/stdlib (not malloc), common/lib/libc/stdlib, <stdlib.h>.
# Regenerates 03-libc-stdlib.tsv from the tree before the batch:
#   sh docs/netbsd-sync/03-libc-stdlib.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/03-libc-stdlib.tsv \
	--hold 'lib/libc/stdlib/jemalloc.c=MINIX malloc (jemalloc port); not resynced' \
	--hold 'lib/libc/stdlib/malloc.c=not built (USE_JEMALLOC); not resynced' \
	--hold 'lib/libc/stdlib/jemalloc.3=goes with jemalloc.c' \
	--note 'lib/libc/stdlib/Makefile.inc=__MINIX keeps its jemalloc.c selection (no external/bsd/jemalloc, no HAVE_JEMALLOC); aligned_alloc.c (ours, over posix_memalign) and cxa_thread_atexit.c in SRCS' \
	--note 'lib/libc/stdlib/aligned_alloc.c=MINIX implementation over posix_memalign, kept' \
	--note 'lib/libc/stdlib/cxa_thread_atexit.c=MINIX implementation (thread keys + atexit); NetBSD 1.1 needs __dl_cxa_refcount from ld.elf_so, which goes last' \
	--note 'lib/libc/stdlib/atexit.h=kept here; NetBSD moved it to lib/libc/include with __cxa_thread_atexit_used, which our cxa_thread_atexit.c does not use' \
	--note 'lib/libc/stdlib/exit.c=__minix: no __cxa_thread_run_atexit call (ours runs from atexit)' \
	--note 'lib/libc/stdlib/_env.c=__minix: libc still defines environ (no csu-common.h; keeps libc exports) and keeps an empty __libc_env_init (initfini.c calls it, libc exports it); guard environ==NULL in __scrubenv/memcpy and preserve errno on reallocarr success' \
	--note 'lib/libc/stdlib/hcreate.c=preserve errno on reallocarr success' \
	--note 'lib/libc/stdlib/merge.c=avoid 32-bit shift truncation on size_t in FASTCASE' \
	--note 'lib/libc/stdlib/posix_memalign.3=keeps the MINIX text for aligned_alloc' \
	--note 'lib/libc/stdlib/qsort.3=fix missing commas after mergesort and duplicate heapsort_r (should be mergesort_r)' \
	--note 'lib/libc/stdlib/qsort.c=namespace qsort_r as _qsort_r with weak alias under _LIBC (libnpfkern builds without _LIBC)' \
	--note 'lib/libc/stdlib/radixsort.c=preserve errno on reallocarr success' \
	--note 'lib/libc/stdlib/strfmon.c=upstream plus fixes: safe GET_NUMBER overflow check, left_prec==-1 wraparound, precision cap, nonfinite INFINITY/NAN handling, reset space_char per specifier' \
	--note 'lib/libc/stdlib/strtonum.c=distinguish too small vs too large when minval==maxval' \
	--note 'lib/libc/stdlib/system.c=__minix: keep vfork()/execve() until MINIX userland posix_spawn is hardened; preserve errno across signal restoration' \
	--note 'lib/libc/stdlib/getopt.c=moved to common/lib/libc/stdlib/getopt.c (1.2), as upstream' \
	--note 'lib/libc/stdlib/strtou.3=generated from strtoi.3 by Makefile.inc, as upstream' \
	--note 'include/stdlib.h=__minix: no hmac() prototype until lib/libc/hash/hmac.c is merged; new: qsort_r heapsort_r mergesort_r (libc 12.199)' \
	--note 'include/monetary.h=expose strfmon_l under POSIX.1-2008 / XOPEN 700 as well as _NETBSD_SOURCE' \
	--note 'sys/sys/rbtree.h=include <sys/stdint.h> for uintptr_t under strict standards' \
	--note 'tests/lib/libc/stdlib/Makefile=t_posix_memalign enabled (jemalloc); t_strfmon added; t_getenv_thread stays off' \
	--note 'tests/lib/libc/stdlib/t_getenv.c=add clearenv_null test for environ==NULL and errno preservation' \
	--note 'tests/lib/libc/stdlib/t_strfmon.c=new test covering strfmon/strfmon_l, E2BIG, nonfinite values, and space_char reset' \
	--note 'include/fenv.h=merged with this batch: t_strtod 1.39 tests __HAVE_FENV, which only the newer fenv.h defines (x86_64: same machine/fenv.h)' \
	--note 'tests/lib/libc/stdlib/t_mktemp.c=moved here from ../stdio, as upstream' \
	lib/libc/stdlib tests/lib/libc/stdlib include/stdlib.h include/monetary.h include/fenv.h \
	common/lib/libc/stdlib sys/sys/rbtree.h
