#!/bin/sh
# Batch 12: the small lib/libc directories (termios, compat-43, ssp, atomic,
# md, cdb, thread-stub, misc, gmon, tls, dlfcn, include, softfloat).
# Regenerates 12-libc-small.tsv from the tree before the batch:
#   sh docs/netbsd-sync/12-libc-small.sh <commit before the batch>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the batch>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/12-libc-small.tsv \
	--note 'lib/libc/termios/tcgetwinsize.c=added: tcgetwinsize/tcsetwinsize (POSIX.1-2024), new in libc 12.205' \
	--note 'lib/libc/termios/tcsetwinsize.c=added' \
	--note 'lib/libc/termios/tcgetwinsize.3=added' \
	--note 'lib/libc/ssp/ssp_redirect.c=added from netbsd-11 (new in libc 12.205; pairs with <ssp/ssp.h> v1.16+ extern __gnu_inline__)' \
	--note 'lib/libc/atomic/Makefile.inc=netbsd-11, with membar_acquire/membar_release MLINKs under !__MINIX until libc exports them' \
	--note 'lib/libc/include/atexit.h=moved from lib/libc/stdlib as upstream' \
	--note 'lib/libc/include/__sysctl.h=added: used by misc/stack_protector.c' \
	--note 'lib/libc/include/arc4random.h=added (used by gen/arc4random.c when that is merged)' \
	--note 'lib/libc/include/futex_private.h=not added: MINIX has no futex(2)' \
	--note 'lib/libc/tls/tls.c=kept: MINIX static-PIE handling (AT_BASE, PT_GNU_RELRO guard) and the TLS variant II alignment fix; upstream reworked the same layout, so it is merged with ld.elf_so (phase 4)' \
	--note 'lib/libc/misc/initfini.c=kept: 1.17 needs csu-common.h and the matching lib/csu (environ/__progname as common symbols); merged with lib/csu' \
	--note 'lib/libc/compiler_rt/Makefile.inc=kept: 1.54 lists sources of the netbsd-11 sys/external/bsd/compiler_rt, which MINIX does not have yet; merged with it' \
	--note 'lib/libc/dlfcn/dlfcn_elf.c=taken from netbsd-11 (membar_producer enabled, break on PT_PHDR), except the PT_PHDR load bias: netbsd-11 subtracts p_vaddr from the PT_PHDR entry'\''s own address, which is wrong when PT_PHDR is not the first header; MINIX keeps dlpi_phdr (test181)' \
	--note 'lib/libc/thread-stub/thread-stub.c=taken from netbsd-11: the exported __libc_tsd and sched_yield via _sys_sched_yield were MINIX backports of the same changes' \
	--note 'lib/libc/softfloat/softfloat-specialize=MINIX uses kill(getpid(), SIGFPE) instead of sigqueueinfo() (avoiding infinite loop in float_raise); softfloat is not built on x86' \
	--note 'sys/sys/termios.h=taken from netbsd-11 plus #ifndef _KERNEL and __BEGIN_DECLS/__END_DECLS around tcgetwinsize/tcsetwinsize' \
	--note 'sys/sys/ttycom.h=taken from netbsd-11 (POSIX/NETBSD_SOURCE split for struct winsize) keeping MINIX TIOCSFON/KIOC* inside _NETBSD_SOURCE || _SYS_IOCTL_H_' \
	--note 'include/cdbw.h=taken from netbsd-11 (const char * matching cdbw.c)' \
	--note 'include/ssp/string.h=taken from netbsd-11 (const void * matching memmove_chk.c)' \
	lib/libc/termios lib/libc/compat-43 lib/libc/ssp lib/libc/atomic \
	lib/libc/md lib/libc/cdb lib/libc/thread-stub lib/libc/misc \
	lib/libc/gmon lib/libc/tls lib/libc/dlfcn lib/libc/compiler_rt \
	lib/libc/include lib/libc/softfloat lib/libc/stdlib/atexit.h \
	sys/sys/termios.h sys/sys/ttycom.h include/cdbw.h include/ssp/string.h
