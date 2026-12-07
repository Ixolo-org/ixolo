# MINIX-specific servers/drivers options
.include <bsd.own.mk>

# Services and drivers are static PIEs only with MKPIE_SERVICES=yes.  RS,
# VM and (for VM) the kernel load a PIE service at the fixed base
# LIBEXEC_PIE_BASE_LOW, never a random one: SEF live update and stateful
# restart need the old and new instance at the same addresses.  So a PIE
# service gains no randomization yet; the option tests those load paths
# and prepares for it.  The kernel includes this file but sets NOPIE itself.
.if ${MKPIE_SERVICES:Uno} == "no"
NOPIE=	yes
.endif

# No stack protector for system services yet: libminc's guard is never
# seeded, and its __stack_chk_fail is not fit for a service.
USE_SSP=	no

# LSC: Our minimal c library has no putchar, which is called by the builtin
#      functions of the compiler, so prevent using them.

AFLAGS+= -D__ASSEMBLY__
COPTS+= -fno-builtin

# KVM's x86 instruction emulator does not support SSE2 (XMM) memory stores
# when handling EPT violations on write-faults to lazily-mapped pages.
# Disable the auto-vectorizers for amd64 services to prevent xorps+movups
# / movq-xmm patterns for struct initialization.
.if ${MACHINE_ARCH} == "x86_64"
CFLAGS+= -fno-slp-vectorize -fno-vectorize
.endif

# For MKCOVERAGE builds, enable coverage options.
.if ${MKCOVERAGE:Uno} == "yes"
CPPFLAGS+= ${COVCPPFLAGS}
LDADD+= ${COVLDADD}
.endif # ${MKCOVERAGE:Uno} == "yes"

# LSC Static linking, order matters!
# We can't use --start-group/--end-group as they are not supported by our
# version of clang.

# 1. No default libs
LDADD:= -nodefaultlibs ${LDADD}

# The x86_64 kernel links no userland archive: those are built with SSE and
# a red zone, both unsafe in Ring 0 (see minix/kernel/arch/x86_64/Makefile.inc).
.if ${PROG:U} != "kernel" || ${MACHINE_ARCH} != "x86_64"
# 2. Services system library
LDADD+= -lsys
DPADD+= ${LIBSYS}

# 3. Minimal C library, if libc had not yet been added
.if ${LDADD:M-lc} == ""
LDADD+= -lminc
DPADD+= ${LIBMINC}
.endif # empty(${LDADD:M-lc})
.endif # !x86_64 kernel

.if ${PROG:U} != "kernel"
.if ${HAVE_LIBGCC_EH:Uyes} == "yes"
LDADD+= -lgcc_eh
.endif
.endif # ${PROG:U} != "kernel"

# Get (more) internal minix definitions and declarations.
CPPFLAGS += -D_MINIX_SYSTEM=1

# For MKMAGIC builds, link services against libmagicrt and run the magic pass
# on them, unless they have specifically requested to be built without bitcode.
.if ${USE_BITCODE:Uno} == "yes" && ${USE_MAGIC:Uno} == "yes"
LIBMAGICST?= ${DESTDIR}${LIBDIR}/libmagicrt.bcc
MAGICPASS?= ${NETBSDSRCDIR}/minix/llvm/bin/magic.so

DPADD+= ${LIBMAGICST} ${MAGICPASS}

.for _P in ${PROGS:U${PROG}}
BITCODE_LD_FLAGS_1ST.${_P}?= ${LIBMAGICST}
.endfor

MAGICFLAGS?=
OPTFLAGS+= -load ${MAGICPASS} -magic ${MAGICFLAGS}

# For MKASR builds, generate an additional set of rerandomized service
# binaries.
.if ${USE_ASR:Uno} == "yes"
ASRPASS?= ${NETBSDSRCDIR}/minix/llvm/bin/asr.so
ASRCOUNT?= 3
ASRDIR?= /usr/service/asr

DPADD+= ${ASRPASS}

OPTFLAGS+= -load ${ASRPASS} -asr

# Produce a variable _RANGE that contains "1 2 3 .. ${ASRCOUNT}".  We do not
# want to invoke a shell command to do this; what if the host platform does not
# have seq(1) ?  So, we do it with built-in BSD make features instead.  There
# are probably substantially better ways to do this, though.  Right now the
# maximum ASRCOUNT is 65536 (16**4), which should be plenty.  An ASRCOUNT of 0
# is not supported, nor would it be very useful.
_RANGE= 0
_G0= xxxxxxxxxxxxxxxx
_G= ${_G0:S/x/${_G0}/g:S/x/${_G0}/g:S/x/${_G0}/g}
.for _X in ${_G:C/^(.{${ASRCOUNT}}).*/\1/:S/x/x /g}
_RANGE:= ${_RANGE} ${_RANGE:[#]}
.endfor
_RANGE:= ${_RANGE:[2..-1]}

# Add progname-1, progname-2, progname-3 (etc) to the list of programs to
# generate, and install (just) these to ASRDIR.
PROGS?= ${PROG}
_PROGLIST:= ${PROGS}
.for _N in ${_RANGE}
.for _P in ${_PROGLIST}
PROGS+= ${_P}-${_N}
SRCS.${_P}-${_N}= ${SRCS.${_P}:U${SRCS}}
BITCODE_LD_FLAGS_1ST.${_P}-${_N}:= ${BITCODE_LD_FLAGS_1ST.${_P}}
BINDIR.${_P}-${_N}= ${ASRDIR}
.endfor
.endfor

.endif # ${USE_ASR:Uno} == "yes"
.endif # ${USE_BITCODE:Uno} == "yes" && ${USE_MAGIC:Uno} == "yes"

.include <bsd.prog.mk>

.if ${MKPIE_SERVICES:Uno} != "no"
# SEF identity state transfer (sef_cb_init_identity_state_transfer) copies
# [roundup(&_etext, PAGE_SIZE) .. _brksize) across stateful restarts and
# self-updates, assuming contiguous writable data from the page after the
# text, with no read-only RELRO hole.
STATIC_PIE_LDFLAGS+=	-Wl,-z,norelro -Wl,-z,noseparate-code -Wl,--no-rosegment
.endif
