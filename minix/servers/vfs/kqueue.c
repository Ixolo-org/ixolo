/* This file implements kqueue(2) and kevent(2).
 *
 * A kqueue is a file descriptor on an anonymous pipe-file-system node, with a
 * struct kqueue hanging off its filp.  Its knotes name what the process wants
 * to hear about:
 *  - EVFILT_READ and EVFILT_WRITE on a descriptor.  For pipes, sockets and
 *    devices, readiness comes from the select machinery (select.c), which
 *    a waiting kevent call uses as a select call would: no driver protocol
 *    of its own.  For regular files, readiness is the BSD one: readable while
 *    the file position is below the size (data: the bytes left), always
 *    writable; writes to the file wake up waiters.
 *  - EVFILT_VNODE, on any open file or directory: NOTE_WRITE (a write, or an
 *    entry added, removed or renamed in a directory), NOTE_EXTEND (a file
 *    grown), NOTE_ATTRIB (mode, owner, times, size), NOTE_LINK (link count
 *    changed), NOTE_DELETE (last link removed) and NOTE_RENAME (renamed).
 *    VFS reports them where it makes the change (see kq_vnode_note()
 *    callers), as the BSDs do in their file systems.  NOTE_REVOKE is
 *    accepted but never reported: a file system with open files, as a
 *    watched file is, cannot be unmounted.
 *  - EVFILT_TIMER, periodic or one-shot, in milliseconds or the unit that
 *    NOTE_SECONDS, NOTE_USECONDS or NOTE_NSECONDS says; NOTE_ABSTIME makes
 *    it fire once at that time of day (since the Epoch).
 *  - EVFILT_USER, triggered by NOTE_TRIGGER.
 *  - EVFILT_SIGNAL: the times a signal was posted to the process (the one
 *    whose descriptor table the kqueue belongs to), whether it was then
 *    caught, ignored or blocked.  PM tells VFS of them (VFS_PM_KQ_SIGNAL),
 *    only for processes that VFS has said have such knotes (kq_sig_sync()).
 *  - EVFILT_PROC, on a process by its pid: NOTE_EXIT (data: its wait status),
 *    NOTE_FORK and NOTE_EXEC, which VFS hears of from PM anyway.  With
 *    NOTE_TRACK, a child forked gets a knote of its own (with NOTE_CHILD, data
 *    the parent's pid), or the parent's gets NOTE_TRACKERR if there is no
 *    room.  The process must have the caller's real user id and its effective
 *    user id must be the same (not set-id), unless the caller is root.  When
 *    the process exits, its knote is reported with EV_EOF and removed, as on
 *    the BSDs, whether NOTE_EXIT was asked for or not.
 *    Both filters always act as if EV_CLEAR was given, as on the BSDs.
 * Other filters fail with EINVAL.
 *
 * Readiness is level-triggered and evaluated anew whenever events are
 * collected.  EV_CLEAR clears the state there is (user events, timers, vnode
 * notes).  On EVFILT_READ and EVFILT_WRITE it makes the event edge-triggered,
 * as the BSDs have it: once reported, it is not reported again, however long
 * the descriptor stays ready, until something has changed: data or room
 * added to a pipe (kq_pipe_change()), a write to a regular file, a readiness
 * notification from a driver, or a call on the descriptor itself that may
 * have taken the data or the room (read, write, send, receive, accept; see
 * filp_rdgen).  Readiness is then evaluated once more.  So a socket that
 * stays writable is reported once, not on every call.  Two differences from
 * the BSDs: a descriptor that is reported again after a call on it may give
 * an event a BSD would not (spurious readiness is allowed), and a socket that
 * was reported and then neither read from nor written to is not reported for
 * new data until it is: its driver tells only of readiness, and it was ready
 * already.  Applications that use EV_CLEAR read or write until EAGAIN anyway.
 *
 * As on the BSDs, a kqueue belongs to the descriptor table it was created in:
 * a child process inheriting the descriptor cannot use it (EBADF), and
 * closing a descriptor removes its knotes.
 */

#include "fs.h"
#include <sys/event.h>
#include <sys/stat.h>
#include <signal.h>
#include <minix/callnr.h>
#include <minix/com.h>
#include <minix/u64.h>
#include <assert.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include "file.h"
#include "vnode.h"

#define KQ_MAXKNOTES	OPEN_MAX * 4	/* knotes per kqueue */
#define KQ_CHUNK	32		/* kevents copied in or out at once */

struct knote {
  uintptr_t kn_ident;
  uint32_t kn_filter;
  uint32_t kn_flags;		/* EV_* as given, minus actions */
  uint32_t kn_fflags;
  int64_t kn_data;
  void *kn_udata;
  uint64_t kn_ext[2];		/* ext[2], ext[3]: passed through */
  int kn_disabled;
  int kn_triggered;		/* EVFILT_USER */
  struct filp *kn_filp;		/* EVFILT_READ, _WRITE, _VNODE */
  clock_t kn_expire;		/* EVFILT_TIMER: next expiry (uptime) */
  clock_t kn_period;		/* EVFILT_TIMER: in ticks; 0 if one-shot */
  uint32_t kn_pending;		/* EVFILT_VNODE, _PROC: notes not reported */
  int kn_gone;			/* EVFILT_PROC: the process has exited */
  int kn_watch;			/* counted in kq_watchers */
  int kn_pipe;			/* _READ, _WRITE on a pipe: in kq_pipers */
  int kn_armed;			/* EV_CLEAR on _READ, _WRITE: may report */
  unsigned int kn_gen;		/* ... and the filp's I/O count when it did */
};

struct kqueue {
  struct kqueue *kq_next;	/* on the list of all kqueues */
  struct filedesc *kq_fdtab;	/* descriptor table it belongs to */
  struct knote *kq_knotes;	/* the knotes, kq_nknotes of them */
  int kq_nknotes;
  int kq_maxknotes;		/* room in kq_knotes */
  int kq_busy;			/* do_kevent() calls using it */
  int kq_nsignals;		/* EVFILT_SIGNAL knotes */
  int kq_dead;			/* closed meanwhile: free when not busy */
};

static struct kqueue *kq_list;

static struct knote *kq_find(struct kqueue *kq, uintptr_t ident,
	uint32_t filter);
