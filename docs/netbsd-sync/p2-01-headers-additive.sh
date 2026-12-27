#!/bin/sh
# Phase 2, step 1: the additive headers (PHASE2.md, list A).  Regenerates
# p2-01-headers-additive.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-01-headers-additive.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).
#
# A header must not promise what MINIX does not do: declarations and flags
# for things libc or the servers do not implement yet stay behind __minix
# and are listed in the notes.

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-01-headers-additive.tsv \
	--note 'include/dlfcn.h=netbsd-11 plus Dl_info exposed under _POSIX_C_SOURCE >= 202405L for dladdr()' \
	--note 'include/lwp.h=netbsd-11 keeping const struct timespec * on _lwp_park() on MINIX (PM does not write back remaining time)' \
	--note 'include/malloc.h=netbsd-11, with the jemalloc 5 API (mallocx, mallctl, malloc_conf_*, ...) behind !__minix: MINIX keeps the older jemalloc' \
	--note 'include/math.h=netbsd-11, with sincos*/cospi*/sinpi*/tanpi*/lgammal_r behind !__minix: not in MINIX libm yet' \
	--note 'include/spawn.h=netbsd-11, with posix_spawn_file_actions_add{,f}chdir behind !__minix until MINIX posix_spawn handles chdir actions (POSIX.1-2024)' \
	--note 'include/util.h=netbsd-11, with STRPCT_* and strpct_r/strspct_r/strpct_round behind !__minix: not in MINIX libutil yet' \
	--note 'sys/sys/atomic.h=netbsd-11, with membar_acquire/membar_release behind !__minix: not exported by MINIX libc yet' \
	--note 'sys/sys/fcntl.h=netbsd-11; <sys/stat.h> still comes with _NETBSD_SOURCE on MINIX until getty, ld.elf_so and others get their explicit includes; O_EXEC, O_CLOFORK, O_REGULAR, FD_CLOFORK, F_DUPFD_CLOFORK, F_DUPFD_CLOBOTH, F_GETPATH, FEXEC, and file seals behind !__minix (also excluded from _KERNEL O_MASK/FMASK); removed duplicate unguarded posix_fallocate()' \
	--note 'sys/sys/filio.h=netbsd-11, with FIOSEEKDATA/FIOSEEKHOLE behind !__minix: not in MINIX VFS yet' \
	--note 'sys/sys/sem.h=netbsd-11, with semtimedop() behind !__minix: the IPC server does not implement it yet' \
	--note 'sys/sys/spawn.h=netbsd-11, with FAE_CHDIR/FAE_FCHDIR and chdir member behind !__minix until MINIX posix_spawn handles them' \
	--note 'sys/sys/unistd.h=netbsd-11; _POSIX_CPUTIME, _POSIX_THREAD_CPUTIME and _POSIX_THREAD_PRIO_PROTECT are true on MINIX (and wired up in sysconf.c); _SC_AVPHYS_PAGES behind !__minix; removed duplicate _SC_TIMER_MAX.._SC_RTSIG_MAX block' \
	--note 'sys/net/if_ether.h=kept: 1.91 puts khook_list_t and kmutex_t in struct ethercom, which needs the netbsd-11 net/if.h; moved to the routing-socket step (PHASE2 step 9)' \
	--note 'sys/sys/stdint.h=kept: 1.8 guards the intN_t typedefs with _BSD_INTN_T_, which must change together with sys/types.h (PHASE2 step 4)' \
	--note 'sys/sys/syslimits.h=netbsd-11; DELAYTIMER_MAX is 0x7fffffff on MINIX, the limit PM really has (it defined its own INT_MAX until now)' \
	--note 'include/stdnoreturn.h=added' \
	--note 'tools/compat/nl_types.h=MINIX: __LOCALE_T_DECLARED on non-NetBSD hosts, whose <string.h> has its own locale_t' \
	--note 'sys/sys/semaphore.h=added' \
	 include/arpa/ftp.h include/arpa/nameser.h include/arpa/nameser_compat.h include/arpa/telnet.h include/bitstring.h include/bm.h include/cdbw.h include/ctype.h include/db.h include/dlfcn.h include/err.h include/fmtmsg.h include/kvm.h include/link_aout.h include/login_cap.h include/lwp.h include/malloc.h include/math.h include/md2.h include/mpool.h include/netdb.h include/nl_types.h include/nsswitch.h include/paths.h include/protocols/routed.h include/protocols/rwhod.h include/protocols/talkd.h include/protocols/timed.h include/randomid.h include/resolv.h include/rmt.h include/semaphore.h include/spawn.h include/ssp/string.h include/ucontext.h include/util.h include/utmp.h include/utmpx.h include/stdnoreturn.h sys/sys/acct.h sys/sys/aio.h sys/sys/ansi.h sys/sys/aout_mids.h sys/sys/atomic.h sys/sys/bitops.h sys/sys/boot_flag.h sys/sys/bootblock.h sys/sys/bswap.h sys/sys/cdefs_aout.h sys/sys/cdefs_elf.h sys/sys/chio.h sys/sys/clockctl.h sys/sys/common_int_const.h sys/sys/common_limits.h sys/sys/common_lock.h sys/sys/cpuio.h sys/sys/ctype_bits.h sys/sys/dirent.h sys/sys/disklabel_acorn.h sys/sys/disklabel_gpt.h sys/sys/disklabel_rdb.h sys/sys/endian.h sys/sys/exec.h sys/sys/extattr.h sys/sys/fcntl.h sys/sys/fd_set.h sys/sys/fdio.h sys/sys/featuretest.h sys/sys/filio.h sys/sys/flashio.h sys/sys/gmon.h sys/sys/ieee754.h sys/sys/ioccom.h sys/sys/ioctl.h sys/sys/ipc.h sys/sys/malloc.h sys/sys/md4.h sys/sys/md5.h sys/sys/msg.h sys/sys/ras.h sys/sys/reboot.h sys/sys/resource.h sys/sys/rmd160.h sys/sys/scsiio.h sys/sys/select.h sys/sys/sem.h sys/sys/sha1.h sys/sys/sha2.h sys/sys/shm.h sys/sys/sigtypes.h sys/sys/spawn.h sys/sys/stat.h sys/sys/stdarg.h sys/sys/stdint.h sys/sys/swap.h sys/sys/syslimits.h sys/sys/tape.h sys/sys/termios.h sys/sys/timepps.h sys/sys/timex.h sys/sys/tls.h sys/sys/trace.h sys/sys/tree.h sys/sys/unistd.h sys/sys/uuid.h sys/sys/vmmeter.h sys/sys/wdog.h sys/sys/semaphore.h sys/net/ethertypes.h sys/net/if_ether.h sys/net/if_types.h sys/netinet/in_systm.h tools/compat/nl_types.h
