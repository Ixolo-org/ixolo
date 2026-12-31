#!/bin/sh
# Phase 3, batch 2: libterminfo, libcurses, libedit, libform, libmenu, with
# the tic that uses libterminfo's private interface (also built as a host
# tool).  The library majors follow netbsd-11 as decided on 2026-12-31:
# libcurses 9, libterminfo 2, libform 8, libmenu 8 (libedit stays 3.1); the
# old .so lines are marked obsolete, no compatibility copies.
# Regenerates p3-02-curses.tsv from the tree before the batch:
#   sh docs/netbsd-sync/p3-02-curses.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p3-02-curses.tsv \
	--note 'lib/libterminfo/term.c=netbsd-11, keeping the MINIX database path /usr/share/terminfo/terminfo' \
	--note 'lib/libterminfo/term_private.h=netbsd-11 (it defines TERMINFO_VDELIM now; the local copy goes)' \
	--note 'lib/libedit/chartype.h=netbsd-11 inside the existing __minix guard' \
	--note 'lib/libcurses/tscroll.c=netbsd-11, keeping the DEBUG-only strlen() hoist (sign-compare)' \
	--note 'lib/libcurses/Makefile=netbsd-11 (PSD.doc is no longer a SUBDIR; fileio.h is generated)' \
	--note 'lib/libcurses/fileio.h=removed: generated from shlib_version now' \
	--note 'lib/libcurses/curses_insertch.3=removed upstream (curses_insch.3); set-list line marked obsolete' \
	--note 'lib/libcurses/PSD.doc/ex2.c=netbsd-11 (documentation, not built)' \
	--note 'usr.bin/tic/tic.c=netbsd-11 with the MINIX size_t cast in one printf' \
	--note 'usr.bin/tset=not added: tset is not in the MINIX tree' \
	lib/libterminfo lib/libcurses lib/libedit lib/libform lib/libmenu \
	usr.bin/tic usr.bin/infocmp usr.bin/tput tools/tic
