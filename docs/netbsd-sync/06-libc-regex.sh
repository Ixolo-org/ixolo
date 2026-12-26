#!/bin/sh
# Batch 06: lib/libc/regex, <regex.h> and their tests.  Regenerates
# 06-libc-regex.tsv from the tree before the batch:
#   sh docs/netbsd-sync/06-libc-regex.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/06-libc-regex.tsv \
	--note 'include/regex.h=the MINIX change (REG_GNU) is upstream now; REG_ENOSYS is renamed REG_ILLSEQ (same value, no MINIX user); regnsub and regasub are declared' \
	--note 'lib/libc/regex/cclass.h=removed upstream (regcomp.c uses wctype now); only nvi has its own copy: removed' \
	--note 'lib/libc/regex/regsub.c=added: regnsub and regasub, new in libc (12.202), with their regex.3 links' \
	--note 'tests/lib/libc/regex/Makefile=taken from netbsd-11: t_exhaust, which MINIX built outside the ATF run because it broke the run, passes with this regex, so it runs under ATF again; adds t_regex_binary' \
	--note 'tests/lib/libc/regex/t_regex_binary.c=added, with its set-list entries' \
	--note 'tests/lib/libc/regex/README=test data, no ID: identical' \
	--note 'tests/lib/libc/regex/data/meta.in=test data, no ID: taken from netbsd-11 (the legacy escape case is commented out)' \
	--note 'tests/lib/libc/regex/data/repet_bounded.in=test data, no ID: taken from netbsd-11 (unclosed bounds are errors now)' \
	--note 'tests/lib/libc/regex/data/repet_multi.in=test data, no ID: taken from netbsd-11' \
	--note 'tools/compat/regex.h=a copy of include/regex.h 1.13 (hence no-base); taken from netbsd-11 (1.6), which includes ../../include/regex.h, so host tools build the same regex as libc' \
	--note 'tests/lib/libc/regex/data/att/README=test data, no ID: taken from netbsd-11' \
	include/regex.h lib/libc/regex tests/lib/libc/regex tools/compat/regex.h
