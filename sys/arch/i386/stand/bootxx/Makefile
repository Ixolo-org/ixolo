# $NetBSD: Makefile,v 1.14 2010/12/29 17:44:03 jakllsch Exp $

SUBDIR=	bootxx_minixfs3

LIBOBJ= ${.OBJDIR}
.MAKEOVERRIDES+= LIBOBJ

.include <bsd.subdir.mk>
.include <bsd.obj.mk>

cleandir distclean: .WAIT cleanlibdir

cleanlibdir:
	-rm -rf lib
