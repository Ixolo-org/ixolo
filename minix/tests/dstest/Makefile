# Makefile for the DS and devman request test service (dstest)
PROG=	dstest
SRCS=	dstest.c
FILES=	dstest.conf

DPADD+=	${LIBSYS}
LDADD+=	-lsys

MAN=

BINDIR?= /usr/tests/minix-posix/dstest
FILESDIR?= /usr/tests/minix-posix/dstest

.include <minix.service.mk>
