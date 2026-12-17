# Makefile for arch-dependent kernel code (amd64 / x86_64)
.include <bsd.own.mk>

HERE=${.CURDIR}/arch/${MACHINE_ARCH}
.PATH:	${HERE}

# objects we want unpaged from -lc
MINLIB_OBJS_UNPAGED= _cpufeature.o _cpuid.o get_bp.o
_cpufeature.o:	${NETBSDSRCDIR}/minix/lib/libc/arch/${MACHINE_ARCH}/_cpufeature.c
_cpuid.o:	${NETBSDSRCDIR}/minix/lib/libc/arch/${MACHINE_ARCH}/_cpuid.S
get_bp.o:	${NETBSDSRCDIR}/minix/lib/libc/arch/${MACHINE_ARCH}/get_bp.S

# objects we want unpaged from -lsys
SYS_OBJS_UNPAGED=assert.o stacktrace.o
assert.o:	${NETBSDSRCDIR}/minix/lib/libsys/assert.c
stacktrace.o:	${NETBSDSRCDIR}/minix/lib/libsys/stacktrace.c

# objects we want unpaged from -lminc
MINC_OBJS_UNPAGED= atoi.o \
	printf.o subr_prf.o \
	strcmp.o strcpy.o strlen.o strncmp.o \
	memcpy.o memmove.o memset.o \
	udivdi3.o umoddi3.o qdivrem.o
atoi.o:		${NETBSDSRCDIR}/minix/lib/libminc/atoi.c
printf.o:	${NETBSDSRCDIR}/sys/lib/libsa/printf.c
subr_prf.o:	${NETBSDSRCDIR}/sys/lib/libsa/subr_prf.c
memcpy.o:	${NETBSDSRCDIR}/common/lib/libc/arch/x86_64/string/memcpy.S
memmove.o:	${NETBSDSRCDIR}/common/lib/libc/arch/x86_64/string/memmove.S
memset.o:	${NETBSDSRCDIR}/common/lib/libc/arch/x86_64/string/memset.S
strlen.o:	${NETBSDSRCDIR}/common/lib/libc/arch/x86_64/string/strlen.S
strcpy.o:	${NETBSDSRCDIR}/common/lib/libc/arch/x86_64/string/strcpy.S
strcmp.o:	${NETBSDSRCDIR}/common/lib/libc/arch/x86_64/string/strcmp.S

# required by pre_init.c
strncmp.o:	${NETBSDSRCDIR}/common/lib/libc/string/strncmp.c

# required by kprintn.o
udivdi3.o:	${NETBSDSRCDIR}/common/lib/libc/quad/udivdi3.c
umoddi3.o:	${NETBSDSRCDIR}/common/lib/libc/quad/umoddi3.c
qdivrem.o:	${NETBSDSRCDIR}/common/lib/libc/quad/qdivrem.c

CPPFLAGS.subr_prf.c+= -Dputchar=kputc
CPPFLAGS.subr_prf.c+= -DLIBSA_PRINTF_LONGLONG_SUPPORT -DLIBSA_PRINTF_WIDTH_SUPPORT

# Compiler flags for 64-bit kernel
# -m64 is the default for x86_64 toolchain; only needed for GCC
CFLAGS+=	${${ACTIVE_CC} == "gcc":? -m64:} -mcmodel=kernel -mno-red-zone -mno-mmx -mno-sse -mno-sse2
CPPFLAGS+=	-D__amd64__ -D_LP64

#
# P3.2 — x86-64-v2 micro-architecture level opt-in.
#
# x86-64-v2 adds POPCNT, SSE4.1, SSE4.2, SSSE3, CX16 (LOCK CMPXCHG16B)
# and guarantees all CPUs in the Nehalem / Phenom II era (2008+).
# It allows the compiler to emit faster string and memory instructions
# without producing illegal-instruction traps on supported hardware.
#
# To enable, pass KERNEL_MARCH=x86-64-v2 on the make command line:
#   make KERNEL_MARCH=x86-64-v2
#
# The default (KERNEL_MARCH unset) stays at the baseline x86-64 level for
# maximum compatibility.  Never enable v3/v4 here — those require AVX/AVX-512
# which the kernel explicitly disables with -mno-sse / -mno-mmx.
#
.if defined(KERNEL_MARCH) && ${KERNEL_MARCH} == "x86-64-v2"
CFLAGS+=	-march=x86-64-v2
CPPFLAGS+=	-DKERNEL_MARCH_V2
.endif

