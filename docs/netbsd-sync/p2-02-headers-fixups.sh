#!/bin/sh
# Phase 2, step 2: the headers that drop or move macros MINIX code used
# (PHASE2.md, list A'), and the fixes in the MINIX code.  Regenerates
# p2-02-headers-fixups.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-02-headers-fixups.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).
#
# The IPv6 neighbour-discovery headers (netinet6/in6_var.h, netinet6/nd6.h,
# netinet/icmp6.h, the new net/nd.h) and usr.sbin/ndp are not in this step:
# netbsd-11 renumbers SIOC[GS]IFINFO_IN6 and shrinks struct nd_ifinfo, which
# lwip and ndp/ifconfig exchange, so they go with the routing-socket step
# (PHASE2 step 9), which changes lwip anyway.  So do sys/net/bpf.h (the
# BPF direction ioctls) and sys/netinet/tcp_var.h (with usr.bin/netstat).

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-02-headers-fixups.tsv \
	--note 'sys/sys/mount.h=netbsd-11: <sys/uio.h> and <sys/queue.h> now come only with _KERNEL or __EXPOSE_MOUNT; libsockevent, libvtreefs and pfs include <sys/queue.h> themselves' \
	--note 'sys/sys/ptrace.h=netbsd-11, with PT_SET_SIGINFO..PT_GET_SIGPASS (19-27) behind !__minix: PM does not implement them' \
	--note 'sys/sys/sched.h=netbsd-11 keeping MINIX'\''s _sched_inherit() and SCHED_INHERIT_* (see minix/lib/libc/sys/lwp_stubs.c)' \
	--note 'sys/sys/sysctl.h=netbsd-11: the *_MAXID and CTL_*_NAMES macros are gone; trace sizes its buffer with a local KERN_MAXID' \
	--note 'sys/netinet/tcp_var.h=kept: netbsd-11 moves struct tcpiphdr in from tcpip.h and reshapes struct tcpcb, which usr.bin/netstat reads; it goes with the netstat sync in the routing-socket step' \
	--note 'sys/netinet/udp_var.h=netbsd-11: UDPCTL_MAXID is gone; lwip keeps 7 locally for its extra nodes' \
	--note 'sys/netinet/ip_var.h=netbsd-11; needs if_index_t, which MINIX'\''s <net/if.h> now defines (from netbsd-11'\''s)' \
	--note 'sys/net/bpf.h=kept: netbsd-11 turns BIOC[GS]SEESENT into BIOC[GS]DIRECTION with BPF_D_IN/INOUT/OUT, and netstat then reads bde_direction; both are contracts with lwip bpfdev, so it goes with the routing-socket step' \
	--note 'sys/net/if.h=kept (routing-socket step) plus netbsd-11'\''s if_index_t typedef' \
	--note 'sys/arch/amd64/include/signal.h=MINIX: includes <sys/sigtypes.h> for struct sigcontext, since <sys/ptrace.h> now pulls in <sys/siginfo.h> first' \
	--note 'sys/arch/i386/include/signal.h=MINIX: as amd64' \
	--note 'usr.sbin/traceroute/traceroute.c=netbsd-11 again: the netbsd-11 <netinet/ip_icmp.h> has struct icmp_ext_hdr/icmp_ext_obj_hdr, which MINIX had defined locally' \
	include/protocols/dumprestore.h include/sched.h \
	sys/net/bpf.h sys/net/if_arp.h sys/net/if.h \
	sys/netinet/icmp_var.h sys/netinet/igmp_var.h sys/netinet/in_var.h \
	sys/netinet/ip_icmp.h sys/netinet/ip_var.h sys/netinet/pim_var.h \
	sys/netinet/tcp_var.h sys/netinet/udp_var.h \
	sys/netinet6/ip6_var.h sys/netinet6/pim6_var.h sys/netinet6/udp6_var.h \
	sys/sys/mount.h sys/sys/pset.h sys/sys/ptrace.h sys/sys/queue.h \
	sys/sys/sched.h sys/sys/socketvar.h sys/sys/sysctl.h \
	sys/arch/amd64/include/signal.h sys/arch/i386/include/signal.h \
	usr.sbin/traceroute/traceroute.c
