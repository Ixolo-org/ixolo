#!/bin/sh
# Phase 2, step 5: libc.so.13 (decided 2026-12-27, PHASE2.md decision 1 as
# changed in the session).  <signal.h> renames sigaction to
# __sigaction_siginfo and <unistd.h> renames dup3 to __dup3100, as netbsd-11
# does; libc drops __sigaction14 instead of keeping it as a compat alias, so
# the major goes from 12 to 13.  The plain names sigaction and dup3 stay as
# weak aliases (same struct, same semantics) for configure link tests.
# __NetBSD_Version__ becomes netbsd-11's 1101000000; dhcpcd keeps its old
# paths on MINIX where it tests the version for NetBSD kernel features.
# Regenerates p2-05-libc13.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-05-libc13.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-05-libc13.tsv \
	--note 'include/signal.h=sigaction -> __sigaction_siginfo as netbsd-11; MINIX keeps its pthread_kill and sigaddset/sigdelset parts' \
	--note 'include/unistd.h=dup3 -> __dup3100 as netbsd-11' \
	--note 'sys/sys/param.h=__NetBSD_Version__ 1101000000 (netbsd-11.1); the rest stays MINIX'\''s' \
	--note 'lib/libc/shlib_version=major 13, minor 0 (no compat aliases for the renamed symbols)' \
	include/signal.h include/unistd.h sys/sys/param.h lib/libc/shlib_version
