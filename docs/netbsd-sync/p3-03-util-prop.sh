#!/bin/sh
# Phase 3, batch 3: libutil, libprop (with common/lib/libprop and its
# headers), libexecinfo and librmt.
# libkvm waits for the remaining phase 2 headers (x86 pte.h names,
# P_WAITSTATUS in sys/proc.h); libtelnet moves to the userland phase with
# usr.bin/telnet and libexec/telnetd (netbsd-11 changes the Encrypt*
# signatures they call).  The *.expsym files are for netbsd-11's
# bsd.lib.mk symbol check, which our share/mk lacks (phase 6).
# Regenerates p3-03-util-prop.tsv from the tree before the batch:
#   sh docs/netbsd-sync/p3-03-util-prop.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p3-03-util-prop.tsv \
	--note 'lib/libutil/opendisk.c=netbsd-11; under __minix no raw partition, no r prefix and no partition-letter names, as before' \
	--note 'lib/libutil/getfsspecname.c=netbsd-11 (ROOT. via kern.root_device, which the MIB server has) plus the MINIX UUID= lookup' \
	--note 'lib/libutil/shlib_version=netbsd-11 (7.25); set lists updated, 7.23 marked obsolete' \
	--note 'include/util.h=netbsd-11: the strpct_r/strspct_r/strpct_round and STRPCT_* declarations are no longer hidden, libutil has them now' \
	--note 'lib/libprop/shlib_version=netbsd-11 (1.3); set lists updated, 1.1 marked obsolete' \
	--note 'common/lib/libprop/prop_object_impl.h=netbsd-11; MINIX keeps the single-threaded (tool) locking and __unused' \
	--note 'common/lib/libprop/prop_object.c=netbsd-11 (the MINIX file-mapping workaround went with the code it patched)' \
	--note 'common/lib/libprop/prop_dictionary.c=netbsd-11 (fixes the unused-variable and locking issues MINIX patched)' \
	--note 'common/lib/libprop/prop_rb.c=removed (gone upstream)' \
	--note 'common/lib/libprop/prop_rb_impl.h=removed (gone upstream)' \
	--note 'common/include/prop/proplib.h=netbsd-11; the MINIX compatibility macros for the new proplib names are gone, libprop has the real functions' \
	--note 'lib/libexecinfo/unwind.h=removed (gone upstream; <unwind.h> comes from the compiler)' \
	--note 'lib/libexecinfo/symbol.h=added (backtrace.c includes it)' \
	--note 'lib/libexecinfo/symbol_hppa.c=not added: hppa only' \
	lib/libutil lib/libprop lib/libexecinfo lib/librmt \
	common/lib/libprop common/include/prop include/util.h
