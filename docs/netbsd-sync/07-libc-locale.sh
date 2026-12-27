#!/bin/sh
# Batch 07: lib/libc/locale, citrus, iconv, share/locale, <locale.h>
# <langinfo.h> <uchar.h>, their tests, and what batches 01 and 04 held for
# the locale batch (strerror_r.c, t_strcoll, the ctype guard page).
# Regenerates 07-libc-locale.tsv from the tree before the batch:
#   sh docs/netbsd-sync/07-libc-locale.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/07-libc-locale.tsv \
	--note 'lib/libc/locale/newlocale.c=keeps the MINIX composite-name parser (one name per category, NUL-terminated, count checked), which already does what netbsd-11 fixes with __UNCONST and the NUL stores' \
	--note 'lib/libc/locale/Makefile.inc=netbsd-11 adds the uchar.h functions and the duplocale/freelocale/newlocale man pages; MINIX keeps getlocalename_l (POSIX 2024)' \
	--note 'lib/libc/locale/getlocalename_l.c=MINIX (POSIX 2024), not in netbsd-11: kept' \
	--note 'lib/libc/locale/getlocalename_l.3=MINIX (POSIX 2024), not in netbsd-11: kept' \
	--note 'lib/libc/citrus/citrus_module_builtin.c=MINIX: the citrus modules are linked in statically (Rules): kept' \
	--note 'lib/libc/citrus/citrus_module_builtin.h=MINIX: the citrus modules are linked in statically (Rules): kept' \
	--note 'include/uchar.h=added (C11 char8/16/32 conversions), with c8rtomb, c16rtomb, c32rtomb, mbrtoc8, mbrtoc16, mbrtoc32 and their man pages' \
	--note 'share/locale/ctype/en_US.UTF-8.src=Unicode 16 (was 2012); drops the t_vis strvis_overflow_mb mark' \
	--note 'share/locale/ctype/gen_ctype_utf8.pl=added: the generator for the UTF-8 ctype sources; not installed' \
	--note 'share/locale/locale.alias=brings C.UTF-8 (LC_CTYPE from en_US.UTF-8, the rest C), the default LANG in /etc/profile' \
	--note 'lib/libc/string/strerror_r.c=held in batch 01 for the errlist cache in the locale; merged here' \
	--note 'tests/lib/libc/string/t_strcoll.c=deferred in batch 01; added here' \
	--note 'lib/libc/gen/ctype_.c=held in batch 04: the ctype guard page; the shared libc builds with -D_CTYPE_DYNAMIC as on NetBSD' \
	--note 'lib/libc/gen/isctype.c=held in batch 04: ctype guard page' \
	--note 'lib/libc/gen/tolower_.c=held in batch 04: ctype guard page' \
	--note 'lib/libc/gen/toupper_.c=held in batch 04: ctype guard page' \
	--note 'include/iconv.h=1.7: iconv() takes char ** (POSIX) instead of const char **; no ABI change. Callers fixed as upstream did (libintl, nvi) plus minix/commands/localeprobe' \
	lib/libc/locale lib/libc/citrus lib/libc/iconv include/locale.h include/iconv.h \
	include/langinfo.h include/uchar.h tests/lib/libc/locale share/locale \
	lib/libc/string/strerror_r.c tests/lib/libc/string/t_strcoll.c \
	lib/libc/gen/ctype_.c lib/libc/gen/ctype_guard.h lib/libc/gen/isctype.c \
	lib/libc/gen/tolower_.c lib/libc/gen/toupper_.c \
	tests/lib/libc/gen/t_ctype.c tests/lib/libc/gen/h_ctype_abuse.c
