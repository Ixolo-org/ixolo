#!/bin/sh
# Phase 2, step 4: <sys/types.h> with <sys/idtype.h>, <sys/stdint.h> and the
# x86 <machine/types.h> (PHASE2.md), plus what they pull along: the uvm
# headers MINIX had at their 2015 revisions, <sys/ktrace.h>, and NetBSD's
# 2016 change that defines _KERNTYPES for the programs that read kernel
# structures (share/mk/bsd.prog.mk for RUMPPRG, and a few Makefiles).
# Regenerates p2-04-types.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-04-types.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-04-types.tsv \
	--note 'sys/sys/types.h=netbsd-11: the _BSD_INTn_T_ guards; idtype_t moves to <sys/idtype.h>' \
	--note 'sys/sys/idtype.h=netbsd-11: idtype_t is the enum (int width, as before; PM gets it as an int)' \
	--note 'sys/arch/amd64/include/types.h=netbsd-11: paddr_t, vaddr_t, register_t only with _KERNEL/_KMEMUSER/_KERNTYPES/_STANDALONE; MINIX defines _KERNTYPES for _MINIX_SYSTEM and keeps __HAVE_OLD_DISKLABEL until disklabel.h (step 7)' \
	--note 'sys/arch/i386/include/types.h=netbsd-11 with MINIX'\''s TLS guard and the same _MINIX_SYSTEM rule' \
	--note 'sys/uvm/uvm_param.h=netbsd-11: VM_MAXID is gone; nothing used it' \
	--note 'sys/sys/sem.h=MINIX: the kernel prototypes MINIX exposes take __register_t' \
	--note 'lib/libpuffs/puffs.h=MINIX: __register_t as in netbsd-11 (the full merge goes with libpuffs)' \
	--note 'sys/fs/puffs/puffs_msgif.h=MINIX: __register_t as in netbsd-11 (the full merge goes with libpuffs)' \
	--note 'sys/arch/amd64/include/multiboot.h=MINIX: __uint64_t for what was paddr_t; <minix/type.h> brings it into ordinary programs' \
	--note 'include/unistd.h=the _BSD_INTPTR_T_ guard from netbsd-11' \
	--note 'sys/netinet/in.h=the _BSD_UINTn_T_ guards from netbsd-11' \
	--note 'libexec/ld.elf_so/paths.c=drops the unused <sys/mbuf.h>, as netbsd-11 does' \
	sys/sys/types.h sys/sys/idtype.h sys/sys/stdint.h \
	sys/arch/amd64/include/types.h sys/arch/i386/include/types.h \
	sys/uvm/uvm_extern.h sys/uvm/uvm_map.h sys/uvm/uvm_pager.h \
	sys/uvm/uvm_pmap.h sys/uvm/uvm_param.h sys/sys/ktrace.h sys/sys/sem.h \
	lib/libpuffs/puffs.h sys/fs/puffs/puffs_msgif.h \
	sys/arch/amd64/include/multiboot.h include/unistd.h sys/netinet/in.h \
	libexec/ld.elf_so/paths.c share/mk/bsd.prog.mk
