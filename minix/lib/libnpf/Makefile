# NPF configuration library (upstream rmind/npf "libnpf") for npfctl(8),
# with libnv, which MINIX has no userland library of.  A private library:
# only npfctl links it.

.include <bsd.own.mk>

LIBISPRIVATE=	yes
LIB=		npf

NPF=	${NETBSDSRCDIR}/external/bsd/npf/dist
NV=	${NETBSDSRCDIR}/sys/external/bsd/libnv/dist

.PATH:	${NPF}/libnpf ${NV}

SRCS=	npf.c
SRCS+=	nvlist.c nvpair.c dnvlist.c nv_kern_netbsd.c

# <net/npf.h> is the kernel's, through libnpf/net/npf.h.
CPPFLAGS+=	-I${NPF}/libnpf -I${NV}
CPPFLAGS+=	-D__RCSID\(x\)=
# Upstream code builds with few warnings, but never let these through: on
# amd64 they hide pointer truncation.
CWARNFLAGS+=	-Werror=implicit-function-declaration -Werror=int-conversion \
		-Werror=incompatible-pointer-types
COPTS.nv_kern_netbsd.c+=	-Wall -Wextra -Wmissing-prototypes -Werror
CSTD=		gnu11
WARNS?=		0
NOMAN=		yes

.include <bsd.lib.mk>