static int kq_watchers;		/* knotes waiting for vnode changes */
static int kq_pipers;		/* knotes on the data or room of pipes */
static int kq_procs;		/* EVFILT_PROC knotes */

#define KQ_PROC_NOTES	(NOTE_EXIT | NOTE_FORK | NOTE_EXEC | NOTE_TRACK)

/* Is clock time 'a' before 'b'?  Uptimes wrap, and clock_t is unsigned and
 * may be narrower than long.
 */
static int kq_before(clock_t a, clock_t b)
{
  return (clock_t) (a - b) > ((clock_t) -1 >> 1);
}

static int kq_is_fdfilter(uint32_t filter)
{
  return filter == EVFILT_READ || filter == EVFILT_WRITE ||
	filter == EVFILT_VNODE;
}

static unsigned int kq_gen(struct knote *kn)
{
/* The count of reading (EVFILT_READ) or writing calls on the knote's filp. */
  return kn->kn_filter == EVFILT_READ ? kn->kn_filp->filp_rdgen :
	kn->kn_filp->filp_wrgen;
}

static int kq_may_report(struct knote *kn)
{
/* May the given EVFILT_READ or EVFILT_WRITE knote be reported, if ready?
 * With EV_CLEAR, only if something has changed since it last was.
 */
  return !(kn->kn_flags & EV_CLEAR) || kn->kn_armed ||
	kq_gen(kn) != kn->kn_gen;
}

static int kq_is_regular(struct filp *f)
{
  return f->filp_vno != NULL && S_ISREG(f->filp_vno->v_mode);
}

/*===========================================================================*
 *				kq_sig_sync				     *
 *===========================================================================*/
static void kq_sig_sync(struct filedesc *fdtab)
{
/* A kqueue of the given descriptor table has gained its first EVFILT_SIGNAL
 * knote or lost its last.  If that changes whether the process has any, tell
 * PM, which then tells VFS of the signals posted to it, or stops doing so.
 */
  struct kqueue *kq;
  message m;
  int r, watch;

  if (fdtab == NULL)
	return;			/* the process is gone */

  watch = FALSE;
  for (kq = kq_list; kq != NULL; kq = kq->kq_next) {
	if (kq->kq_fdtab == fdtab && kq->kq_nsignals > 0) {
		watch = TRUE;
		break;
	}
  }
  if (watch == fdtab->fd_kqsig)
	return;
  fdtab->fd_kqsig = watch;

  if (fproc[fdtab - fdesc].fp_endpoint == NONE)
	return;

  /* The table is in its process's slot; threads share their leader's. */
  memset(&m, 0, sizeof(m));
  m.m_type = VFS_PM_KQ_SIGWATCH;
  m.VFS_PM_ENDPT = fproc[fdtab - fdesc].fp_endpoint;
  m.VFS_PM_KQ_WATCH = watch;
  if ((r = asynsend3(PM_PROC_NR, &m, AMF_NOREPLY)) != OK)
	printf("VFS: cannot tell PM to watch signals: %d\n", r);
}

static void kq_remove(struct kqueue *kq, int i)
{
  struct knote *kn = &kq->kq_knotes[i];
  int sigs_gone = FALSE;

  if (kn->kn_watch)
	kq_watchers--;
  if (kn->kn_pipe)
	kq_pipers--;
  if (kn->kn_filter == EVFILT_PROC)
	kq_procs--;
  if (kn->kn_filter == EVFILT_SIGNAL && --kq->kq_nsignals == 0)
	sigs_gone = TRUE;
  *kn = kq->kq_knotes[--kq->kq_nknotes];
  if (sigs_gone)
	kq_sig_sync(kq->kq_fdtab);
}

/* Make room for one more knote.  Pointers to knotes go stale. */
static int kq_grow(struct kqueue *kq)
{
  struct knote *nk;
  int max;

  if (kq->kq_nknotes < kq->kq_maxknotes)
	return(OK);
  max = kq->kq_maxknotes ? kq->kq_maxknotes * 2 : 8;
  if (max > KQ_MAXKNOTES)
	return(ENOMEM);
  if ((nk = realloc(kq->kq_knotes, max * sizeof(*nk))) == NULL)
	return(ENOMEM);
  kq->kq_knotes = nk;
  kq->kq_maxknotes = max;
  return(OK);
}

/*===========================================================================*
 *				do_kqueue				     *
 *===========================================================================*/
int do_kqueue(void)
{
/* Perform the kqueue1(flags) system call. */
  struct filp *f;
  struct vnode *vp;
  struct vmnt *vmp;
  struct node_details res;
  struct kqueue *kq;
  int r, fd, flags;

  flags = job_m_in.m_lc_vfs_kqueue.flags;
  if (flags & ~(O_CLOEXEC | O_NONBLOCK | O_NOSIGPIPE))
	return(EINVAL);

  if ((kq = calloc(1, sizeof(*kq))) == NULL)
	return(ENOMEM);

  /* The descriptor needs a vnode: take an anonymous node on PFS, as pipes
   * do.  Reads and writes on it fail (see read_write()).
   */
  if ((vmp = find_vmnt(PFS_PROC_NR)) == NULL) panic("PFS gone");
  if ((r = lock_vmnt(vmp, VMNT_READ)) != OK) {
	free(kq);
	return(r);
  }
  if ((vp = get_free_vnode()) == NULL) {
	unlock_vmnt(vmp);
	free(kq);
	return(err_code);
  }
  lock_vnode(vp, VNODE_OPCL);

  if ((r = get_fd(fp, 0, R_BIT, &fd, &f)) != OK) {
	unlock_vnode(vp);
	unlock_vmnt(vmp);
	free(kq);
	return(r);
  }

  r = req_newnode(PFS_PROC_NR, fp->fp_effuid, fp->fp_effgid, I_NAMED_PIPE,
	NO_DEV, &res);
  if (r != OK) {
	unlock_filp(f);
	unlock_vnode(vp);
	unlock_vmnt(vmp);
	free(kq);
	return(r);
  }

  vp->v_fs_e = res.fs_e;
  vp->v_mapfs_e = res.fs_e;
  vp->v_inode_nr = res.inode_nr;
  vp->v_mapinode_nr = res.inode_nr;
  vp->v_mode = res.fmode;
  vp->v_fs_count = 1;
  vp->v_mapfs_count = 1;
  vp->v_ref_count = 1;
  vp->v_size = 0;
  vp->v_vmnt = NULL;
  vp->v_dev = NO_DEV;

  fp->fp_fd->fd_filp[fd] = f;
  f->filp_count = 1;
  f->filp_vno = vp;
  f->filp_flags = O_RDONLY | (flags & ~O_CLOEXEC);
  f->filp_kq = kq;
  if (flags & O_CLOEXEC)
	FD_SET(fd, &fp->fp_fd->fd_cloexec_set);

  kq->kq_fdtab = fp->fp_fd;
  kq->kq_next = kq_list;
  kq_list = kq;

  unlock_filp(f);
  unlock_vmnt(vmp);

  return(fd);
}

