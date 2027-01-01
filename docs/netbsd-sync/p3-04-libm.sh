#!/bin/sh
# Phase 3, batch 4: libm (0.14) with the headers it needs (<math.h>,
# <tgmath.h>, amd64 <machine/fenv.h>, x86 <machine/ieee.h>) and its tests.
# tests/lib/libm is taken whole from netbsd-11 (t_fmod runs again).
# Regenerates p3-04-libm.tsv from the tree before the batch:
#   sh docs/netbsd-sync/p3-04-libm.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p3-04-libm.tsv \
	--note 'lib/libm/shlib_version=netbsd-11 (0.14, minor bump); set lists updated, 0.11 marked obsolete' \
	--note 'lib/libm/compiler_rt/Makefile.inc=netbsd-11 plus the MINIX block that builds the C versions, not the assembly ones (not PIC ready)' \
	--note 'lib/libm/arch/x86_64/fenv.c=netbsd-11; the MINIX fenv_t initializer went with the MINIX fenv.h' \
	--note 'sys/arch/amd64/include/fenv.h=netbsd-11; the MINIX copy was the i386 header (16-bit x87 fields with padding, same layout) and counted FE_DENORMAL in FE_ALL_EXCEPT' \
	--note 'include/math.h=netbsd-11: the declarations hidden under __minix are in libm now' \
	--note 'lib/libm/Makefile=netbsd-11; MINIX adds -frounding-math for clang too (netbsd-11 only for gcc): without it clang moves rint() past fesetenv() in nearbyint()' \
	--note 'lib/libm/src/s_remquo.c=netbsd-11 (ours had no RCS id, so it was never updated; fixes the quotient sign, t_remquo)' \
	--note 'lib/libm/src/s_remquof.c=netbsd-11 (ours had no RCS id)' \
	--note 'lib/libm/src/s_fdim.c=netbsd-11 (ours had no RCS id)' \
	--note 'lib/libm/man/fdim.3=netbsd-11 (ours had no RCS id)' \
	--note 'lib/libm/man/fmax.3=netbsd-11 (ours had no RCS id)' \
	--note 'tests/lib/libm/Makefile=netbsd-11' \
	lib/libm include/math.h include/tgmath.h \
	sys/arch/amd64/include/fenv.h sys/arch/x86/include/ieee.h \
	tests/lib/libm
