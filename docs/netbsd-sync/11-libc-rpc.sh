#!/bin/sh
# Batch 11: lib/libc/rpc, lib/libc/yp, <rpc/*.h>, <rpcsvc/*.h>.  Regenerates
# 11-libc-rpc.tsv from the tree before the batch:
#   sh docs/netbsd-sync/11-libc-rpc.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).
#
# MINIX does not build RPC (lib/libc/Makefile: it needs pollts() and a
# reserved port allocator) or YP (MKYP=no), and does not install the RPC
# headers.  This batch refreshes the sources so that enabling RPC later
# starts from netbsd-11.

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/11-libc-rpc.tsv \
	--note 'include/rpc/types.h=moved to common/include/rpc as upstream (2019), shared with the kernel' \
	--note 'include/rpc/xdr.h=moved to common/include/rpc as upstream (2019)' \
	--note 'lib/libc/rpc/xdr.c=moved to common/lib/libc/rpc as upstream (2019)' \
	--note 'lib/libc/rpc/xdr_array.c=moved to common/lib/libc/rpc as upstream (2019)' \
	--note 'lib/libc/rpc/xdr_mem.c=moved to common/lib/libc/rpc as upstream (2019)' \
	--note 'include/rpc/rpcb_prot.x=no RCS ID; taken from netbsd-11 (uint32_t spelling only)' \
	--note 'include/Makefile=only ../common/include/rpc added to SUBDIR, under !__MINIX like the rest of the RPC headers' \
	--note 'common/lib/libc/Makefile.inc=rpc added to the non-MINIX COMMON_CODEDIRS, as upstream' \
	lib/libc/rpc lib/libc/yp include/rpc include/rpcsvc \
	common/include/rpc common/lib/libc/rpc tests/lib/libc/rpc \
	include/Makefile common/lib/libc/Makefile.inc