/*===========================================================================*
 *				kq_free					     *
 *===========================================================================*/
void kq_free(struct kqueue *kq)
{
/* The last descriptor for a kqueue has been closed. */
  struct kqueue **kqp;

  kq_abort(kq);		/* kevent calls still waiting on it */
  while (kq->kq_nknotes > 0)
	kq_remove(kq, kq->kq_nknotes - 1);
  for (kqp = &kq_list; *kqp != NULL; kqp = &(*kqp)->kq_next) {
	if (*kqp == kq) {
		*kqp = kq->kq_next;
		break;
	}
  }
  if (kq->kq_busy > 0) {
	kq->kq_dead = TRUE;	/* do_kevent() frees it */
	return;
  }
  free(kq->kq_knotes);
  free(kq);
}

/* A do_kevent() call is done with the kqueue. */
static int kq_release(struct kqueue *kq, int r)
{
  if (--kq->kq_busy == 0 && kq->kq_dead) {
	free(kq->kq_knotes);
	free(kq);
  }
  return(r);
}

/*===========================================================================*
 *				kq_fd_closed				     *
 *===========================================================================*/
void kq_fd_closed(struct filedesc *fdtab, int fd)
{
/* A descriptor of the given table has been closed: its knotes go. */
  struct kqueue *kq;
  int i;

  for (kq = kq_list; kq != NULL; kq = kq->kq_next) {
	if (kq->kq_fdtab != fdtab)
		continue;
	for (i = 0; i < kq->kq_nknotes; ) {
		if (kq_is_fdfilter(kq->kq_knotes[i].kn_filter) &&
		    kq->kq_knotes[i].kn_ident == (uintptr_t) fd)
			kq_remove(kq, i);
		else
			i++;
	}
  }
}

/*===========================================================================*
 *				kq_fdtab_gone				     *
 *===========================================================================*/
void kq_fdtab_gone(struct filedesc *fdtab)
{
/* A descriptor table is no longer in use: kqueues of it that live on (as
 * descriptors inherited elsewhere) can no longer be used.
 */
  struct kqueue *kq;

  fdtab->fd_kqsig = FALSE;	/* PM forgets the process too */
  for (kq = kq_list; kq != NULL; kq = kq->kq_next) {
	if (kq->kq_fdtab != fdtab)
		continue;
	kq->kq_fdtab = NULL;
	/* Unusable now (do_kevent() returns EBADF): drop every knote so
	 * EVFILT_PROC/NOTE_TRACK cannot keep growing a dead kqueue.
	 */
	while (kq->kq_nknotes > 0)
		kq_remove(kq, kq->kq_nknotes - 1);
  }
}

/*===========================================================================*
 *				kq_vnode_note				     *
 *===========================================================================*/
void kq_vnode_note(struct vnode *vp, uint32_t notes)
{
/* The given file or directory has changed in the ways that 'notes' (NOTE_*)
 * say.  Tell the EVFILT_VNODE knotes on it that want to know, and wake up the
 * EVFILT_READ and EVFILT_WRITE ones on a regular file that has been written
 * to.
 */
  struct kqueue *kq;
  struct knote *kn;
  int i, wake;

  if (kq_watchers == 0 || vp == NULL)
	return;

  for (kq = kq_list; kq != NULL; kq = kq->kq_next) {
	wake = FALSE;
	for (i = 0; i < kq->kq_nknotes; i++) {
		kn = &kq->kq_knotes[i];
		if (!kn->kn_watch || kn->kn_filp->filp_vno != vp)
			continue;
		if (kn->kn_filter == EVFILT_VNODE) {
			kn->kn_pending |= kn->kn_fflags & notes;
			if (kn->kn_pending == 0)
				continue;
		} else if (!(notes & NOTE_WRITE))
			continue;
		else
			kn->kn_armed = TRUE;	/* a change, for EV_CLEAR */
		wake = TRUE;
	}
	if (wake)
		kq_wake(kq);
  }
}

/*===========================================================================*
 *				kq_vnode_write				     *
 *===========================================================================*/
void kq_vnode_write(struct vnode *vp, int extended)
{
/* The given regular file has been written to, and grown if 'extended'. */

  kq_vnode_note(vp, NOTE_WRITE | (extended ? NOTE_EXTEND : 0));
}

/*===========================================================================*
 *				kq_vnode_watched			     *
 *===========================================================================*/
int kq_vnode_watched(void)
{
/* Is any knote waiting for changes to files?  If not, callers need not look
 * up the files they change only to report it.
 */

  return(kq_watchers > 0);
}

/*===========================================================================*
 *				kq_pipe_change				     *
 *===========================================================================*/
void kq_pipe_change(struct vnode *vp, int ops)
{
/* Data has been written to the given pipe (SEL_RD: there is data to read)
 * or read from it (SEL_WR: there is room to write).  For EV_CLEAR, that is a
 * change even if the other end was ready already, when the select machinery
 * does not report one: report it again, and end waits.  This function MUST
 * NOT block its calling thread.
 */
  struct kqueue *kq;
  struct knote *kn;
  int i;

  if (kq_pipers == 0)
	return;

  for (kq = kq_list; kq != NULL; kq = kq->kq_next) {
	for (i = 0; i < kq->kq_nknotes; i++) {
		kn = &kq->kq_knotes[i];
		if (!kn->kn_pipe || kn->kn_filp->filp_vno != vp ||
		    kn->kn_filter != (ops == SEL_RD ? EVFILT_READ :
		    EVFILT_WRITE) || !(kn->kn_flags & EV_CLEAR) ||
		    kn->kn_armed)
			continue;
		kn->kn_armed = TRUE;
		if (!kn->kn_disabled)
			select_kq_ready(kq, (int) kn->kn_ident, ops);
	}
  }
}

