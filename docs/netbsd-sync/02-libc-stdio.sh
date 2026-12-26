#!/bin/sh
# Batch 02: lib/libc/stdio and <stdio.h>.
# Regenerates 02-libc-stdio.tsv from the tree before the batch:
#   sh docs/netbsd-sync/02-libc-stdio.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/02-libc-stdio.tsv \
	--note 'lib/libc/stdio/Makefile.inc=keeps -DWIDE_DOUBLE (__MINIX): netbsd-11 defines it in lib/libc/include/extern.h 1.32, ours is 1.23; drop it when extern.h is merged' \
	--note 'lib/libc/stdio/local.h=__minix: O_REGULAR is O_NONBLOCK (VFS has no O_REGULAR); defines __STDIO_CHECK_REGULAR' \
	--note 'lib/libc/stdio/fopen.c=__STDIO_CHECK_REGULAR: keeps the fstat check after the open for the f mode' \
	--note 'lib/libc/stdio/freopen.c=__STDIO_CHECK_REGULAR: keeps the fstat check after the open for the f mode' \
	--note 'lib/libc/stdio/fdopen.c=f mode checks O_NONBLOCK, as before (see local.h)' \
	--note 'lib/libc/stdio/flags.c=f sets O_NONBLOCK, as before (see local.h); l (O_NOFOLLOW) is new' \
	--note 'tests/lib/libc/stdio/t_fopen.c=__minix: no modctl; compat_10 is never present (fopen_nullptr runs, the compat10 case skips); fopen_symlink accepts ELOOP (POSIX; NetBSD returns EFTYPE)' \
	--note 'tests/lib/libc/stdio/t_fmemopen.c=__minix: built as an ATF test (was a plain program; 1.7 needs ATF_CHECK_MSG)' \
	--note 'lib/libc/stdio/findfp.c=MINIX changes (_LIBMINC, __kernel__); upstream unchanged, kept' \
	--note 'lib/libc/stdio/printf_l.3=added' \
	--note 'lib/libc/stdio/scanf_l.3=added' \
	--note 'tests/lib/libc/stdio/Makefile=kept t_mktemp: NetBSD moved it to ../stdlib; it moves with the stdlib batch' \
	--note 'tests/lib/libc/stdio/t_mktemp.c=kept until the stdlib batch (moved there upstream)' \
	--note 'tests/lib/libc/stdio/t_intr.sh=added, with h_intr h_makenumbers h_testnumbers' \
	--note 'tests/lib/libc/stdio/h_intr.c=added' \
	--note 'tests/lib/libc/stdio/h_makenumbers.c=added' \
	--note 'tests/lib/libc/stdio/h_testnumbers.c=added' \
	--note 'include/stdio.h=layout of FILE unchanged; P_tmpdir is /tmp/; C99 functions visible under C99 (__STDIO_C99_FEATURES)' \
	lib/libc/stdio tests/lib/libc/stdio include/stdio.h
