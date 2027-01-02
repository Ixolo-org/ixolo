NOGCCERROR:=	yes

BINDIR?=	/usr/tests/minix-posix
FILESDIR?=	/usr/tests/minix-posix
WARNS?=		1

# Tests have no manpages
MKMAN=		no

# They are all bin-owned; by default normal executable mode
BINOWN=		bin

# Needed by testsh1.sh
FILES=		test1.c

CFLAGS+=	-fno-builtin
LDADD+=		-lm 

.include <bsd.own.mk>

SUBDIR+=		pjdfstest
SUBDIR+=		blocktest
SUBDIR+=		ddekit
SUBDIR+=		rmibtest
SUBDIR+=		dstest
SUBDIR+=		kcalltest
SUBDIR+=		npfdeps
SUBDIR+=		npf

# Some have special flags compiling
CPPFLAGS.test56.c += -D_MINIX_SYSTEM=1
CPPFLAGS.test113.c += -D_MINIX_SYSTEM=1 -I${NETBSDSRCDIR}/minix
CPPFLAGS.test74.c += -D_MINIX_SYSTEM=1

COPTS.test9.c=	-O0
COPTS.test37.c=	-O0
# test45 makes its values with signed overflow (value++ past the maximum,
# -value, value * base), which clang optimises on as undefined: ask for the
# wrap-around it expects.
COPTS.test45.c+=	-fwrapv
COPTS.test53.c=	-O0
COPTS.test68.c=	-O0

# Some have special libraries
LDADD.test59=	-lmthread
LDADD.test76=	-lutil
LDADD.test77=	-lutil
LDADD.test88=	-lpthread
LDADD.test96=	-lpthread
LDADD.test127=	-lpthread
LDADD.test130=	-lpthread
LDADD.test131=	-lsqlite3
LDADD.test132=	-lpthread
LDADD.test133=	-lsqlite3 -lpthread
LDADD.test134=	-lpthread
LDADD.test135=	-lpthread
LDADD.test142=	-lpthread
LDADD.test146=	-lpthread
LDADD.test147=	-lpthread
LDADD.test148=	-lpthread
LDADD.test149=	-lpthread
LDADD.test151=	-lrt -lpthread
LDADD.test152=	-lpthread
LDADD.test153=	-lpthread
LDADD.test155=	-lpthread
LDADD.test156=	-lpthread
LDADD.test157=	-lpthread
LDADD.test158=	-lpthread
LDADD.test159=	-lpthread
LDADD.test160=	-lpthread
LDADD.test161=	-lpthread
LDADD.test162=	-lpthread
LDADD.test163=	-lpthread
CPPFLAGS.test163.c+= -D_MINIX_SYSTEM=1
CPPFLAGS.test125.c+= -D_MINIX_SYSTEM=1
LDADD.test164=	-lpthread
LDADD.test173=	-lpthread
LDADD.test174=	-lpthread
LDADD.test176=	-lpthread
LDADD.test177=	-lpthread
LDADD.test178=	-lpthread
LDSTATIC.test178= -static	# static with libpthread: see the test
LDADD.test180=	-lpthread
LDADD.test183=	-lpthread
LDADD.test186=	-lpthread
LDADD.test189=	-lpthread
LDADD.test190=	-lpthread
LDADD.test191=	-lpthread
LDADD.test192=	-lpthread
LDADD.test194=	-lpthread
# POSIX.1-2008's scandir(3): a comparison function of the old type is an error.
COPTS.test183.c+=	-Werror=incompatible-function-pointer-types
# Static PIE: linked -static at image base 0 with no interpreter.
# Under MKPIE != "no", <bsd.prog.mk> supplies the world's STATIC_PIE_*
# compile/link flags (and libc.a is already -fPIE).  When MKPIE == "no",
# pass STATIC_PIE_* explicitly and link against libc_pic.a.
LDSTATIC.test181=	-static
LDFLAGS.test181=	-Wl,--image-base=0
.if ${MKPIE:Uno} == "no"
COPTS.test181.c+=	${STATIC_PIE_CFLAGS}
LDFLAGS.test181+=	-nodefaultlibs ${STATIC_PIE_LDFLAGS}
LDADD.test181=		-lc_pic
DPADD.test181+=		${LIBC_PIC}
.endif
LDADD.test165=	-lpthread
LDADD.test169=	-lpthread
LDSTATIC.test141= -static	# AT_SUN_EXECNAME of a static executable
LDADD.test99=	-lpthread
LDADD.test100=	-lpthread
LDADD.test119=	-lpthread
LDADD.test120=	-lpthread
LDADD.test121=	-lpthread
LDADD.test116=	-lpthread
LDADD.test102=	-lpthread
LDADD.test103=	-lpthread
LDADD.test107=	-lpthread
LDADD.test109=	-lpthread

# Some have an extra file
OBJS.test56+=   common-socket.o
OBJS.test80+=   common-socket.o
OBJS.test81+=   common-socket.o

# Cache testing programs
OBJS.test71+=	testcache.o
OBJS.test72+=	testcache.o
OBJS.test74+=	testcache.o
LDADD.test72+=	-lminixfs

PROGS += testvm
OBJS.testvm+=	testcache.o
LDSTATIC.testvm= -static
LDADD.testvm+=	-lsys -ltimers 

FILES += testvm.conf