/*===========================================================================*
 *				kq_select_ops				     *
 *===========================================================================*/
int kq_select_ops(struct kqueue *kq, int fd, int ops, int edge)
{
/* The select machinery finds operations 'ops' (SEL_*) ready on descriptor
 * 'fd', for a kevent call waiting on the given kqueue: as they stand now, or,
 * if 'edge', after a change the driver or pipe reported.  Return those that
 * the call wants to hear about: not the EV_CLEAR ones already reported,
 * unless a change has armed them again.  An operation left out ends neither
 * the wait nor, as its notification is used up, takes part in it any more.
 * This function MUST NOT block its calling thread.
 */
  struct knote *kn;

  if ((ops & SEL_RD) && (kn = kq_find(kq, fd, EVFILT_READ)) != NULL) {
	if (edge)
		kn->kn_armed = TRUE;
	if (!kq_may_report(kn))
		ops &= ~SEL_RD;
  }
  if ((ops & SEL_WR) && (kn = kq_find(kq, fd, EVFILT_WRITE)) != NULL) {
	if (edge)
		kn->kn_armed = TRUE;
	if (!kq_may_report(kn))
		ops &= ~SEL_WR;
  }
  return(ops);
}

/*===========================================================================*
 *				kq_signal				     *
 *===========================================================================*/
void kq_signal(int slot, endpoint_t ep, int signo)
{
/* PM tells of a signal posted to the process in the given slot (its leader's),
 * which had EVFILT_SIGNAL knotes.  Count it for them.  This function MUST NOT
 * block its calling thread.
 */
  struct filedesc *fdtab;
  struct kqueue *kq;
  struct knote *kn;

  if (slot < 0 || slot >= NR_PROCS || fproc[slot].fp_endpoint != ep)
	return;			/* gone meanwhile */
  fdtab = &fdesc[slot];

  for (kq = kq_list; kq != NULL; kq = kq->kq_next) {
	if (kq->kq_fdtab != fdtab || kq->kq_nsignals == 0 ||
	    (kn = kq_find(kq, (uintptr_t) signo, EVFILT_SIGNAL)) == NULL)
		continue;
	kn->kn_data++;
	if (!kn->kn_disabled)
		kq_wake(kq);
  }
}

/*===========================================================================*
 *				kq_proc_note				     *
 *===========================================================================*/
void kq_proc_note(pid_t pid, uint32_t note, int64_t data)
{
/* The process with the given pid has exited (NOTE_EXIT, 'data' its wait
 * status) or exec'd (NOTE_EXEC).  Tell its EVFILT_PROC knotes.  This function
 * MUST NOT block its calling thread.
 */
  struct kqueue *kq;
  struct knote *kn;
  int i, wake;

  if (kq_procs == 0)
	return;

  for (kq = kq_list; kq != NULL; kq = kq->kq_next) {
	wake = FALSE;
	for (i = 0; i < kq->kq_nknotes; i++) {
		kn = &kq->kq_knotes[i];
		if (kn->kn_filter != EVFILT_PROC ||
		    kn->kn_ident != (uintptr_t) pid || kn->kn_gone)
			continue;
		if (note == NOTE_EXIT) {
			/* Reported, then removed, whatever it asked for. */
			kn->kn_gone = TRUE;
			if (kn->kn_fflags & NOTE_EXIT)
				kn->kn_data = data;
		}
		kn->kn_pending |= kn->kn_fflags & note;
		if ((kn->kn_gone || kn->kn_pending != 0) && !kn->kn_disabled)
			wake = TRUE;
	}
	if (wake)
		kq_wake(kq);
  }
}

/*===========================================================================*
 *				kq_proc_allowed				     *
 *===========================================================================*/
static int kq_proc_allowed(const struct fproc *watcher,
	const struct fproc *target)
{
/* May 'watcher' monitor 'target' with EVFILT_PROC?  As on NetBSD: if it runs
 * as root, or if the target has its real user id and is not running set-id.
 */
  return watcher->fp_effuid == SU_UID ||
	(watcher->fp_realuid == target->fp_realuid &&
	target->fp_effuid == target->fp_realuid &&
	target->fp_effgid == target->fp_realgid);
}

/*===========================================================================*
 *				kq_proc_fork				     *
 *===========================================================================*/
void kq_proc_fork(pid_t ppid, struct fproc *cp)
{
/* The process 'ppid' has forked off 'cp'.  Tell its EVFILT_PROC knotes; those
 * with NOTE_TRACK get one for the child, alike, provided the kqueue's owner is
 * still permitted to watch it (e.g. parent has not exec'd set-id).  This
 * function MUST NOT block its calling thread.
 */
  struct kqueue *kq;
  struct knote *kn;
  pid_t cpid = cp->fp_pid;
  int i, wake;

  if (kq_procs == 0)
	return;

  for (kq = kq_list; kq != NULL; kq = kq->kq_next) {
	wake = FALSE;
	/* A knote added for the child is at the end, and not the parent's. */
	for (i = 0; i < kq->kq_nknotes; i++) {
		kn = &kq->kq_knotes[i];
		if (kn->kn_filter != EVFILT_PROC ||
		    kn->kn_ident != (uintptr_t) ppid || kn->kn_gone)
			continue;
		kn->kn_pending |= kn->kn_fflags & NOTE_FORK;
		if (kn->kn_fflags & NOTE_TRACK) {
			struct knote *old = kq_find(kq, (uintptr_t) cpid,
			    EVFILT_PROC);

			if (old != NULL) {
				if (old->kn_gone)
					kn->kn_pending |= NOTE_TRACKERR;
			} else if (kq->kq_fdtab == NULL ||
			    !kq_proc_allowed(&fproc[kq->kq_fdtab - fdesc],
			    cp) || kq_grow(kq) != OK) {
				kn->kn_pending |= NOTE_TRACKERR;
			} else {
				struct knote *ck;

				kn = &kq->kq_knotes[i];	/* may have moved */
				ck = &kq->kq_knotes[kq->kq_nknotes++];
				memset(ck, 0, sizeof(*ck));
				ck->kn_ident = (uintptr_t) cpid;
				ck->kn_filter = EVFILT_PROC;
				ck->kn_flags = kn->kn_flags;
				ck->kn_fflags = kn->kn_fflags;
				ck->kn_udata = kn->kn_udata;
				ck->kn_ext[0] = kn->kn_ext[0];
				ck->kn_ext[1] = kn->kn_ext[1];
				ck->kn_pending = NOTE_CHILD;
				ck->kn_data = ppid;
				kq_procs++;
				wake = TRUE;
			}
		}
		if (kn->kn_pending != 0 && !kn->kn_disabled)
			wake = TRUE;
	}
	if (wake)
		kq_wake(kq);
  }
}

