#!/bin/sh
# Batch 10: lib/libc/db, lib/libc/hash (+ common/lib/libc/hash/sha3),
# <db.h> <ndbm.h> <mpool.h>, the hash headers and their tests.
# Regenerates 10-libc-db-hash.tsv from the tree before the batch:
#   sh docs/netbsd-sync/10-libc-db-hash.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/10-libc-db-hash.tsv \
	--note 'tests/lib/libc/db/t_db.sh=cases that read the dictionary skip when /usr/share/dict/words is missing (MINIX does not build share/dict yet; dict() failed inside $(...), so sed waited on stdin until the 300 s timeout; same on the pre-sync image); the new btree_* cases set TMPDIR to the test directory like the older ones, since /var/tmp is read-only on the live CD)' \
	--note 'lib/libc/hash/hmac.c=added: hmac(3), new in libc (12.204); <stdlib.h> declares it now (batch 03 had hidden the prototype until this file was merged). Local fixes: include namespace.h, chunk updates <= UINT_MAX, fix truncated-dlen OOB read (p vs digest), drop dead copy, explicit_memset() key material' \
	--note 'lib/libc/db/btree/bt_conv.c=netbsd-11 plus P_BIGKEY|P_BIGDATA offset fix (save bp before P_BIGKEY advance) in __bt_pgin and __bt_pgout' \
	--note 'lib/libc/db/hash/hash_page.c=netbsd-11 plus heap-allocate pbuf only on byte-swap (avoids 64 KB stack frame) and zero trailing byte when size < BSIZE' \
	--note 'lib/libc/db/mpool/mpool.c=netbsd-11 plus __weak_alias(mpool_delete,_mpool_delete), curcache-- in mpool_delete(), and clear bp->flags on MPOOL_IGNOREPIN in mpool_get()' \
	--note 'lib/libc/hash/hmac.3=added; the hmac man page was listed as obsolete in comp/mi and is installed again' \
	--note 'lib/libc/hash/sha3/Makefile.inc=added: SHA3/SHAKE (libc-private _SHA3_*/_SHAKE* symbols, matching netbsd-11); the man pages are not installed, as upstream' \
	--note 'common/lib/libc/hash/murmurhash/murmurhash.c=kept: needs ALIGNED_POINTER_LOAD' \
	--note 'common/lib/libc/hash/sha1/sha1.c=kept: deferred to shared hash cleanup' \
	--note 'common/lib/libc/hash/sha2/sha2.c=kept: needs sys/sha2.h update (phase 2)' \
	--note 'common/lib/libc/hash/sha3/sha3.c=added' \
	--note 'common/lib/libc/hash/sha3/keccak.c=added' \
	--note 'common/lib/libc/hash/sha3/keccak.h=added' \
	--note 'sys/sys/sha3.h=added and installed (sys/sys/Makefile INCS): additive, needed by sha3.c' \
	--note 'common/lib/libc/Makefile.inc=only hash/sha3 added to COMMON_CODEDIRS and CPPFLAGS; the rest of its netbsd-11 changes (misc, rpc, atomic) go with those areas' \
	--note 'include/md2.h=taken from netbsd-11 (additive: MD2_BLOCK_LENGTH, array-typed parameters), needed by hmac.c' \
	--note 'sys/sys/md4.h=taken from netbsd-11 (additive), needed by hmac.c' \
	--note 'sys/sys/md5.h=taken from netbsd-11 (additive), needed by hmac.c' \
	--note 'sys/sys/rmd160.h=taken from netbsd-11 (additive), needed by hmac.c' \
	--note 'sys/sys/sha1.h=taken from netbsd-11 (additive), needed by hmac.c' \
	--note 'tests/lib/libc/hash/t_hmac.c=added' \
	--note 'tests/lib/libc/db/h_lfsr.c=added' \
	lib/libc/db lib/libc/hash common/lib/libc/hash include/db.h include/ndbm.h \
	include/mpool.h include/md2.h sys/sys/md4.h sys/sys/md5.h sys/sys/rmd160.h \
	sys/sys/sha1.h sys/sys/sha3.h common/lib/libc/Makefile.inc tests/lib/libc/db tests/lib/libc/hash