# Network stack testing programs
OBJS.test90+=	socklib.o
OBJS.test91+=	socklib.o
OBJS.test92+=	socklib.o
OBJS.test93+=	socklib.o
# Uncomment the following lines to use SOCKLIB_SWEEP_GENERATE=1/2 in socklib.c
#.PATH: ${NETBSDSRCDIR}/minix/usr.bin/trace
#OBJS.test90+=	error.o
#OBJS.test91+=	error.o
#OBJS.test92+=	error.o
#OBJS.test93+=	error.o

.if ${USE_INET6} == "no"
# Tests 91-94 will fail without IPv6 support, but they should at least compile.
CPPFLAGS.socklib.c += -DNO_INET6
CPPFLAGS.test94.c += -DNO_INET6
.endif # ${USE_INET6} == "no"

# Tests to compile, For every architecture
MINIX_TESTS= \
 1  2  3  4  5  6  7  8  9 10 11 12 13 14 15 16 17 18 19 20 \
21 22 23 24 25 26 27 28 29 30 31 32 33 34 35 36 37 38 39 40 \
41 42 43 44 45 46 47 48 49 50 51 52 53 54 55 56    58 59 60 \
61 62    64 65 66 67 68 69 70 71 72 73 74 75 76 77 78 79 80 \
81 82 83 84 85 86 87 88 89 90 91 92 93 94 95 96 97 98 99 100 \
101 102 103 104 105 106 107 108 109 110 111 112 113 114 115 \
116 117 118 119 120 121 122 123 124 125 126 127 128 129 130 \
131 132 133 134 135 136 137 138 139 140 141 142 143 144 145 \
146 147 148 149 150 151 152 153 154 155 156 157 158 159 160  \
161 162 163 164 165 166 167 168 169 170 171 172 173 174 175 176 177 178 179 180 \
183 184 185 186 187 188 189 190 191 192 193 194 195 196 197 198 199 200 201 202 203 204 205 206 207 208 209 210

FILES += t84_h_nonexec.sh

.if ${MACHINE_ARCH} == "x86_64" && ${MKPIC} != "no"
MINIX_TESTS+= \
181 182

# test182 and its libraries: linked as lld links by default, not as the base
# system is (bsd.sys.mk's -z norelro, --no-rosegment, -z noseparate-code).
# - libt182.so.0, needed, partial RELRO, with initialised TLS; at
#   bsd.sys.mk's image base: a library whose first address is not 0;
# - libt182dl.so.0, dlopen()ed, full RELRO (.got.plt under it), at 0;
# - test182, a dynamic PIE, full RELRO, finding libt182 through a DT_RUNPATH,
#   with initialised TLS and copy relocations, those of the library's
#   read-only data into its own RELRO part (.bss.rel.ro).
T182_LDFLAGS=	-Wl,-z,relro -Wl,--rosegment -Wl,-z,separate-code \
		-Wl,--enable-new-dtags
PROGS+=			t182lib t182dl
PROGNAME.t182lib=	libt182.so.0
LDFLAGS.t182lib+=	-shared -Wl,-soname,libt182.so.0 ${T182_LDFLAGS}
t182lib.o: t182lib.c
	${COMPILE.c} -fPIC ${.IMPSRC}
PROGNAME.t182dl=	libt182dl.so.0
LDFLAGS.t182dl+=	-shared -Wl,-soname,libt182dl.so.0 ${T182_LDFLAGS} \
			-Wl,-z,now -Wl,--image-base=0
t182dl.o: t182dl.c
	${COMPILE.c} -fPIC ${.IMPSRC}
COPTS.test182.c+=	-fPIE -fdirect-access-external-data -DT182DIR=\"${BINDIR}\"
LDFLAGS.test182+=	${T182_LDFLAGS} -Wl,-z,now -Wl,-pie -Wl,-rpath,${BINDIR}
LDADD.test182+=		${.OBJDIR}/t182lib
DPADD.test182+=		t182lib
.endif # ${MACHINE_ARCH} == "x86_64" && ${MKPIC} != "no"


.for t in ${MINIX_TESTS}
PROGS+= test${t}
.endfor
  
PROGS+=	tcpbench t10a t11a t11b t40a t40b t40c t40d t40e t40f t40g t60a t60b \
	t67a t67b t68a t68b tvnd t84_h_spawn t84_h_spawnattr

SCRIPTS+= run check-install testinterp.sh testsh1.sh testsh2.sh testmfs.sh \
	  testisofs.sh testvnd.sh testkyua.sh testrelpol.sh testrmib.sh \
	  testnpfdeps.sh testnpf.sh testmfs4.sh testext2.sh testkcall.sh testds.sh


.if ${MKPIC} == "yes"
# Build them as dynamic executables by default if shared libraries
# are available; so that the building and executing of dynamic
# executables is tested
LDSTATIC=	-dynamic

LDFLAGS.mod+=	-shared		# make shared object

# Files which have to be compiled with -fPIC
mod.o: mod.c
	${COMPILE.c} -fPIC ${.IMPSRC}

common.o: common.c
	${COMPILE.c} -fPIC ${.IMPSRC}

# Add test that must be linked dynamically, and its dynamically loaded
# module
PROGS+=		test63 mod
.endif # ${MKPIC} == "yes"

.for o in ${PROGS}
.if ${o} != "t182lib" && ${o} != "t182dl"
OBJS.${o} += common.o
.endif
.endfor

.include "./arch/${MACHINE_ARCH}/Makefile.inc"

# LSC Make sure there is not leftover after a failed testrun
clean: .PHONY .MAKE
	@rm -rf DIR*

.include <bsd.prog.mk>
.include <bsd.subdir.mk>
