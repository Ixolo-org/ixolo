#	MINIX 3: build ld.lld as a host tool, so the cross toolchain can use it
#	as the target linker.

HOSTPROGNAME=	${MACHINE_GNU_PLATFORM}-ld.lld
HOSTPROG_CXX=	${MACHINE_GNU_PLATFORM}-ld.lld
HOST_SRCDIR=	external/apache2/llvm/bin/lld

.include "${.CURDIR}/../Makefile.host"

# ${MACHINE_GNU_PLATFORM}-ld too: what cross builds outside the tree (pkgsrc)
# look for, and GNU ld is not built.
install.host: ${HOST_BINDIR}/${MACHINE_GNU_PLATFORM}-ld

${HOST_BINDIR}/${MACHINE_GNU_PLATFORM}-ld:
	${_MKTARGET_INSTALL}
	mkdir -p ${HOST_BINDIR}
	${HOST_INSTALL_SYMLINK} ${HOSTPROGNAME} ${.TARGET}
