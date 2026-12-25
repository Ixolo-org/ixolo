#!/bin/sh
# Batch 05: lib/libc/time (tzcode 2013e -> 2025b), <time.h>, <tzfile.h> and
# their tests.  Regenerates 05-libc-time.tsv from the tree before the batch:
#   sh docs/netbsd-sync/05-libc-time.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/05-libc-time.tsv \
	--note 'lib/libc/time/localtime.c=ctime, ctime_r and ctime_rz moved to asctime.c upstream, so the __minix _LIBMINC guard around them (libminc builds only localtime.o) is gone; __minix takes the NetBSD lock and the tzname/timezone definitions, a plain no-op lock without _REENTRANT (our empty rwlock_wrlock() cannot sit in (x, 0)), and O_REGULAR 0 (no O_REGULAR until the headers phase; NetBSD also skips the stat() check)' \
	--note 'lib/libc/time/private.h=__minix wherever upstream tests __NetBSD__ (MINIX does not define it): the sys_ renames, STD_INSPIRED, HAVE_DECL_TIMEGM, TM_GMTOFF/TM_ZONE, the timezone_t declarations; the _LIBC block (tzset_unlocked, __lcl_lock) also for libminc, which builds localtime.c without _LIBC' \
	--note 'lib/libc/time/strftime.c=__minix keeps %+ as the locale date format (c_fmt) instead of the fixed "%a %b %e %H:%M:%S %Z %Y"; includes sys/param.h as NetBSD does' \
	--note 'lib/libc/time/asctime.c=__minix publishes asctime_r and ctime_r, as NetBSD does' \
	--note 'include/time.h=keeps CLOCKS_PER_SEC 1000000 (headers phase) and the MINIX clock_getcpuclockid prototype; __minix hides clock_getcpuclockid2, which MINIX lacks' \
	--note 'lib/libc/time/Makefile=tzcode distribution file, no ID: taken from netbsd-11' \
	--note 'lib/libc/time/NEWS=tzcode distribution file, no ID: taken from netbsd-11' \
	--note 'lib/libc/time/README=tzcode distribution file, no ID: taken from netbsd-11' \
	--note 'lib/libc/time/Theory=tzcode distribution file, no ID: taken from netbsd-11' \
	--note 'lib/libc/time/leapseconds.awk=tzcode distribution file, no ID: taken from netbsd-11' \
	--note 'lib/libc/time/tz-art.htm=renamed tz-art.html upstream: removed' \
	--note 'lib/libc/time/tz-link.htm=renamed tz-link.html upstream: removed' \
	--note 'lib/libc/time/version.h=replaced by version, which usr.sbin/zic and zdump already read: removed' \
	--note 'lib/libc/time/version=added (2025b): usr.sbin/zic and zdump read TZVERSION from it' \
	--note 'lib/libc/time/CONTRIBUTING=added (tzcode distribution file)' \
	--note 'lib/libc/time/LICENSE=added (tzcode distribution file)' \
	--note 'lib/libc/time/SECURITY=added (tzcode distribution file)' \
	--note 'lib/libc/time/calendars=added (tzcode distribution file)' \
	--note 'lib/libc/time/theory.html=added (tzcode distribution file)' \
	--note 'lib/libc/time/tz-art.html=added (tzcode distribution file)' \
	--note 'lib/libc/time/tz-how-to.html=added (tzcode distribution file)' \
	--note 'lib/libc/time/tz-link.html=added (tzcode distribution file)' \
	--note 'lib/libc/compat/time/compat_asctime.c=added: the compat ctime_r/ctime_rz moved here with ctime' \
	lib/libc/time include/time.h include/tzfile.h tests/lib/libc/time \
	lib/libc/compat/time lib/libc/compat/include/time.h lib/libc/compat/gen/compat_timezone.c
