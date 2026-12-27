#	$NetBSD: Makefile,v 1.3 2021/05/30 01:56:46 joerg Exp $

.include <bsd.own.mk>

SUBDIR=	clang \
	lld \
	clang-tblgen \
	tblgen \
	llvm-symbolizer

# The system's binutils (ar, nm, strip...): see each Makefile's LINKS.
SUBDIR+= \
	llvm-ar \
	llvm-cxxfilt \
	llvm-nm \
	llvm-objcopy \
	llvm-objdump \
	llvm-readobj \
	llvm-size \
	llvm-strings

.if defined(LLVM_DEVELOPER)
SUBDIR+= \
	bugpoint \
	clang-format \
	clang-repl \
	clang-rename \
	llc \
	lli \
	llvm-as \
	llvm-bcanalyzer \
	llvm-cov \
	llvm-cxxdump \
	llvm-diff \
	llvm-dis \
	llvm-dwarfdump \
	llvm-dwp \
	llvm-extract \
	llvm-link \
	llvm-mc \
	llvm-profdata \
	llvm-xray \
	opt \
	sancov \
	sanstats
.endif

.include <bsd.subdir.mk>
