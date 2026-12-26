#!/bin/sh
# Batch 04: lib/libc/gen, lib/libc/include, common/lib/libc/gen and their tests.
# Regenerates 04-libc-gen.tsv from the tree before the batch:
#   sh docs/netbsd-sync/04-libc-gen.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/04-libc-gen.tsv \
	--hold 'lib/libc/gen/arc4random.c=1.50 needs minherit(MAP_INHERIT_ZERO) and kern.entropy.epoch; MINIX has neither. Kept with its __minix changes' \
	--hold 'lib/libc/gen/alphasort.c=MINIX POSIX scandir (__LIBC12_SOURCE__ compat); NetBSD does it in compat/gen: with the compat batch' \
	--hold 'lib/libc/gen/scandir.c=as alphasort.c' \
	--hold 'lib/libc/gen/initdir.c=as alphasort.c (alphasort_cmp)' \
	--hold 'lib/libc/gen/sysconf.c=MINIX values from PM, SCHED, IPC and librt; upstream cases would duplicate them' \
	--hold 'lib/libc/gen/sysctl.c=needs netbsd-11 sys/sysctl.h, the interface to the MIB server: headers phase' \
	--hold 'lib/libc/gen/posix_spawn_fileactions.c=addchdir/addfchdir need sys/spawn.h and MINIX posix_spawn (minix/lib/libc/sys) to run them' \
	--hold 'lib/libc/gen/ctype_.c=ctype guard page (ctype_guard.h): locale batch' \
	--hold 'lib/libc/gen/isctype.c=ctype guard page: locale batch' \
	--hold 'lib/libc/gen/tolower_.c=ctype guard page: locale batch' \
	--hold 'lib/libc/gen/toupper_.c=ctype guard page: locale batch' \
	--hold 'common/lib/libc/gen/radixtree.c=1.34 needs sys/sys/radixtree.h update (headers phase)' \
	--hold 'tests/lib/libc/gen/posix_spawn/Makefile=goes with posix_spawn_fileactions.c (t_spawn uses addchdir); not in MINIX sets anyway' \
	--hold 'tests/lib/libc/gen/posix_spawn/h_fileactions.c=goes with posix_spawn_fileactions.c (t_spawn uses addchdir); not in MINIX sets anyway' \
	--hold 'tests/lib/libc/gen/posix_spawn/h_spawn.c=goes with posix_spawn_fileactions.c (t_spawn uses addchdir); not in MINIX sets anyway' \
	--hold 'tests/lib/libc/gen/posix_spawn/h_spawnattr.c=goes with posix_spawn_fileactions.c (t_spawn uses addchdir); not in MINIX sets anyway' \
	--hold 'tests/lib/libc/gen/posix_spawn/t_fileactions.c=goes with posix_spawn_fileactions.c (t_spawn uses addchdir); not in MINIX sets anyway' \
	--hold 'tests/lib/libc/gen/posix_spawn/t_spawn.c=goes with posix_spawn_fileactions.c (t_spawn uses addchdir); not in MINIX sets anyway' \
	--hold 'tests/lib/libc/gen/posix_spawn/t_spawnattr.c=goes with posix_spawn_fileactions.c (t_spawn uses addchdir); not in MINIX sets anyway' \
	--note 'lib/libc/gen/Makefile.inc=__MINIX SRCS: no getentropy.c (minix/lib/libc/sys has it; KERN_ARND unsupported), no waitid.c (MINIX has its own waitid in PM; the upstream one needs wait6), no exect.c; adds syslog_ss.c xsyslog.c signalname.c signalnext.c signalnumber.c timespec_get.c timespec_getres.c; no getutline/pututline links' \
	--note 'lib/libc/gen/vis.c=merged by hand: 1.75.2.1 is 1.75 plus a netbsd-10 pullup that 1.88 contains; took 1.88 and kept the __minix MB_LEN_MAX guard' \
	--note 'lib/libc/gen/syslog.c=split upstream into syslog.c, syslog_ss.c, xsyslog.c; __minix keeps the syslog_mutex guards (reentrant.h has no stubs without _REENTRANT)' \
	--note 'lib/libc/include/reentrant.h=keeps the MINIX _REENTRANT split; upstream include guard replaces the MINIX double-inclusion hack' \
	--note 'lib/libc/gen/getprogname.c=__minix: libc still defines __progname (exported; no csu-common.h)' \
	--note 'lib/libc/gen/setproctitle.c=__minix: libc still defines __ps_strings (exported; no csu-common.h)' \
	--note 'lib/libc/include/namespace.h=__minix: no syscall/waitid/getentropy/paccept mappings (MINIX defines _syscall and the waitid message field, and its own getentropy/paccept have no alias); keeps fhstatvfs/fstatvfs/statvfs, which minix/lib/libc/sys uses' \
	--note 'lib/libc/gen/getlogin.c=__minix: __logname_valid stays global (libc exported it)' \
	--note 'bin/kill/kill.c=__minix uses the new libc signalname/signalnumber/signalnext instead of static copies (whose signalnext never returned the -1 kill checks for)' \
	--note 'usr.sbin/syslogd/syslogd.c=one hunk of upstream bfbe244aea7: LOG_MAKEPRI is gone from sys/syslog.h (it double-shifted the facility, PR lib/57172)' \
	--note 'lib/libc/include/extern.h=1.32 defines WIDE_DOUBLE: stdio/Makefile.inc drops its -DWIDE_DOUBLE' \
	--note 'include/signal.h=only the signalname/signalnext/signalnumber prototypes (1.60 renames sigaction: headers phase)' \
	--note 'include/time.h=only timespec_get/timespec_getres and TIME_UTC/TIME_MONOTONIC (1.56 changes CLOCKS_PER_SEC: headers phase)' \
	--note 'sys/sys/signal.h=only the bsd_signal prototype' \
	--note 'sys/sys/cdefs.h=only __sysloglike' \
	--note 'tests/Makefile.inc=adds -I${TOOLSSRCDIR} for h_macros.h, as upstream' \
	--note 'tests/lib/libc/gen/Makefile=no t_arc4random, t_ctype, h_ctype_abuse (held features)' \
	--note 'lib/libc/string/strerror_ss.c=added (syslog_ss uses it); __minix fixes the range check (upstream || indexes sys_errlist out of range)' \
	lib/libc/gen lib/libc/include common/lib/libc/gen tests/lib/libc/gen \
	include/glob.h sys/sys/syslog.h tests/h_macros.h lib/libc/string/strerror_ss.c bin/kill/kill.c \
	usr.sbin/syslogd/syslogd.c