/*===========================================================================*
 *				kq_proc_check				     *
 *===========================================================================*/
static int kq_proc_check(pid_t pid)
{
/* May the caller watch the process with the given pid (EVFILT_PROC)? */
  struct fproc *rfp;

  if (pid <= 0)
	return(ESRCH);
  for (rfp = &fproc[0]; rfp < &fproc[NR_PROCS]; rfp++) {
	/* The process, not one of its threads. */
	if (rfp->fp_pid != pid || rfp->fp_tgid != pid ||
	    rfp->fp_endpoint == NONE)
		continue;
	if (kq_proc_allowed(fp, rfp))
		return(OK);
	return(EACCES);
  }
  return(ESRCH);
}

/*===========================================================================*
 *				kq_find					     *
 *===========================================================================*/
static struct knote *kq_find(struct kqueue *kq, uintptr_t ident,
	uint32_t filter)
{
  int i;

  for (i = 0; i < kq->kq_nknotes; i++)
	if (kq->kq_knotes[i].kn_ident == ident &&
	    kq->kq_knotes[i].kn_filter == filter)
		return &kq->kq_knotes[i];
  return NULL;
}

#define KQ_TIMER_UNITS	(NOTE_SECONDS | NOTE_USECONDS | NOTE_NSECONDS)

/*===========================================================================*
 *				kq_timer2ticks				     *
 *===========================================================================*/
static clock_t kq_timer2ticks(int64_t data, uint32_t fflags)
{
/* An EVFILT_TIMER period or timeout in the unit that 'fflags' says
 * (NOTE_MSECONDS, the default, or NOTE_SECONDS, _USECONDS, _NSECONDS), in
 * clock ticks: at least one, rounded up, and at most TMRDIFF_MAX - 1 (so
 * that kn_period + 1 never exceeds TMRDIFF_MAX in set_timer()).
 */
  int64_t per_sec;
  clock_t t;

  switch (fflags & KQ_TIMER_UNITS) {
  case NOTE_SECONDS:	per_sec = 1;		break;
  case NOTE_USECONDS:	per_sec = 1000000;	break;
  case NOTE_NSECONDS:	per_sec = 1000000000;	break;
  default:		per_sec = 1000;		break;	/* NOTE_MSECONDS */
  }

  if (data <= 0)
	return 1;
  if (data / per_sec >= (TMRDIFF_MAX - 1) / system_hz)
	return TMRDIFF_MAX - 1;
  t = (clock_t) ((data * system_hz + per_sec - 1) / per_sec);
  return t > 0 ? t : 1;
}

/*===========================================================================*
 *				kq_abstime2ticks			     *
 *===========================================================================*/
static clock_t kq_abstime2ticks(int64_t data, uint32_t fflags)
{
/* An EVFILT_TIMER with NOTE_ABSTIME: the time of day it fires at, since the
 * Epoch in the unit that 'fflags' says.  How many clock ticks from now?  One
 * if the time has passed.
 */
  struct timespec now;
  int64_t per_sec, sec, frac;

  switch (fflags & KQ_TIMER_UNITS) {
  case NOTE_SECONDS:	per_sec = 1;		break;
  case NOTE_USECONDS:	per_sec = 1000000;	break;
  case NOTE_NSECONDS:	per_sec = 1000000000;	break;
  default:		per_sec = 1000;		break;
  }

  (void)clock_time(&now);
  sec = data / per_sec - (int64_t) now.tv_sec;
  frac = (data % per_sec) * (1000000000 / per_sec) - now.tv_nsec;
  if (frac < 0) {
	frac += 1000000000;
	sec--;
  }
  if (sec < 0)
	return 1;
  /* Now in nanoseconds, unless that is too long anyway. */
  if (sec >= (TMRDIFF_MAX - 1) / system_hz)
	return TMRDIFF_MAX - 1;
  return kq_timer2ticks(sec * 1000000000 + frac, NOTE_NSECONDS);
}

/*===========================================================================*
 *				kq_change				     *
 *===========================================================================*/
