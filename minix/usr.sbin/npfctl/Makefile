# npfctl(8): control the NPF packet filter in the LWIP service, through
# /dev/npf.  Upstream rmind/npf's src/npfctl, with the npfctl halves of the
# extensions built in (see npf_minix_ext.c) and the ioctls that carry
# pointers done as /dev/npf expects (see npf_minix_ioctl.c).

.include <bsd.own.mk>

NPF=	${NETBSDSRCDIR}/external/bsd/npf/dist

.PATH:	${NPF}/npfctl ${NPF}/lib/ext_normalize ${NPF}/lib/ext_ratelimit \
	${NPF}/lib/ext_rndblock

PROG=	npfctl
BINDIR=	/sbin
MAN=	npfctl.8 npf.conf.5

SRCS=	npfctl.c npf_var.c npf_data.c npf_build.c npf_extmod.c \
	npf_bpf_comp.c npf_show.c npf_cmd.c npf_parse.y npf_scan.l
SRCS+=	npfext_normalize.c npfext_ratelimit.c npfext_rndblock.c
SRCS+=	npf_minix_ioctl.c npf_minix_ext.c
YHEADER=	1

# <npf.h> is libnpf's, and <net/npf.h> the kernel's, through libnpf/net/.
# Not -I npfctl/: as on NetBSD, <util.h> and <net/bpf.h> are the system's
# (npfctl/util.h stands in for libutil on Linux).  The generated parser and
# scanner, in the object directory, still find "npfctl.h".
CPPFLAGS+=	-I${NPF}/libnpf -iquote ${NPF}/npfctl
CPPFLAGS+=	-D__RCSID\(x\)=

# libnpf: a private library, see lib/Makefile.
LIBNPFDIR!=	cd ${NETBSDSRCDIR}/minix/lib/libnpf && ${PRINTOBJDIR}
DPADD+=	${LIBNPFDIR}/libnpf.a ${LIBPCAP} ${LIBUTIL}
LDADD+=	${LIBNPFDIR}/libnpf.a -lpcap -lutil

# Upstream code builds with few warnings, but never let these through: on
# amd64 they hide pointer truncation.
CWARNFLAGS+=	-Werror=implicit-function-declaration -Werror=int-conversion \
		-Werror=incompatible-pointer-types
# Upstream compiles "pcap-filter" rules with pcap_compile_nopcap(), which
# libpcap now marks deprecated but still has.
COPTS.npf_build.c+=	-Wno-deprecated-declarations
# The MINIX-written files get the full set.
.for f in npf_minix_ioctl.c npf_minix_ext.c
COPTS.${f}+=	-Wall -Wextra -Wmissing-prototypes -Werror
.endfor
CSTD=		gnu11
WARNS?=		0

.include <bsd.prog.mk>
