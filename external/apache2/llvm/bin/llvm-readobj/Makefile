#	$NetBSD: Makefile,v 1.2 2021/05/30 01:56:48 joerg Exp $

PROG_CXX=	llvm-readobj
NOMAN=		yes

# Also the system's readelf: llvm-readobj takes readelf's options and
# prints its output when run as readelf.
# Not for the host tool built from this Makefile (tools/llvm-readobj).
.if !defined(HOSTPROG)
LINKS=	\
	${BINDIR}/llvm-readobj ${BINDIR}/readelf
.endif

.include <bsd.init.mk>

.PATH: ${LLVM_SRCDIR}/tools/llvm-readobj

# llvm-readobj.cpp includes Opts.inc, which tablegen generates from Opts.td
# (as llvm-nm's).
TABLEGEN_SRC=		Opts.td
TABLEGEN_OUTPUT= \
	Opts.inc|-gen-opt-parser-defs

.include "${.PARSEDIR}/../../tablegen.mk"

SRCS=	llvm-readobj.cpp \
	ARMWinEHPrinter.cpp \
	COFFDumper.cpp \
	COFFImportDumper.cpp \
	ELFDumper.cpp \
	MachODumper.cpp \
	ObjDumper.cpp \
	WasmDumper.cpp \
	Win64EHDumper.cpp \
	WindowsResourceDumper.cpp \
	XCOFFDumper.cpp

LLVM_LIBS+= \
	DebugInfoDWARF \
	AArch64TargetInfo \
	ARMTargetInfo \
	MipsTargetInfo \
	PowerPCTargetInfo \
	SparcTargetInfo \
	X86TargetInfo \
	DebugInfoCodeView \
	DebugInfoMSF \
	Object \
	TextAPI \
	MCParser \
	MC \
	BitReader \
	BitstreamReader \
	IR \
	Remarks \
	BinaryFormat \
	Support \
	Demangle

LDADD+=	-lz
# Not the host's /usr/lib/libz.a on a host build (see llvm-nm).
.if !defined(HOSTPROG)
DPADD+=	${LIBZ}
.endif

.include "${.PARSEDIR}/../../driver.mk"

LLVM_LIBS+=	TargetParser

LLVM_LIBS+= \
	Option \
	TargetParser \
	IRReader \
	AsmParser

.include "${.PARSEDIR}/../../link.mk"

.include <bsd.prog.mk>
