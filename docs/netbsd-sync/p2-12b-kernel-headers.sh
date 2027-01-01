#!/bin/sh
# Phase 2, step 12b: kernel-only headers (PHASE2.md decision 4, class C).
# These sys/sys and sys/netinet headers are NetBSD kernel internals that
# MINIX installs but doesn't use: nothing outside sys/ includes them, or
# their userland view (unifdef -U_KERNEL -U_KERNEL_OPT -U_KMEMUSER -U_MODULE
# -U_STANDALONE -U_RUMPKERNEL, comments stripped) is the same as netbsd-11's.
# They are taken whole from netbsd-11.  sys/sys/disklabel_gpt.h is left out
# (its only difference is MINIX's GPT_ENT_TYPE_MINIX_MFS); sys/sys/sleepq.h
# is left out because netbsd-11's includes <sys/wchan.h> and <sys/sleeptab.h>,
# which do not exist in Ixolo yet; sys/sys/Makefile and the headers new
# upstream wait for the step that installs them.
# Regenerates p2-12b-kernel-headers.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-12b-kernel-headers.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-12b-kernel-headers.tsv \
	sys/netinet/if_inarp.h \
	sys/sys/agpio.h \
	sys/sys/audioio.h \
	sys/sys/bufq.h \
	sys/sys/bufq_impl.h \
	sys/sys/bus.h \
	sys/sys/bus_proto.h \
	sys/sys/cctr.h \
	sys/sys/clock.h \
	sys/sys/cpu.h \
	sys/sys/cpu_data.h \
	sys/sys/devmon.h \
	sys/sys/domain.h \
	sys/sys/dtrace_bsd.h \
	sys/sys/envsys.h \
	sys/sys/eventvar.h \
	sys/sys/filedesc.h \
	sys/sys/fstrans.h \
	sys/sys/gcq.h \
	sys/sys/intr.h \
	sys/sys/intrio.h \
	sys/sys/ipi.h \
	sys/sys/kern_ctf.h \
	sys/sys/kernel.h \
	sys/sys/kernhist.h \
	sys/sys/kobj.h \
	sys/sys/kobj_impl.h \
	sys/sys/kprintf.h \
	sys/sys/ksem.h \
	sys/sys/lock.h \
	sys/sys/lockdebug.h \
	sys/sys/lua.h \
	sys/sys/msgbuf.h \
	sys/sys/mutex.h \
	sys/sys/optstr.h \
	sys/sys/pax.h \
	sys/sys/pipe.h \
	sys/sys/pmf.h \
	sys/sys/power.h \
	sys/sys/pserialize.h \
	sys/sys/rnd.h \
	sys/sys/rndsource.h \
	sys/sys/scanio.h \
	sys/sys/spl.h \
	sys/sys/syscallargs.h \
	sys/sys/syscallvar.h \
	sys/sys/timetc.h \
	sys/sys/timevar.h \
	sys/sys/uidinfo.h \
	sys/sys/userret.h \
	sys/sys/verified_exec.h \
	sys/sys/vfs_syscalls.h \
	sys/sys/videoio.h \
	sys/sys/vmem.h \
	sys/sys/vmem_impl.h \
	sys/sys/vnode_if.h \
	sys/sys/wapbl.h \
	sys/sys/wapbl_replay.h \
	sys/sys/workqueue.h \
	sys/sys/xcall.h
