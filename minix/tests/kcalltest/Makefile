# Makefile for the kernel call argument test service (kcalltest)
PROG=	kcalltest
SRCS=	kcalltest.c
FILES=	kcalltest.conf

DPADD+=	${LIBSYS}
LDADD+=	-lsys

MAN=

BINDIR?= /usr/tests/minix-posix/kcalltest
FILESDIR?= /usr/tests/minix-posix/kcalltest

.include <minix.service.mk>
