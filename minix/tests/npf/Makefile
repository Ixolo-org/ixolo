# Tests of the NPF packet filter in the LWIP service, through /dev/npf and
# of its NAT, with npfctl; run by testnpf.sh.

.include <bsd.own.mk>

NV=	${NETBSDSRCDIR}/sys/external/bsd/libnv/dist
NPF=	${NETBSDSRCDIR}/external/bsd/npf/dist/kern

PROGS=		npfdev_test npfnat_test
# As NetBSD's libnv (external/bsd/libnv/lib/srcs.mk).
SRCS.npfdev_test= npfdev_test.c dnvlist.c msgio.c nvlist.c nvpair.c \
		nv_kern_netbsd.c
SRCS.npfnat_test= npfnat_test.c

.PATH:		${NV}

CPPFLAGS+=	-D_DEFAULT_SOURCE
CPPFLAGS+=	-D_VA_LIST_DEFINED -D__FBSDID\(x\)=
CPPFLAGS+=	-I${NV} -I${NPF}
CSTD=		gnu11

MAN=
.for p in ${PROGS}
MAN.${p}=
.endfor
WARNS?=		3
BINDIR?=	/usr/tests/minix-posix/npf

.include <bsd.prog.mk>
