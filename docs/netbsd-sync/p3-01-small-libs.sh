#!/bin/sh
# Phase 3, batch 1: the small libraries outside libc (libcrypt, libintl,
# libpci, libwrap, i18n_module, lua modules, libz, libbz2).
# libform and libmenu bump their major (6 -> 8) with libcurses; they wait
# for the curses batch.  The *.expsym files are used by netbsd-11's
# bsd.lib.mk symbol check, which our share/mk lacks (phase 6).
# Regenerates p3-01-small-libs.tsv from the tree before the batch:
#   sh docs/netbsd-sync/p3-01-small-libs.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p3-01-small-libs.tsv \
	--note 'lib/libcrypt/Makefile=netbsd-11; argon2 stays off (MKARGON2 unset, external/apache2/argon2 not imported)' \
	--note 'lib/libcrypt/crypt-argon2.c=not added: argon2 is off' \
	--note 'lib/libcrypt/namespace.h=added (the Makefile includes it)' \
	--note 'lib/libcrypt/pw_gensalt.3=added' \
	--note 'lib/libwrap/Makefile=netbsd-11; -lblocklist under !__MINIX (no blocklistd yet)' \
	--note 'lib/libwrap/hosts_access.c=netbsd-11; the blocklist hook is a no-op under __minix (no blocklistd yet)' \
	--note 'lib/libwrap/expandm.c=added (diag.c uses it)' \
	--note 'lib/libwrap/expandm.h=added' \
	--note 'lib/libpci/shlib_version=netbsd-11 (2.2); set lists updated, 2.1 marked obsolete' \
	--note 'sys/dev/pci/pciio.h=netbsd-11 (PCI_IOC_DRVNAMEONBUS for libpci 2.2) plus the MINIX map/acl ioctls; the MINIX PCI driver implements neither drvname ioctl, as before' \
	--note 'lib/libz/Makefile=netbsd-11 (same SRCS in a new order)' \
	--note 'lib/libbz2/Makefile=netbsd-11 plus the MINIX -Og/-g warning block' \
	--note 'lib/lua/Makefile=kept: netbsd-11 adds the bozohttpd module (bozohttpd not imported) and the libm module; both wait' \
	--note 'lib/lua/bozohttpd/Makefile=not added: bozohttpd not imported' \
	--note 'lib/lua/libm/Makefile=not added yet, with lib/lua/Makefile' \
	--note 'lib/lua/libm/libm.c=not added yet, with lib/lua/Makefile' \
	lib/libcrypt lib/libintl lib/libpci lib/libwrap lib/i18n_module \
	lib/lua lib/libz lib/libbz2 sys/dev/pci/pciio.h