#
# Objects that must be built in the unpaged (pre-paging) namespace.
# The build system prefixes their symbols with __k_unpaged_ so the linker
# can place them in the low-mapped .unpaged section.
#
.for unpaged_obj in head.o pre_init.o direct_tty_utils.o \
	pg_utils.o klib.o utility.o arch_reset.o \
	io_inb.o io_outb.o \
	${MINLIB_OBJS_UNPAGED} ${MINC_OBJS_UNPAGED} ${SYS_OBJS_UNPAGED}

CLEANFILES+=${unpaged_obj}.bin
.if ${USE_BITCODE:Uno} == "yes"
unpaged_${unpaged_obj}: ${unpaged_obj}
	if file -b ${.OBJDIR}/${unpaged_obj} | grep -q '^LLVM'; then \
		${LLC} -O1 -march=x86-64 -filetype=obj \
		    -o ${.OBJDIR}/${unpaged_obj}.bin ${.OBJDIR}/${unpaged_obj}; \
	else \
		cp ${.OBJDIR}/${unpaged_obj} ${.OBJDIR}/${unpaged_obj}.bin; \
	fi
	${OBJCOPY} --prefix-symbols=__k_unpaged_ ${.OBJDIR}/${unpaged_obj}.bin $@
.else
unpaged_${unpaged_obj}: ${unpaged_obj}
	${OBJCOPY} --prefix-symbols=__k_unpaged_ ${.OBJDIR}/${unpaged_obj} $@
.endif
UNPAGED_OBJS += unpaged_${unpaged_obj}
ORIG_UNPAGED_OBJS += ${unpaged_obj}
.endfor

CLEANFILES+= ${ORIG_UNPAGED_OBJS}

# Core paged kernel sources.
# head.S and pre_init.c are intentionally excluded: head.S bootstrap code uses
# 32-bit absolute addresses for low-physical BSS (R_X86_64_32 at high VMA), and
# pre_init.c references __k_unpaged_* symbols only in the unpaged namespace.
# Instead, kernel_stacks.S provides k_boot_stktop and k_stacks_* in paged BSS.
SRCS+=	mpx.S klib.S protect.c pg_utils.c \
	arch_clock.c arch_do_vmctl.c arch_system.c arch_reset.c \
	direct_tty_utils.c memory.c kernel_stacks.S

# Compile libtimers, libsys and libminc helpers directly into the kernel with
# -mcmodel=kernel -mno-red-zone -mno-sse (via CFLAGS above) so Ring 0 never
# pulls userland -fPIE / SSE-enabled objects from -ltimers, -lsys or -lminc.
# The x86_64 kernel is not linked against those archives at all (see
# ../../Makefile and minix.service.mk): a helper missing here is a link
# error, not a silent pull of userland code.  Userland is built with SSE and
# a red zone; the kernel switches FPU state lazily (CR0.TS), so one SSE
# instruction in Ring 0 clobbers another process's XMM registers.
SRCS+=	assert.c stacktrace.c cpuavg.c
.PATH:	${NETBSDSRCDIR}/minix/lib/libsys
CPPFLAGS.cpuavg.c+=		-I${NETBSDSRCDIR}/minix/lib/libsys

SRCS+=	tmrs_set.c tmrs_clr.c tmrs_exp.c
.PATH:	${NETBSDSRCDIR}/minix/lib/libtimers

# Compile exec_elf.c directly into the kernel with -mcmodel=kernel.
# exec_general.c is NOT included because its mmap/IPC helpers drag in
# _minix_ipcvecs → libminc.a(init.o) which has R_X86_64_32 issues.
# The only two exec_general functions the kernel uses (libexec_copy_memcpy
# and libexec_clear_memset) are reimplemented in protect.c directly.
SRCS+=	exec_elf.c
.PATH:	${NETBSDSRCDIR}/minix/lib/libexec
CPPFLAGS.exec_elf.c+=		-I${NETBSDSRCDIR}/minix/lib/libexec