static int kq_change(struct kqueue *kq, struct kevent *kev)
{
/* Apply one change to a kqueue.  Returns OK or an error for EV_ERROR. */
  struct knote *kn;
  struct filp *f = NULL;
  uint32_t action = kev->flags & (EV_ADD | EV_DELETE | EV_ENABLE |
	EV_DISABLE);

  switch (kev->filter) {
  case EVFILT_READ:
  case EVFILT_WRITE:
  case EVFILT_VNODE:
	if (kev->ident >= OPEN_MAX ||
	    (f = get_filp2(fp, (int) kev->ident, VNODE_NONE)) == NULL)
		return(EBADF);
	if (f->filp_kq != NULL)
		return(EINVAL);		/* a kqueue on itself or another */
	if (kev->filter == EVFILT_VNODE && (f->filp_vno == NULL ||
	    (kev->fflags & ~(NOTE_DELETE | NOTE_WRITE | NOTE_EXTEND |
	    NOTE_ATTRIB | NOTE_LINK | NOTE_RENAME | NOTE_REVOKE))))
		return(EINVAL);
	break;
  case EVFILT_TIMER:
	if ((action & EV_ADD) && (kev->data < 0 ||
	    (kev->fflags & ~(KQ_TIMER_UNITS | NOTE_ABSTIME))))
		return(EINVAL);
	break;
  case EVFILT_USER:
	break;
  case EVFILT_SIGNAL:
	if (kev->ident == 0 || kev->ident >= _NSIG)
		return(EINVAL);
	break;
  case EVFILT_PROC:
	if (kev->ident == 0 || kev->ident > INT_MAX)
		return(ESRCH);
	break;
  default:
	return(EINVAL);
  }

  kn = kq_find(kq, kev->ident, kev->filter);

  /* A knote on a process that has exited and not been reported yet: adding
   * one again is for a new process with the pid.  Check the new process
   * before dropping the uncollected knote so a failed EV_ADD (ESRCH/EACCES)
   * does not lose the pending NOTE_EXIT.
   */
  if (kn != NULL && kn->kn_filter == EVFILT_PROC && kn->kn_gone &&
      (action & EV_ADD)) {
	int r;

	if ((r = kq_proc_check((pid_t) kev->ident)) != OK)
		return(r);
	kq_remove(kq, kn - kq->kq_knotes);
	kn = NULL;
  }

  if (kn == NULL) {
	int r;

	if (!(action & EV_ADD))
		return(ENOENT);
	if (kev->filter == EVFILT_PROC &&
	    (r = kq_proc_check((pid_t) kev->ident)) != OK)
		return(r);

	if ((r = kq_grow(kq)) != OK)
		return(r);
	kn = &kq->kq_knotes[kq->kq_nknotes++];
	memset(kn, 0, sizeof(*kn));
	kn->kn_ident = kev->ident;
	kn->kn_filter = kev->filter;
	kn->kn_filp = f;
	/* Does it wait for changes to its file (see kq_vnode_note())? */
	kn->kn_watch = kn->kn_filter == EVFILT_VNODE ||
	    ((kn->kn_filter == EVFILT_READ || kn->kn_filter == EVFILT_WRITE) &&
	    kq_is_regular(f));
	if (kn->kn_watch)
		kq_watchers++;
	/* Or for the data or room in its pipe (see kq_pipe_change())? */
	kn->kn_pipe = (kn->kn_filter == EVFILT_READ ||
	    kn->kn_filter == EVFILT_WRITE) && f->filp_vno != NULL &&
	    S_ISFIFO(f->filp_vno->v_mode);
	if (kn->kn_pipe)
		kq_pipers++;
	if (kn->kn_filter == EVFILT_PROC)
		kq_procs++;
	if (kn->kn_filter == EVFILT_SIGNAL && ++kq->kq_nsignals == 1)
		kq_sig_sync(kq->kq_fdtab);
  } else if (action & EV_DELETE) {
	kq_remove(kq, kn - kq->kq_knotes);
	return(OK);
  }

  if (action & EV_ADD) {
	kn->kn_flags = kev->flags & (EV_ONESHOT | EV_CLEAR | EV_DISPATCH);
	kn->kn_udata = kev->udata;
	kn->kn_ext[0] = kev->ext[2];	/* as NetBSD: the caller's own */
	kn->kn_ext[1] = kev->ext[3];
	kn->kn_disabled = FALSE;
	kn->kn_armed = TRUE;		/* reported if ready now */
	switch (kn->kn_filter) {
	case EVFILT_TIMER:
		/* An absolute time fires once, at that time. */
		kn->kn_fflags = kev->fflags;
		if (kev->fflags & NOTE_ABSTIME)
			kn->kn_period = kq_abstime2ticks(kev->data,
			    kev->fflags);
		else
			kn->kn_period = kq_timer2ticks(kev->data,
			    kev->fflags);
		/* The current tick is partly over: one more, so as not to
		 * fire early.
		 */
		kn->kn_expire = getticks() + kn->kn_period + 1;
		if ((kn->kn_flags & EV_ONESHOT) ||
		    (kev->fflags & NOTE_ABSTIME))
			kn->kn_period = 0;
		break;
	case EVFILT_VNODE:
		kn->kn_fflags = kev->fflags;
		break;
	case EVFILT_USER:
		kn->kn_fflags = kev->fflags & NOTE_FFLAGSMASK;
		break;
	case EVFILT_SIGNAL:
		kn->kn_flags |= EV_CLEAR;	/* as on the BSDs */
		break;
	case EVFILT_PROC:
		kn->kn_flags |= EV_CLEAR;
		kn->kn_fflags = kev->fflags & KQ_PROC_NOTES;
		break;
	default:
		kn->kn_fflags = kev->fflags;
		kn->kn_data = kev->data;
	}
  }

  if (action & EV_DELETE) {
	kq_remove(kq, kn - kq->kq_knotes);
	return(OK);
  }
  if (action & EV_ENABLE)
	kn->kn_disabled = FALSE;
  if (action & EV_DISABLE)
	kn->kn_disabled = TRUE;

  if (kn->kn_filter == EVFILT_USER) {
	/* Update the user flags, and trigger. */
	switch (kev->fflags & NOTE_FFCTRLMASK) {
	case NOTE_FFAND:
		kn->kn_fflags &= kev->fflags & NOTE_FFLAGSMASK;
		break;
	case NOTE_FFOR:
		kn->kn_fflags |= kev->fflags & NOTE_FFLAGSMASK;
		break;
	case NOTE_FFCOPY:
		kn->kn_fflags = kev->fflags & NOTE_FFLAGSMASK;
		break;
	}
	if (kev->fflags & NOTE_TRIGGER) {
		kn->kn_triggered = TRUE;
		kq_wake(kq);
	}
  }

  return(OK);
}

/*===========================================================================*
 *				kq_ready				     *
 *===========================================================================*/
