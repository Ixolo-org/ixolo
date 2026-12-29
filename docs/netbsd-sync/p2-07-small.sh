#!/bin/sh
# Phase 2, step 7: the small header changes MINIX does not depend on
# (PHASE2.md): <sys/exec_elf.h> (DF_1_BIND_NOW is now DF_1_NOW: ld.elf_so and
# test182 follow), <link_elf.h>, <sys/disklabel.h>, <sys/dkio.h> with the amd64
# <machine/disklabel.h> (netbsd-11's minor layout, so MINIX's
# __HAVE_OLD_DISKLABEL in <machine/types.h> goes), <sys/siginfo.h> (siginfo_t
# stays 128 bytes, offsets unchanged) and the netinet headers that drop
# __packed (sizes unchanged; alignment rises to 2 or 4).  The amd64
# <machine/elf_machdep.h> gains KERN_ELFSIZE, which the new exec_elf.h uses
# with _KERNEL (VFS's exec.c).
# Regenerates p2-07-small.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-07-small.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-07-small.tsv \
	--note 'sys/sys/exec_elf.h=netbsd-11 keeping MINIX'\''s ELF note name; DF_1_BIND_NOW is DF_1_NOW (ld.elf_so headers.c, test182)' \
	--note 'sys/arch/amd64/include/disklabel.h=netbsd-11: MAXPARTITIONS 16 with the generic minor layout; __HAVE_OLD_DISKLABEL dropped from <machine/types.h>' \
	--note 'sys/arch/amd64/include/elf_machdep.h=MINIX'\''s file plus netbsd-11'\''s KERN_ELFSIZE' \
	--note 'sys/sys/dkio.h=netbsd-11 with DIOCGSECTORALIGN behind !__minix until <sys/disk.h> defines struct disk_sectoralign' \
	--note 'sys/sys/siginfo.h=netbsd-11: new _syscall and _ptrace_state members fit in the 128-byte siginfo_t; offsets unchanged' \
	include/link_elf.h sys/sys/exec_elf.h sys/sys/disklabel.h sys/sys/dkio.h \
	sys/sys/siginfo.h sys/arch/amd64/include/disklabel.h \
	sys/arch/amd64/include/types.h sys/arch/amd64/include/elf_machdep.h \
	sys/arch/i386/include/elf_machdep.h \
	sys/netinet/if_ether.h sys/netinet/igmp.h sys/netinet/ip.h \
	sys/netinet/ip6.h sys/netinet/ip_carp.h sys/netinet/ip_mroute.h \
	sys/netinet/tcp.h sys/netinet/udp.h
