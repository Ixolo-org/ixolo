#!/bin/sh
# Batch 08: lib/libc/compat and <dirent.h>.  Regenerates 08-libc-compat.tsv
# from the tree before the batch:
#   sh docs/netbsd-sync/08-libc-compat.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/08-libc-compat.tsv \
	--note 'include/dirent.h=taken from netbsd-11: MINIX already had the POSIX.1-2008 alphasort/scandir signatures (struct dirent **, __alphasort30/__scandir30); upstream adds the _XOPEN_SOURCE >= 700 visibility' \
	--note 'lib/libc/compat/gen/Makefile.inc=MINIX builds a subset of the compat wrappers (old NetBSD ABIs it never shipped); upstream ID, MINIX SRCS kept. compat___getmntinfo13.c waits for the statvfs __*90 rename (phase 2)' \
	--note 'lib/libc/compat/sys/Makefile.inc=MINIX builds a subset (most wrap syscalls MINIX does not have); upstream ID, MINIX SRCS kept. compat_dup3.c, compat_statvfs.c and compat___fhstatvfs*.c wait for the dup3/statvfs renames (phase 2)' \
	--note 'lib/libc/compat/gen/compat_opendir.c=kept at 1.1: 1.2 needs <compat/sys/statvfs.h> and __fstatvfs190 from the statvfs rename (phase 2)' \
	--note 'lib/libc/compat/include/errno.h=added: included by compat_errlist.c from netbsd-11' \
	--note 'lib/libc/compat/include/extern.h=added: included by compat_syslog.c and __cmsg_alignbytes.c from netbsd-11' \
	--note 'lib/libc/compat/include/sched.h=added: included by compat_sched.c from netbsd-11' \
	--note 'lib/libc/compat/gen/compat___getmntinfo13.c=not added: needs the statvfs __*90 rename (phase 2)' \
	--note 'lib/libc/compat/sys/compat_dup3.c=not added: needs the dup3 __dup3100 rename (phase 2)' \
	--note 'lib/libc/compat/sys/compat_statvfs.c=not added: needs the statvfs __*90 rename (phase 2)' \
	--note 'lib/libc/compat/sys/compat___fhstatvfs140.c=not added: MINIX has no fhstatvfs' \
	--note 'lib/libc/compat/sys/compat___fhstatvfs40.c=not added: MINIX has no fhstatvfs' \
	--note 'lib/libc/compat/sys/compat___sigaction14_sigtramp.c=not added: needs the sigaction __sigaction_siginfo rename (phase 2)' \
	--note 'sys/compat/sys/resource.h=taken from netbsd-11: rusage_to_rusage50 is an inline here now; it also copies ru_last, which the old libc copy missed' \
	--note 'sys/compat/sys/time_types.h=taken from netbsd-11: needed by resource.h (string.h); the converters zero the old structures first' \
	--note 'lib/libc/compat/sys/compat_getrusage.c=netbsd-11 plus a __minix definition of __rusage_to_rusage50, which libc exported: no symbol is removed' \
	lib/libc/compat include/dirent.h sys/compat/sys/resource.h sys/compat/sys/time_types.h