static int kq_ready(struct knote *kn, clock_t now, fd_set *rdready,
	fd_set *wrready, struct kevent *kev)
{
/* Is the given knote ready?  If so, fill in its event. */
  struct vnode *vp;
  int64_t data = 0;
  uint32_t flags = 0, fflags = 0;

  if (kn->kn_disabled)
	return FALSE;

  switch (kn->kn_filter) {
  case EVFILT_READ:
  case EVFILT_WRITE:
	if (!kq_may_report(kn))
		return FALSE;
	vp = kn->kn_filp->filp_vno;
	if (kq_is_regular(kn->kn_filp)) {
		if (kn->kn_filter == EVFILT_WRITE)
			break;			/* always writable */
		if (kn->kn_filp->filp_pos >= vp->v_size)
			return FALSE;
		data = vp->v_size - kn->kn_filp->filp_pos;
		break;
	}
	if (rdready == NULL || !FD_ISSET((int) kn->kn_ident,
	    kn->kn_filter == EVFILT_READ ? rdready : wrready))
		return FALSE;
	if (vp != NULL && S_ISFIFO(vp->v_mode)) {
		/* A pipe: the bytes in it, or the room left; and whether the
		 * other end is gone.
		 */
		if (kn->kn_filter == EVFILT_READ) {
			data = vp->v_size;
			if (find_filp(vp, W_BIT) == NULL)
				flags |= EV_EOF;
		} else {
			data = PIPE_BUF > vp->v_size ? PIPE_BUF - vp->v_size :
			    0;
			if (find_filp(vp, R_BIT) == NULL)
				flags |= EV_EOF;
		}
	} else if (kn->kn_filp->filp_select_eof & (kn->kn_filter ==
	    EVFILT_READ ? SEL_RDEOF : SEL_WREOF)) {
		/* A socket: the peer is done sending, or we cannot send. */
		flags |= EV_EOF;
	}
	break;
  case EVFILT_VNODE:
	if (kn->kn_pending == 0)
		return FALSE;
	fflags = kn->kn_pending;
	break;
  case EVFILT_TIMER:
	if (kq_before(now, kn->kn_expire))
		return FALSE;
	data = 1;
	if (kn->kn_period > 0)
		data += (now - kn->kn_expire) / kn->kn_period;
	break;
  case EVFILT_USER:
	if (!kn->kn_triggered)
		return FALSE;
	fflags = kn->kn_fflags;
	break;
  case EVFILT_SIGNAL:
	if (kn->kn_data == 0)
		return FALSE;
	data = kn->kn_data;
	break;
  case EVFILT_PROC:
	if (kn->kn_pending == 0 && !kn->kn_gone)
		return FALSE;
	fflags = kn->kn_pending;
	data = kn->kn_data;
	if (kn->kn_gone)
		flags |= EV_EOF | EV_ONESHOT;
	break;
  default:
	return FALSE;
  }

  kev->ident = kn->kn_ident;
  kev->filter = kn->kn_filter;
  kev->flags = kn->kn_flags | flags;
  kev->fflags = fflags;
  kev->data = data;
  kev->udata = kn->kn_udata;
  kev->ext[0] = kev->ext[1] = 0;	/* filter specific: none here */
  kev->ext[2] = kn->kn_ext[0];
  kev->ext[3] = kn->kn_ext[1];
  return TRUE;
}

/*===========================================================================*
 *				kq_reported				     *
 *===========================================================================*/
static int kq_reported(struct kqueue *kq, int i, int64_t count)
{
/* The knote has just been reported.  Returns whether it is still there. */
  struct knote *kn = &kq->kq_knotes[i];

  switch (kn->kn_filter) {
  case EVFILT_READ:
  case EVFILT_WRITE:
	kn->kn_armed = FALSE;		/* EV_CLEAR: until a change */
	kn->kn_gen = kq_gen(kn);
	break;
  case EVFILT_TIMER:
	if (kn->kn_period > 0)
		kn->kn_expire += count * kn->kn_period;
	break;
  case EVFILT_VNODE:
	kn->kn_pending = 0;
	break;
  case EVFILT_USER:
	if (kn->kn_flags & EV_CLEAR)
		kn->kn_triggered = FALSE;
	break;
  case EVFILT_SIGNAL:
	kn->kn_data = 0;
	break;
  case EVFILT_PROC:
	kn->kn_pending = 0;
	kn->kn_data = 0;
	if (kn->kn_gone) {		/* that was its last event */
		kq_remove(kq, i);
		return FALSE;
	}
	break;
  }

  if ((kn->kn_flags & EV_ONESHOT) ||
      (kn->kn_filter == EVFILT_TIMER && kn->kn_period == 0)) {
	kq_remove(kq, i);
	return FALSE;
  }
  if (kn->kn_flags & EV_DISPATCH)
	kn->kn_disabled = TRUE;
  return TRUE;
}

/*
 * struct kevent before netbsd-11 (NetBSD's kevent100 compat struct, 40
 * bytes): no ext[].  Binaries built before carry a libc that sends no
 * element size in the request (0), and get this layout.
 */
struct kevent50 {
  uintptr_t ident;
  uint32_t filter;
  uint32_t flags;
  uint32_t fflags;
  int64_t data;
  void *udata;
};

static void kev_from_old(struct kevent *kev, const struct kevent50 *okev)
{
  memset(kev, 0, sizeof(*kev));
  kev->ident = okev->ident;
  kev->filter = okev->filter;
  kev->flags = okev->flags;
  kev->fflags = okev->fflags;
  kev->data = okev->data;
  kev->udata = okev->udata;
}

static void kev_to_old(struct kevent50 *okev, const struct kevent *kev)
{
  memset(okev, 0, sizeof(*okev));
  okev->ident = kev->ident;
  okev->filter = kev->filter;
  okev->flags = kev->flags;
  okev->fflags = kev->fflags;
  okev->data = kev->data;
  okev->udata = kev->udata;
}

/* Copy 'n' events to the caller, in its layout. */
static int kev_copyout(endpoint_t ep, vir_bytes dst, const struct kevent *kev,
	int n, int old)
{
  struct kevent50 obuf[KQ_CHUNK];	/* not static: copies may block */
  int i;

  if (!old)
	return sys_datacopy_wrapper(SELF, (vir_bytes) kev, ep, dst,
	    n * sizeof(kev[0]));
  assert(n <= KQ_CHUNK);
  for (i = 0; i < n; i++)
	kev_to_old(&obuf[i], &kev[i]);
  return sys_datacopy_wrapper(SELF, (vir_bytes) obuf, ep, dst,
      n * sizeof(obuf[0]));
}

/*===========================================================================*
 *				kq_output				     *
 *===========================================================================*/
int kq_output(struct kqueue *kq, endpoint_t ep, fd_set *rdready,
	fd_set *wrready, vir_bytes events, int nevents, int old)
{
/* Collect the ready events of a kqueue into the caller's event list, up to
 * 'nevents' of them, with the descriptors that select found ready (if any).
 * Returns their number, or an error.  This function MUST NOT block its
 * calling thread.
 */
  static struct kevent buf[KQ_CHUNK];
  clock_t now;
  int i, n, done, r;
  size_t esize = old ? sizeof(struct kevent50) : sizeof(struct kevent);

  now = getticks();
  done = n = 0;
  for (i = 0; i < kq->kq_nknotes && done + n < nevents; ) {
	if (!kq_ready(&kq->kq_knotes[i], now, rdready, wrready, &buf[n])) {
		i++;
		continue;
	}
	if (kq_reported(kq, i, buf[n].data))
		i++;
	if (++n == KQ_CHUNK) {
		if ((r = kev_copyout(ep, events + done * esize, buf, n,
		    old)) != OK)
			return(r);
		done += n;
		n = 0;
	}
  }
  if (n > 0 && (r = kev_copyout(ep, events + done * esize, buf, n, old)) !=
      OK)
	return(r);
  return(done + n);
}

