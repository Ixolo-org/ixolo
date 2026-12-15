#	$NetBSD: Makefile,v 1.1 2019/11/11 22:45:01 joerg Exp $

PROG_CXX=	llvm-strings
NOMAN=		yes

# Also the system's strings.
.if !defined(HOSTPROG)
LINKS=	\
	${BINDIR}/llvm-strings ${BINDIR}/strings
.endif

.include <bsd.init.mk>

.PATH: ${LLVM_SRCDIR}/tools/llvm-strings

TABLEGEN_SRC=		Opts.td
TABLEGEN_OUTPUT= \
	Opts.inc|-gen-opt-parser-defs

.include "${.PARSEDIR}/../../tablegen.mk"

SRCS=	llvm-strings.cpp

LLVM_LIBS+= \
	Support \
	Demangle

LLVM_LIBS+=	TargetParser

LLVM_LIBS+= \
	IR \
	Object \
	Option \
	IRReader \
	BitReader \
	AsmParser \
	Remarks \
	BitstreamReader \
	MCParser \
	MC \
	DebugInfoDWARF \
	TextAPI \
	BinaryFormat

.include "${.PARSEDIR}/../../link.mk"

.include <bsd.prog.mk>
