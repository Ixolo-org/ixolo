#!/bin/sh
# Phase 2, step 9: the routing socket and IPv6 neighbour discovery (PHASE2.md
# decision 3(b)), with the PCB/TCP headers netstat needs.  netbsd-11
# renumbers RTM_NEWADDR/DELADDR/CHGADDR (the old ones are RTM_O*ADDR),
# reorders struct ifa_msghdr (adding ifam_pid, ifam_addrflags), grows
# sockaddr_dl to 32 bytes, moves NET_RT_IFLIST to 6 (5 is NET_RT_OIFLIST),
# drops RTF_CLONED/LLINFO/XRESOLVE and RTM_RESOLVE, shrinks struct nd_ifinfo
# with SIOC[GS]IFINFO_IN6 at 113/114, and drops the router/prefix-list
# ioctls.  lwIP answers the new layouts and still the old ones for binaries
# built before: NET_RT_OIFLIST, the 108/109/87 ND ioctls, the dropped flags.
# bpf.h (BIOC[GS]DIRECTION) waits for step 9b; the media ioctls (still
# 53/54 in sockio.h) for step 10.
# Regenerates p2-09-rtsock.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-09-rtsock.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-09-rtsock.tsv \
	--note 'sys/sys/sockio.h=netbsd-11 except SIOC[SG]IFMEDIA, still 53/54 until step 10' \
	--note 'usr.sbin/ndp/ndp.c=netbsd-11; keeps the __minix RTF_LLDATA on every request (lwIP routes on it)' \
	--note 'usr.sbin/rtadvd/rtadvd.c=netbsd-11; __minix: util.h for pidfile_lock, add_prefix() failure check' \
	--note 'usr.sbin/rtadvd/Makefile=netbsd-11; expandm.[ch] vendored (no lib/libwrap)' \
	--note 'usr.sbin/rtadvd/config.c=netbsd-11 with the Ixolo fixes (encode_domain, add_prefix, COMPAT_MAGIC)' \
	--note 'usr.bin/netstat/Makefile=netbsd-11; no compat/exec.mk on MINIX' \
	sys/net/route.h sys/net/if_dl.h sys/net/if.h sys/net/nd.h \
	sys/net/if_stats.h sys/net/net_stats.h sys/sys/socket.h sys/sys/sockio.h \
	sys/sys/hook.h sys/sys/psref.h include/ifaddrs.h lib/libc/net/getifaddrs.c \
	sys/netinet6/in6.h sys/netinet6/in6_var.h sys/netinet6/nd6.h \
	sys/netinet6/in6_pcb.h sys/netinet/icmp6.h sys/netinet/in_pcb.h \
	sys/netinet/in_pcb_hdr.h sys/netinet/tcp_var.h sys/netinet/tcp_timer.h \
	sys/netinet/tcp_vtw.h sys/netinet/tcpip.h sys/netinet/tcp_fsm.h \
	sys/netinet/tcp_debug.h sbin/route usr.sbin/arp usr.sbin/ndp \
	usr.sbin/rtadvd usr.bin/netstat
