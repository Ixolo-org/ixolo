#	MINIX 3: build llvm-readobj as a host tool, as the cross readelf: GNU
#	binutils are not built, and cross builds outside the tree (pkgsrc's
#	shared library checks) need one.  Called readelf, it takes readelf's
#	options and output format (it switches on argv[0]).

HOSTPROGNAME=	${MACHINE_GNU_PLATFORM}-readelf
HOSTPROG_CXX=	${MACHINE_GNU_PLATFORM}-readelf
HOST_SRCDIR=	external/apache2/llvm/bin/llvm-readobj

.include "${.CURDIR}/../Makefile.host"
