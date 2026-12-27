#!/bin/sh
# Batch 09: lib/libc/net, resolv, inet, nameser, isc, <netdb.h>
# <resolv.h> <arpa/*.h> and their tests.  Regenerates 09-libc-net.tsv from
# the tree before the batch:
#   sh docs/netbsd-sync/09-libc-net.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/09-libc-net.tsv \
	--note 'lib/libc/resolv/res_init.c=taken from netbsd-11: MINIX had disabled the resolv.conf change watch (no kqueue); MINIX kqueue has EVFILT_VNODE now, so the resolver reloads resolv.conf when it changes, as on NetBSD' \
	--note 'lib/libc/net/Makefile.inc=netbsd-11, with SCTP (sctp_sys_calls.c and its man pages) under !__MINIX: it needs <netinet/sctp*.h> (phase 2) and an SCTP stack, which lwip does not have' \
	--note 'lib/libc/net/sctp_sys_calls.c=not added: no SCTP on MINIX (see Makefile.inc)' \
	--note 'tests/lib/libc/net/Makefile=netbsd-11 adds t_if_nametoindex (added, with set-list entries); t_ether_aton stays off: it is generated from the kernel sys/net/if_ethersubr.c, which MINIX does not have. h_nsd_recurse is built again (it was off for want of pthreads in 2013), so t_nsdispatch passes' \
	--note 'tests/lib/libc/net/t_if_nametoindex.c=added' \
	--note 'tests/lib/libc/net/t_hostent.sh=the DNS cases skip when rump_server is missing (they run their DNS server in a rump kernel; MINIX has no rump); they failed before' \
	--note 'lib/libc/net/getifaddrs.c=kept: netbsd-11 fills ifa_addrflags from ifam_addrflags, which come with the routing-socket headers (phase 2, PHASE2.md 3b)' \
	--note 'lib/libc/net/getaddrinfo.c=netbsd-11 plus __minix guard for IPV6CTL_ADDRCTLPOLICY (phase 2), trailing-dot %*s -> %.*s fix, and res_nopt() &buf[-1] UB fix matching res_query.c' \
	--note 'lib/libc/resolv/res_query.c=netbsd-11 plus trailing-dot %*s -> %.*s fix' \
	--note 'lib/libc/nameser/ns_name.c=netbsd-11 plus truncated NS_TYPE_ELT bounds check (cp >= eom)' \
	--note 'lib/libc/net/getpeereid.c=kept: netbsd-11 uses SOL_LOCAL from the newer <sys/un.h> (phase 2, PHASE2.md 3d)' \
	lib/libc/net lib/libc/resolv lib/libc/inet lib/libc/nameser lib/libc/isc \
	include/netdb.h include/resolv.h include/arpa tests/lib/libc/net tests/lib/libc/inet
