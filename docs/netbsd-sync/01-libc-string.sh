#!/bin/sh
# Batch 01: lib/libc/string and what it builds from common/lib/libc.
# Regenerates 01-libc-string.tsv from the tree before the batch:
#   sh docs/netbsd-sync/01-libc-string.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/01-libc-string.tsv \
	--hold 'lib/libc/string/strerror_r.c=1.6 needs the errlist cache in the locale (loc->cache->errlistp); goes with locale/' \
	--hold "lib/libc/string/strerror_ss.c=not added: only NetBSD's jemalloc calls it; its range check is wrong (num >= 0 || num < sys_nerr)" \
	--hold 'tests/lib/libc/string/t_strcoll.c=goes with locale/' \
	--note 'common/lib/libc/string/memset2.c=needs __register_t (machine/types.h, phase 2); not built on any MINIX target' \
	--note 'common/lib/libc/arch/x86_64/string/memcmp.S=deleted; the x86_64 kernel now builds memcmp.c' \
	--note 'common/lib/libc/arch/x86_64/string/bcmp.S=deleted' \
	--note 'lib/libc/string/memmem.c=deleted; NetBSD moved it to common/lib/libc/string (musl two-way)' \
	--note 'common/lib/libc/string/memmem.c=added' \
	--note 'common/lib/libc/string/ffsl.c=added' \
	--note 'common/lib/libc/string/ffsll.c=added' \
	--note 'common/lib/libc/string/strchrnul.c=added' \
	--note 'lib/libc/string/mempcpy.c=added' \
	--note 'lib/libc/string/wmempcpy.c=added' \
	--note 'lib/libc/string/wcsnlen.c=added' \
	--note 'lib/libc/string/strncpy.3=added' \
	--note 'tests/lib/libc/string/t_strchrnul.c=added' \
	--note 'tests/lib/libc/string/Makefile=resolved: kept our t_stpcpy t_index t_rindex t_strndup t_strtok t_wcs*, added t_strchrnul' \
	--note 'include/string.h=adds mempcpy strchrnul memset_explicit; POSIX-2024 guards' \
	--note 'include/strings.h=adds ffsl ffsll' \
	--note 'include/wchar.h=adds wcsnlen wmempcpy' \
	lib/libc/string common/lib/libc/string \
	common/lib/libc/arch/x86_64/string lib/libc/arch/x86_64/string \
	tests/lib/libc/string include/string.h include/strings.h include/wchar.h