/*===========================================================================*
 *				do_kevent				     *
 *===========================================================================*/
int do_kevent(void)
{
/* Perform the kevent(kq, changelist, nchanges, eventlist, nevents, timeout)
 * system call.
 */
  struct kevent buf[KQ_CHUNK];
  struct kevent50 obuf[KQ_CHUNK];
  struct timespec ts;
  struct filp *f;
  size_t esize;
  int old;
  struct kqueue *kq;
  struct knote *kn;
  fd_set rd, wr;
  vir_bytes changes, events, vtimeout;
  int r, i, n, fd, nchanges, nevents, nerrors, nfds, block, pending;
  clock_t now, ticks, due;

  fd = job_m_in.m_lc_vfs_kevent.fd;
  changes = job_m_in.m_lc_vfs_kevent.changelist;
  nchanges = job_m_in.m_lc_vfs_kevent.nchanges;
  events = job_m_in.m_lc_vfs_kevent.eventlist;
  nevents = job_m_in.m_lc_vfs_kevent.nevents;
  vtimeout = job_m_in.m_lc_vfs_kevent.timeout;
  /* The caller's struct kevent: netbsd-11's, or (size 0) the one before. */
  if (job_m_in.m_lc_vfs_kevent.esize == 0) {
	old = TRUE;
	esize = sizeof(struct kevent50);
  } else if (job_m_in.m_lc_vfs_kevent.esize == sizeof(struct kevent)) {
	old = FALSE;
	esize = sizeof(struct kevent);
  } else
	return(EINVAL);

  if ((f = get_filp(fd, VNODE_NONE)) == NULL)
	return(err_code);
  if ((kq = f->filp_kq) == NULL || kq->kq_fdtab != fp->fp_fd)
	return(EBADF);
  if (nchanges < 0 || nevents < 0)
	return(EINVAL);

  /* Copying from and to the caller may block (on a page fault), and another
   * thread may close the kqueue meanwhile: keep it until done with it.
   */
  kq->kq_busy++;

  /* Get the timeout, if any. */
  if (vtimeout != 0) {
	if ((r = sys_datacopy_wrapper(who_e, vtimeout, SELF, (vir_bytes) &ts,
	    sizeof(ts))) != OK)
		return kq_release(kq, r);
	if (ts.tv_sec < 0 || ts.tv_nsec < 0 || ts.tv_nsec >= 1000000000L)
		return kq_release(kq, EINVAL);
  }

  /* Apply the changes.  Errors become EV_ERROR events while there is room
   * for them (and so do all changes with EV_RECEIPT); a call with any of
   * those returns at once.
   */
  nerrors = 0;
  for (i = 0; i < nchanges; i += n) {
	int j;

	n = MIN(nchanges - i, KQ_CHUNK);
	if ((r = sys_datacopy_wrapper(who_e, changes + i * esize, SELF,
	    old ? (vir_bytes) obuf : (vir_bytes) buf, n * esize)) != OK)
		return kq_release(kq, r);
	if (old)
		for (j = 0; j < n; j++)
			kev_from_old(&buf[j], &obuf[j]);
	for (j = 0; j < n; j++) {
		if (kq->kq_dead)
			return kq_release(kq, EBADF);
		r = kq_change(kq, &buf[j]);
		if (r == OK && !(buf[j].flags & EV_RECEIPT))
			continue;
		if (nerrors >= nevents) {
			if (r != OK)
				return kq_release(kq, r);
			continue;
		}
		buf[j].flags = EV_ERROR;
		buf[j].data = -r;	/* a user errno: VFS's are negative */
		if ((r = kev_copyout(who_e, events + nerrors * esize,
		    &buf[j], 1, old)) != OK)
			return kq_release(kq, r);
		nerrors++;
	}
  }
  if (kq->kq_dead)
	return kq_release(kq, EBADF);
  if (nerrors > 0 || nevents == 0)
	return kq_release(kq, nerrors);

  /* Wait for the events.  Descriptors other than regular files go to the
   * select machinery; anything else that is ready right away makes the call
   * not wait; a pending timer limits the wait.
   */
  FD_ZERO(&rd);
  FD_ZERO(&wr);
  nfds = 0;
  pending = FALSE;
  now = getticks();
  due = 0;
  for (i = 0; i < kq->kq_nknotes; i++) {
	struct kevent dummy;

	kn = &kq->kq_knotes[i];
	if (kn->kn_disabled)
		continue;
	if ((kn->kn_filter == EVFILT_READ || kn->kn_filter == EVFILT_WRITE) &&
	    !kq_is_regular(kn->kn_filp)) {
		FD_SET((int) kn->kn_ident, kn->kn_filter == EVFILT_READ ?
		    &rd : &wr);
		if ((int) kn->kn_ident >= nfds)
			nfds = (int) kn->kn_ident + 1;
		continue;
	}
	if (kq_ready(kn, now, NULL, NULL, &dummy))
		pending = TRUE;
	else if (kn->kn_filter == EVFILT_TIMER &&
	    (due == 0 || kn->kn_expire - now < due))
		due = kn->kn_expire - now;	/* not due yet: positive */
  }

  block = !pending;
  ticks = 0;
  if (vtimeout != 0) {
	if (ts.tv_sec == 0 && ts.tv_nsec == 0)
		block = FALSE;
	else if (ts.tv_sec >= (TMRDIFF_MAX - 1) / system_hz)
		ticks = TMRDIFF_MAX;
	else
		/* Not before its time (see do_select()). */
		ticks = timeout_ticks(ts.tv_sec, ts.tv_nsec);
  }
  if (due > 0 && (ticks == 0 || due < ticks))
	ticks = due;

  if (nfds == 0 && !block)
	return kq_release(kq, kq_output(kq, who_e, NULL, NULL, events,
	    nevents, old));

  /* From here on, a kqueue closed meanwhile is kq_abort()'s business. */
  kq_release(kq, OK);
  return select_kevent(kq, &rd, &wr, nfds, block, ticks, events, nevents,
      old);
}