# Compile the libsa printf/subr_prf and _cpufeature in the paged kernel
# namespace so the linker doesn't fall back to libminc.a (no -mcmodel=kernel).
SRCS+=	printf.c subr_prf.c _cpufeature.c _cpuid.S get_bp.S read_tsc.S
.PATH:	${NETBSDSRCDIR}/sys/lib/libsa
.PATH:	${NETBSDSRCDIR}/minix/lib/libc/arch/${MACHINE_ARCH}

# Remaining helper objects from directories that cannot be added to .PATH
# safely because of conflicting filenames.  atoi.o and the basic string/quad
# objects already have source rules above for the unpaged build.
get_randomness.o: ${NETBSDSRCDIR}/minix/lib/libsys/arch/x86_64/get_randomness.c
read_tsc_64.o:	${NETBSDSRCDIR}/minix/lib/libc/gen/read_tsc_64.c
memcmp.o:	${NETBSDSRCDIR}/common/lib/libc/arch/x86_64/string/memcmp.S
strcat.o:	${NETBSDSRCDIR}/common/lib/libc/arch/x86_64/string/strcat.S
strncpy.o:	${NETBSDSRCDIR}/common/lib/libc/string/strncpy.c
strlcpy.o:	${NETBSDSRCDIR}/common/lib/libc/string/strlcpy.c
strlcat.o:	${NETBSDSRCDIR}/common/lib/libc/string/strlcat.c

KERNEL_LIB_SRCS= \
	atoi.c strcmp.S strcpy.S strlen.S strncmp.c \
	memcpy.S memmove.S memset.S memcmp.S strcat.S \
	strncpy.c strlcpy.c strlcat.c \
	udivdi3.c umoddi3.c qdivrem.c \
	get_randomness.c read_tsc_64.c
KERNEL_LIB_OBJS= ${KERNEL_LIB_SRCS:R:S/$/.o/}

# These objects come from the explicit rules above, not from SRCS, so
# bsd.dep.mk makes no .d for them.  Have the compiler write one (-MD) and read
# it back, so a header change still rebuilds them under MKUPDATE.
.for s in ${KERNEL_LIB_SRCS}
CPPFLAGS.${s}+=	-MD
.sinclude "${.OBJDIR}/${s:R}.d"
.endfor
CLEANFILES+=	${KERNEL_LIB_SRCS:R:S/$/.d/}

SRCS+=	exception.c i8259.c oxpcie.c \
	do_iopenable.c do_readbios.c do_sdevio.c \
	usermapped_data_arch.c usermapped_glo_ipc.S \
	io_inb.S io_inl.S io_intr.S io_inw.S io_outb.S io_outl.S io_outw.S

OBJS.kernel+=	${UNPAGED_OBJS} ${KERNEL_LIB_OBJS}

.if ${USE_ACPI} != "no"
SRCS+= acpi.c
CPPFLAGS+= -DUSE_ACPI
.endif

.if ${USE_APIC} != "no"
SRCS+= apic.c apic_asm.S arch_smp.c trampoline.S
CPPFLAGS+= -DUSE_APIC
.endif

.if ${USE_DEBUGREG} != "no"
SRCS+=  breakpoints.c debugreg.S
.endif

.if ${USE_WATCHDOG} != "no"
SRCS+= arch_watchdog.c
CPPFLAGS+= -DUSE_WATCHDOG
.endif

head.o mpx.o klib.o: procoffsets.h sconst.h

SRCS+= procoffsets.h

PROCOFFSETSCF=procoffsets.cf

.PATH: ${NETBSDSRCDIR}/minix/include/arch/${MACHINE_ARCH}/include

procoffsets.h: ${PROCOFFSETSCF} kernel.h proc.h stackframe.h archtypes.h
	${_MKTARGET_CREATE}
	${TOOL_CAT} ${HERE}/${PROCOFFSETSCF} | \
		${TOOL_GENASSYM} -- ${CC} ${CFLAGS:N-Wa,*} \
		${CPPFLAGS} ${PROF} ${${USE_BITCODE:Uno} == "yes":? -fno-lto:} \
		${GENASSYM_CPPFLAGS} >$@.tmp && \
	  mv -f $@.tmp $@

sconst.h: procoffsets.h
