# wlgreetd: graphical login for the Wayland desktop (see wlgreetd.8).

PROG=	wlgreetd
MAN=	wlgreetd.8
BINDIR=	/usr/sbin

LDADD+=	-lutil -lcrypt
DPADD+=	${LIBUTIL} ${LIBCRYPT}

.include <bsd.prog.mk>
