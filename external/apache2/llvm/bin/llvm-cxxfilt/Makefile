#	$NetBSD: Makefile,v 1.1 2019/11/11 22:44:59 joerg Exp $

PROG_CXX=	llvm-cxxfilt
NOMAN=		yes

# Also the system's c++filt.
.if !defined(HOSTPROG)
LINKS=	\
	${BINDIR}/llvm-cxxfilt ${BINDIR}/c++filt
.endif

.include <bsd.init.mk>

.PATH: ${LLVM_SRCDIR}/tools/llvm-cxxfilt

TABLEGEN_SRC=		Opts.td
TABLEGEN_OUTPUT= \
	Opts.inc|-gen-opt-parser-defs

.include "${.PARSEDIR}/../../tablegen.mk"

SRCS=	llvm-cxxfilt.cpp

LLVM_LIBS+= \
	Demangle \
	Support \
	Demangle

.include "${.PARSEDIR}/../../driver.mk"

LLVM_LIBS+=	TargetParser

LLVM_LIBS+= \
	Option \
	TargetParser

.include "${.PARSEDIR}/../../link.mk"

.include <bsd.prog.mk>
