/* This file contains a collection of miscellaneous procedures.  Some of them
 * perform simple system calls.  Some others do a little part of system calls
 * that are mostly performed by the Memory Manager.
 *
 * The entry points into this file are
 *   do_fcntl:	  perform the FCNTL system call
 *   do_sync:	  perform the SYNC system call
 *   do_fsync:	  perform the FSYNC system call
 *   pm_setsid:	  perform VFS's side of setsid system call
 *   pm_reboot:	  sync disks and prepare for shutdown
 *   pm_fork:	  adjust the tables after PM has performed a FORK system call
 *   do_exec:	  handle files with FD_CLOEXEC on after PM has done an EXEC
 *   do_exit:	  a process has exited; note that in the tables
 *   do_set:	  set uid or gid for some process
 *   do_revive:	  revive a process that was waiting for something (e.g. TTY)
 *   do_svrctl:	  file system control
 *   do_getsysinfo:	request copy of FS data structure
 *   pm_dumpcore: create a core dump
 */

#include "fs.h"
#include <fcntl.h>
#include <assert.h>
#include <unistd.h>
#include <string.h>
#include <minix/callnr.h>
#include <minix/safecopies.h>
#include <minix/endpoint.h>
#include <minix/com.h>
#include <minix/sysinfo.h>
#include <minix/u64.h>
#include <sys/ptrace.h>
#include <sys/svrctl.h>
#include <sys/resource.h>
#include <sys/statvfs.h>
#include "file.h"
#include <minix/vfsif.h>
#include "vnode.h"
#include "vmnt.h"

#define CORE_NAME	"core"
#define CORE_MODE	0777	/* mode to use on core image files */

#if ENABLE_SYSCALL_STATS
unsigned long calls_stats[NR_VFS_CALLS];
#endif

static void free_proc(int flags);

/*===========================================================================*
 *				do_getsysinfo				     *
 *===========================================================================*/
int do_getsysinfo(void)
{
  struct fproc *rfp;
  struct fproc_light *rfpl;
  struct smap *sp;
  vir_bytes src_addr, dst_addr;
  size_t len, buf_size;
  int what;

  what = job_m_in.m_lsys_getsysinfo.what;
  dst_addr = job_m_in.m_lsys_getsysinfo.where;
  buf_size = job_m_in.m_lsys_getsysinfo.size;

  /* Only su may call do_getsysinfo. This call may leak information (and is not
   * stable enough to be part of the API/ABI). In the future, requests from
   * non-system processes should be denied.
   */

  if (!super_user) return(EPERM);

  switch(what) {
    case SI_PROC_TAB:
	src_addr = (vir_bytes) fproc;
	len = sizeof(struct fproc) * NR_PROCS;
	break;
    case SI_DMAP_TAB:
	src_addr = (vir_bytes) dmap;
	len = sizeof(struct dmap) * NR_DEVICES;
	break;
    case SI_FILEDESC_TAB:
	src_addr = (vir_bytes) fdesc;
	len = sizeof(struct filedesc) * NR_PROCS;
	break;
    case SI_PROCLIGHT_TAB:
	/* Fill the light process table for the MIB service upon request. */
	rfpl = &fproc_light[0];
	for (rfp = &fproc[0]; rfp < &fproc[NR_PROCS]; rfp++, rfpl++) {
		rfpl->fpl_tty = rfp->fp_tty;
		rfpl->fpl_blocked_on = rfp->fp_blocked_on;
		if (rfp->fp_blocked_on == FP_BLOCKED_ON_CDEV)
			rfpl->fpl_task = rfp->fp_cdev.endpt;
		else if (rfp->fp_blocked_on == FP_BLOCKED_ON_SDEV &&
		    (sp = get_smap_by_dev(rfp->fp_sdev.dev, NULL)) != NULL)
			rfpl->fpl_task = sp->smap_endpt;
		else
			rfpl->fpl_task = NONE;
	}
	src_addr = (vir_bytes) fproc_light;
	len = sizeof(fproc_light);
	break;
#if ENABLE_SYSCALL_STATS
    case SI_CALL_STATS:
	src_addr = (vir_bytes) calls_stats;
	len = sizeof(calls_stats);
	break;
#endif
    default:
	return(EINVAL);
  }

  if (len != buf_size)
	return(EINVAL);

  return sys_datacopy_wrapper(SELF, src_addr, who_e, dst_addr, len);
}

/*===========================================================================*
 *				alloc_byte				     *
 *===========================================================================*/
static int alloc_byte(struct vnode *vp, off_t pos, off_t old_size)
{
/* Make sure the block holding byte 'pos' of the file is allocated (see
 * do_fallocate).  Below the old end of file, a non-zero byte means the block
 * exists; a zero byte may be a hole, so write it back, which is harmless with
 * the vnode write-locked.  At or past the old end, write a zero.
 */
  off_t new_pos;
  size_t cum_io;
  char c;
  int r;

  if (pos < old_size) {
	r = req_readwrite(vp->v_fs_e, vp->v_inode_nr, pos, READING,
		VFS_PROC_NR, (vir_bytes) &c, 1, &new_pos, &cum_io);
	if (r != OK) return(r);
	if (cum_io == 1 && c != 0) return(OK);
  }
  c = 0;
  r = req_readwrite(vp->v_fs_e, vp->v_inode_nr, pos, WRITING,
	VFS_PROC_NR, (vir_bytes) &c, 1, &new_pos, &cum_io);
  if (r != OK) return(r);
  if (new_pos > vp->v_size) vp->v_size = new_pos;
  return(OK);
}

/*===========================================================================*
 *				do_fallocate				     *
 *===========================================================================*/
int do_fallocate(void)
{
/* Perform posix_fallocate(2): make sure storage is allocated for the bytes
 * [offset, offset + len) of a regular file, extending it if needed, so that
 * later writes there cannot fail for lack of space.  The file servers have no
 * allocation request, so use the ones they do have: a write allocates the
 * block it lands in.  Holding the vnode write lock keeps every other writer
 * out while each block of the range gets one byte (alloc_byte).  This works
 * on every file server, at two requests per block at most.
 */
  struct filp *f;
  struct vnode *vp;
  struct statvfs svfs;
  off_t offset, len, end, pos, blksize, old_size;
  int fd, r;

  fd = job_m_in.m_lc_vfs_fallocate.fd;
  offset = job_m_in.m_lc_vfs_fallocate.offset;
  len = job_m_in.m_lc_vfs_fallocate.len;

  if ((f = get_filp(fd, VNODE_WRITE)) == NULL)
	return(err_code);
  vp = f->filp_vno;

  if (S_ISFIFO(vp->v_mode)) r = ESPIPE;
  else if (!S_ISREG(vp->v_mode)) r = ENODEV;
  else if (!(f->filp_mode & W_BIT)) r = EBADF;
  else if (offset < 0 || len <= 0) r = EINVAL;
  else if (offset > INT64_MAX - len) r = EFBIG;
  else r = req_statvfs(vp->v_fs_e, &svfs);
  if (r != OK) {
	unlock_filp(f);
	return(r);
  }

  /* Step by the fundamental block size, the unit of allocation (st_blksize
   * is only the preferred I/O size and may be larger).
   */
  blksize = svfs.f_frsize;
  if (blksize < 512 || (blksize & (blksize - 1)) != 0)
	blksize = 512;		/* covers any block size of a power of two */

  end = offset + len;
  old_size = vp->v_size;

  /* Visit one byte in every block of the range: its first byte, then the
   * start of each later block.
   */
  for (pos = offset; pos < end && r == OK;
      pos = (pos / blksize + 1) * blksize)
	r = alloc_byte(vp, pos, old_size);

  /* The file must end up at least offset + len long. */
  if (r == OK && vp->v_size < end)
	r = alloc_byte(vp, end - 1, old_size);

  unlock_filp(f);
  return(r);
}

/*===========================================================================*
 *				do_flock				     *
 *===========================================================================*/
int do_flock(void)
{
/* Perform the flock(fd, op) system call. */

  return(flock_op(job_m_in.m_lc_vfs_fcntl.fd, job_m_in.m_lc_vfs_fcntl.cmd));
}

/*===========================================================================*
 *				dup2fd					     *
 *===========================================================================*/
static int dup2fd(struct filp *f, int fd, int fd2, int cloexec)
{
/* dup2(fd, fd2) and dup3(): make fd2 refer to the open file 'f' that fd
 * refers to, closing whatever fd2 referred to before.  'f' comes in locked.
 * Unlike close() followed by F_DUPFD, there is no moment at which fd2 is
 * free: another thread sharing the descriptor table cannot be handed fd2 by
 * open(), socket(), etc. in between, and fd2 never refers to nothing.
 */
  struct filp *old;
  struct filedesc *fdt = fp->fp_fd;

  if (fd2 < 0 || fd2 >= OPEN_MAX) {
	unlock_filp(f);
	return(EBADF);
  }
  if (fd2 == fd) {
	/* POSIX: return fd2 and leave FD_CLOEXEC alone.  dup3() rejects this
	 * case in libc before it gets here.
	 */
	unlock_filp(f);
	return(fd2);
  }

  /* Take the new reference while 'f' is still locked, then drop the lock:
   * locking fd2's filp below could otherwise deadlock when fd2 is already a
   * duplicate of fd (same filp).
   */
  f->filp_count++;
  unlock_filp(f);

  for (;;) {
	if ((old = fdt->fd_filp[fd2]) == NULL) {
		/* Free, unless get_fd() gave it to a call of another thread
		 * that has yet to install it (open() blocked in a path
		 * lookup, say).  That call would then overwrite the slot.
		 * Wait for it to install the descriptor or give up, and look
		 * again.
		 */
		if (wait_fd_reserved(fdt, fd2))
			continue;
		break;
	}
	/* Locking may block; another thread can close or replace fd2 while it
	 * does.  Only proceed once the slot still holds the filp we locked.
	 */
	old = get_filp2(fp, fd2, VNODE_OPCL);
	if (old != NULL && fdt->fd_filp[fd2] == old)
		break;
	if (old != NULL)
		unlock_filp(old);
  }

  /* No blocking from here until the slot is filled. */
  fdt->fd_filp[fd2] = f;
  if (cloexec)
	FD_SET(fd2, &fdt->fd_cloexec_set);
  else
	FD_CLR(fd2, &fdt->fd_cloexec_set);

  if (old != NULL) {
	/* The rest of close_fd() for the descriptor's previous file.  As for
	 * dup2(), errors from closing it are not reported.
	 */
	kq_fd_closed(fdt, fd2);
	lock_release(fp, old->filp_vno);
	(void) close_filp(old, FALSE /*may_suspend*/);
  }

  return(fd2);
}

/*===========================================================================*
 *				do_sigarm				     *
 *===========================================================================*/
int do_sigarm(void)
{
/* Make pselect(2), pollts(2) and paccept(2) atomic.  These install a signal
 * mask (in PM), make the call (in VFS), and restore the mask.  A signal that
 * the new mask unblocks can be caught after the mask is installed but before
 * VFS has the call; its handler then runs, and the call blocks anyway --
 * possibly forever, since what the handler was meant to wake it for has
 * happened.  So the C library first arms the call here:
 *
 *  - unpause() (pipe.c), which PM asks for before every caught signal is
 *    delivered, finds the process not blocked in VFS and only notes it
 *    (FP_SIGARM_INTR);
 *  - do_work() (main.c) then finishes the armed call: if a signal was caught
 *    and the call suspended, it is unpaused at once, failing with EINTR, as
 *    if the signal had come while it was blocked.  That is also the moment
 *    a postponed unpause from PM is handled, so a signal caught during the
 *    call is no different from one caught before it.
 *
 * Any other VFS call made in between -- by the signal handler, say -- leaves
 * the arming alone.  Arming again, or with callnr 0, resets it.
 */
  int callnr = job_m_in.m_lc_vfs_sigarm.callnr;

  fp->fp_flags &= ~(FP_SIGARM | FP_SIGARM_INTR);
  switch (callnr) {
  case 0:
	return(OK);
  case VFS_SELECT:
  case VFS_ACCEPT:
	fp->fp_sigarm_call = callnr;
	fp->fp_flags |= FP_SIGARM;
	return(OK);
  default:
	return(EINVAL);
  }
}

/*===========================================================================*
 *				do_fcntl				     *
 *===========================================================================*/
int do_fcntl(void)
{
/* Perform the fcntl(fd, cmd, ...) system call. */
  struct filp *f;
  int fd, new_fd, fl, r = OK, fcntl_req, fcntl_argx;
  vir_bytes addr;
  tll_access_t locktype;

  fd = job_m_in.m_lc_vfs_fcntl.fd;
  fcntl_req = job_m_in.m_lc_vfs_fcntl.cmd;
  fcntl_argx = job_m_in.m_lc_vfs_fcntl.arg_int;
  addr = job_m_in.m_lc_vfs_fcntl.arg_ptr;

  /* F_MAXFD: the highest open descriptor.  As on NetBSD the descriptor
   * argument plays no part.  With none open, fcntl() returns -1 (EBADF),
   * where NetBSD returns -1 without an error.
   */
  if (fcntl_req == F_MAXFD) {
	for (fd = OPEN_MAX - 1; fd >= 0; fd--)
		if (fp->fp_fd->fd_filp[fd] != NULL &&
		    fp->fp_fd->fd_filp[fd]->filp_mode != FILP_CLOSED)
			return(fd);
	return(EBADF);
  }

  /* Is the file descriptor valid? */
  locktype = (fcntl_req == F_FREESP) ? VNODE_WRITE : VNODE_READ;
  if ((f = get_filp(fd, locktype)) == NULL)
	return(err_code);

  if (fcntl_req == F_DUP2FD || fcntl_req == F_DUP2FD_CLOEXEC)
	return dup2fd(f, fd, fcntl_argx, fcntl_req == F_DUP2FD_CLOEXEC);

  switch (fcntl_req) {
    case F_DUPFD:
    case F_DUPFD_CLOEXEC:
	/* This replaces the old dup() system call. */
	if (fcntl_argx < 0 || fcntl_argx >= OPEN_MAX) r = EINVAL;
	else if ((r = get_fd(fp, fcntl_argx, 0, &new_fd, NULL)) == OK) {
		f->filp_count++;
		fp->fp_fd->fd_filp[new_fd] = f;
		assert(!FD_ISSET(new_fd, &fp->fp_fd->fd_cloexec_set));
		if (fcntl_req == F_DUPFD_CLOEXEC)
			FD_SET(new_fd, &fp->fp_fd->fd_cloexec_set);
		r = new_fd;
	}
	break;

    case F_GETFD:
	/* Get close-on-exec flag (FD_CLOEXEC in POSIX Table 6-2). */
	r = 0;
	if (FD_ISSET(fd, &fp->fp_fd->fd_cloexec_set))
		r = FD_CLOEXEC;
	break;

    case F_SETFD:
	/* Set close-on-exec flag (FD_CLOEXEC in POSIX Table 6-2). */
	if (fcntl_argx & FD_CLOEXEC)
		FD_SET(fd, &fp->fp_fd->fd_cloexec_set);
	else
		FD_CLR(fd, &fp->fp_fd->fd_cloexec_set);
	break;

    case F_GETFL:
	/* Get the file status flags and the access mode. */
	fl = f->filp_flags & (O_NONBLOCK | O_APPEND | O_SYNC | O_DSYNC |
		O_RSYNC | O_ACCMODE);
	r = fl;
	break;

    case F_SETFL:
	/* Set the file status flags; as on NetBSD these include the
	 * synchronous I/O ones.
	 */
	fl = O_NONBLOCK | O_APPEND | O_SYNC | O_DSYNC | O_RSYNC;
	f->filp_flags = (f->filp_flags & ~fl) | (fcntl_argx & fl);
	break;

    case F_GETLK:
    case F_SETLK:
    case F_SETLKW:
	/* Set or clear a file lock. */
	r = lock_op(fd, fcntl_req, addr);
	break;

    case F_FREESP:
     {
	/* Free a section of a file */
	off_t start, end, offset;
	struct flock flock_arg;

	/* Check if it's a regular file. */
	if (!S_ISREG(f->filp_vno->v_mode)) r = EINVAL;
	else if (!(f->filp_mode & W_BIT)) r = EBADF;
	else {
		/* Copy flock data from userspace. */
		r = sys_datacopy_wrapper(who_e, addr, SELF,
		    (vir_bytes)&flock_arg, sizeof(flock_arg));
	}

	if (r != OK) break;

	/* Convert starting offset to signed. */
	offset = (off_t) flock_arg.l_start;

	/* Figure out starting position base. */
	switch(flock_arg.l_whence) {
	  case SEEK_SET: start = 0; break;
	  case SEEK_CUR: start = f->filp_pos; break;
	  case SEEK_END: start = f->filp_vno->v_size; break;
	  default: r = EINVAL;
	}
	if (r != OK) break;

	/* Check for overflow or underflow. */
	if (offset > 0 && start + offset < start) r = EINVAL;
	else if (offset < 0 && start + offset > start) r = EINVAL;
	else {
		start += offset;
		if (start < 0) r = EINVAL;
	}
	if (r != OK) break;

	if (flock_arg.l_len != 0) {
		if (start >= f->filp_vno->v_size) r = EINVAL;
		else if ((end = start + flock_arg.l_len) <= start) r = EINVAL;
		else if (end > f->filp_vno->v_size) end = f->filp_vno->v_size;
	} else {
                end = 0;
	}
	if (r != OK) break;

	r = req_ftrunc(f->filp_vno->v_fs_e, f->filp_vno->v_inode_nr,start,end);

	if (r == OK && flock_arg.l_len == 0)
		f->filp_vno->v_size = start;

	break;
     }
    case F_GETNOSIGPIPE:
	r = !!(f->filp_flags & O_NOSIGPIPE);
	break;
    case F_SETNOSIGPIPE:
	if (fcntl_argx)
		f->filp_flags |= O_NOSIGPIPE;
	else
		f->filp_flags &= ~O_NOSIGPIPE;
	break;
    case F_FLUSH_FS_CACHE:
    {
	struct vnode *vn = f->filp_vno;
	mode_t mode = f->filp_vno->v_mode;
	if (!super_user) {
		r = EPERM;
	} else if (S_ISBLK(mode)) {
		/* Block device; flush corresponding device blocks. */
		r = req_flush(vn->v_bfs_e, vn->v_sdev);
	} else if (S_ISREG(mode) || S_ISDIR(mode)) {
		/* Directory or regular file; flush hosting FS blocks. */
		r = req_flush(vn->v_fs_e, vn->v_dev);
	} else {
		/* Remaining cases.. Meaning unclear. */
		r = ENODEV;
	}
	break;
    }
    default:
	r = EINVAL;
  }

  unlock_filp(f);
  return(r);
}

/*===========================================================================*
 *				do_sync					     *
 *===========================================================================*/
/*===========================================================================*
 *				do_swapctl				     *
 *===========================================================================*/
int do_swapctl(void)
{
/* Configure swap on a block device (phase C, RECLAIM_DESIGN.md).  The
 * caller passes a device major/minor and a slot count; VFS resolves the
 * major to its driver endpoint (it owns the dmap) and hands the resolved
 * device to VM, which does the swap I/O directly.  Fire-and-forget: the
 * outcome is observable via VM (self-test / stats).
 */
  int major, minor, nslots, r;
  struct dmap *dp;
  dev_t dev;
  message m;

  if (!super_user) return(EPERM);

  major = job_m_in.m1_i1;
  minor = job_m_in.m1_i2;
  nslots = job_m_in.m1_i3;

  if ((dp = get_dmap_by_major((devmajor_t) major)) == NULL)
	return(ENXIO);
  if (dp->dmap_driver == NONE)
	return(ENXIO);

  /* Open the device and keep it open: VM will do raw block I/O to it, but
   * must never make a synchronous driver call itself (it is the pager).
   * VFS is built for driver I/O, so it does the open here. */
  dev = makedev(major, minor);
  if ((r = bdev_open(dev, R_BIT | W_BIT)) != OK)
	return(r);

  memset(&m, 0, sizeof(m));
  m.m_type = VM_SWAPON;
  m.VMSW_ENDPT = dp->dmap_driver;
  m.VMSW_MINOR = minor;
  m.VMSW_NSLOTS = nslots;

  if (asynsend3(VM_PROC_NR, &m, 0) != OK) {
	bdev_close(dev);
	return(EIO);
  }

  return(OK);
}

int do_sync(void)
{
  struct vmnt *vmp;
  int r = OK;

  for (vmp = &vmnt[0]; vmp < &vmnt[NR_MNTS]; ++vmp) {
	if ((r = lock_vmnt(vmp, VMNT_READ)) != OK)
		break;
	if (vmp->m_dev != NO_DEV && vmp->m_fs_e != NONE &&
		 vmp->m_root_node != NULL) {
		req_sync(vmp->m_fs_e);
	}
	unlock_vmnt(vmp);
  }

  return(r);
}

/*===========================================================================*
 *				do_fsync				     *
 *===========================================================================*/
int do_fsync(void)
{
/* Perform the fsync() system call. */
  struct filp *rfilp;
  struct vmnt *vmp;
  dev_t dev;
  int fd, r = OK;

  fd = job_m_in.m_lc_vfs_fsync.fd;

  if ((rfilp = get_filp(fd, VNODE_READ)) == NULL)
	return(err_code);

  dev = rfilp->filp_vno->v_dev;
  unlock_filp(rfilp);

  return(sync_dev(dev));
}

/*===========================================================================*
 *				sync_dev				     *
 *===========================================================================*/
int sync_dev(dev_t dev)
{
/* Have the file system mounted from 'dev' write out everything it has not
 * written yet.  The caller must hold no vnode or filp locks: vmnt locks come
 * first in the locking order.
 */
  struct vmnt *vmp;
  int r = OK;

  for (vmp = &vmnt[0]; vmp < &vmnt[NR_MNTS]; ++vmp) {
	if (vmp->m_dev != dev) continue;
	if ((r = lock_vmnt(vmp, VMNT_READ)) != OK)
		break;
	if (vmp->m_dev != NO_DEV && vmp->m_dev == dev &&
		vmp->m_fs_e != NONE && vmp->m_root_node != NULL) {

		r = req_sync(vmp->m_fs_e);
	}
	unlock_vmnt(vmp);
  }

  return(r);
}

int dupvm(struct fproc *rfp, int pfd, int *vmfd, struct filp **newfilp)
{
	int result, handle;
	struct filp *f = NULL;

	*newfilp = NULL;

	if ((f = get_filp2(rfp, pfd, VNODE_READ)) == NULL) {
		printf("VFS dupvm: get_filp2 failed\n");
		return EBADF;
	}

	/* Any mapping reads the file: EACCES, as POSIX has it, if it is not
	 * open for reading. */
	if (!(f->filp_mode & R_BIT)) {
		unlock_filp(f);
		return EACCES;
	}

	/* Only regular files and block devices can be mapped: ENODEV, as
	 * POSIX has it, for the rest.  Check the type first: a pipe's vnode
	 * belongs to no mounted file system (v_vmnt is NULL), and looking at
	 * that file system's flags first took VFS down on mmap() of a pipe.
	 */
	assert(f->filp_vno);
	if ((!S_ISREG(f->filp_vno->v_mode) && !S_ISBLK(f->filp_vno->v_mode)) ||
	    f->filp_vno->v_vmnt == NULL) {
		unlock_filp(f);
		return ENODEV;
	}

	if(!(f->filp_vno->v_vmnt->m_fs_flags & RES_HASPEEK)) {
		unlock_filp(f);
#if 0	/* Noisy diagnostic for mmap() by ld.so */
		printf("VFS dupvm: no peek available\n");
#endif
		return ENODEV;
	}

	/* Give VM a handle on the file (filedes.c), sharing this filp. */
	if((result = vmfd_alloc(f, &handle)) != OK) {
		unlock_filp(f);
		printf("VFS dupvm: all %d VM handles in use\n", NR_VMFDS);
		return result;
	}

	*vmfd = handle;

	f->filp_count++;
	assert(f->filp_count > 0);

	*newfilp = f;

	return OK;
}

/*===========================================================================*
 *				do_vm_call				     *
 *===========================================================================*/
int do_vm_call(void)
{
/* A call that VM does to VFS.
 * We must reply with the fixed type VM_VFS_REPLY (and put our result info
 * in the rest of the message) so VM can tell the difference between a
 * request from VFS and a reply to this call.
 */
	int req = job_m_in.VFS_VMCALL_REQ;
	int req_fd = job_m_in.VFS_VMCALL_FD;
	u32_t req_id = job_m_in.VFS_VMCALL_REQID;
	endpoint_t ep = job_m_in.VFS_VMCALL_ENDPOINT;
	u64_t offset = job_m_in.VFS_VMCALL_OFFSET;
	u32_t length = job_m_in.VFS_VMCALL_LENGTH;
	int result = OK;
	int slot;
	struct fproc *rfp;
#if !defined(NDEBUG)
	struct fproc *vmf;
#endif /* !defined(NDEBUG) */
	struct filp *f = NULL;
	int r;

	if(job_m_in.m_source != VM_PROC_NR)
		return ENOSYS;

	if(isokendpt(ep, &slot) != OK) rfp = NULL;
	else rfp = &fproc[slot];

#if !defined(NDEBUG)
	vmf = fproc_addr(VM_PROC_NR);
#endif /* !defined(NDEBUG) */
	assert(fp == vmf);
	assert(rfp != vmf);

	switch(req) {
		case VMVFSREQ_FDLOOKUP:
		{
			int procfd;

			/* Lookup fd in referenced process. */

			if(!rfp) {
				printf("VFS: why isn't ep %d here?!\n", ep);
				result = ESRCH;
				goto reqdone;
			}

			/* Character devices use a physical-mapping path that
			 * dupvm() (regular files / block devices) does not
			 * handle: ask the driver to resolve the offset to a
			 * physical base and let VM map that range directly. */
			{
				struct filp *cf;

				cf = get_filp2(rfp, req_fd, VNODE_READ);
				if(cf != NULL && cf->filp_vno != NULL &&
				    S_ISCHR(cf->filp_vno->v_mode)) {
					dev_t sdev = cf->filp_vno->v_sdev;
					int wr = !!(cf->filp_mode & W_BIT);
					phys_bytes cphys;
					int ccache;
					endpoint_t cdrv;

					/* Every mapping can be read, so the
					 * descriptor must allow reading, as
					 * dupvm() requires for files. */
					if (!(cf->filp_mode & R_BIT)) {
						unlock_filp(cf);
						result = EACCES;
						goto reqdone;
					}

					/* Release the lock before the blocking
					 * driver round-trip. */
					unlock_filp(cf);
					assert(sdev != NO_DEV);

					result = cdev_mmap(sdev, ep, offset,
						length, 0, &cphys, &ccache, &cdrv);
					if(result != OK)
						goto reqdone;

					job_m_out.VMV_FLAGS = VMVF_CHARDEV |
						(wr ? VMVF_WRITABLE : 0);
					job_m_out.VMV_PHYS = cphys;
					job_m_out.VMV_CACHE = ccache;
					job_m_out.VMV_DRVEP = cdrv;
					job_m_out.VMV_FD = -1; /* no VM descr. */
					job_m_out.VMV_SIZE_PAGES = LONG_MAX;
					result = OK;
					break;
				}
				if(cf != NULL)
					unlock_filp(cf);
			}

			if((result = dupvm(rfp, req_fd, &procfd, &f)) != OK) {
#if 0   /* Noisy diagnostic for mmap() by ld.so */
				printf("vfs: dupvm failed\n");
#endif
				goto reqdone;
			}

			if(S_ISBLK(f->filp_vno->v_mode)) {
				assert(f->filp_vno->v_sdev != NO_DEV);
				job_m_out.VMV_DEV = f->filp_vno->v_sdev;
				job_m_out.VMV_INO = VMC_NO_INODE;
				job_m_out.VMV_SIZE_PAGES = LONG_MAX;
			} else {
				job_m_out.VMV_DEV = f->filp_vno->v_dev;
				job_m_out.VMV_INO = f->filp_vno->v_inode_nr;
				job_m_out.VMV_SIZE_PAGES =
					roundup(f->filp_vno->v_size,
						PAGE_SIZE)/PAGE_SIZE;
			}

			job_m_out.VMV_FD = procfd;
			job_m_out.VMV_FLAGS = 0;
			if (f->filp_mode & W_BIT)
				job_m_out.VMV_FLAGS |= VMVF_WRITABLE;
			if (S_ISREG(f->filp_vno->v_mode) &&
			    (f->filp_vno->v_vmnt->m_fs_flags & RES_HASMAPWRITE))
				job_m_out.VMV_FLAGS |= VMVF_MAPWRITE;

			result = OK;

			break;
		}
		case VMVFSREQ_FDCLOSE:
		{
			result = vmfd_close(req_fd);
			if(result != OK) {
				printf("VFS: VM handle close for %d (%d)\n",
					req_fd, result);
			}
			break;
		}
		case VMVFSREQ_FDIO:
		{
			/* VM's descriptor shares its file with the process
			 * that mapped it: page in at the given position, not
			 * at (and not moving) the file position.  And do not
			 * lock the file: the process may hold it already, in
			 * a read(2) or write(2) of the file to or from a
			 * mapping of it, waiting for this very page.  The
			 * descriptor keeps the file and its vnode in place.
			 */
			struct filp *vf;
			off_t pos = (off_t) offset;

			if ((vf = vmfd_get(req_fd)) == NULL)
				result = err_code;
			else if (!(vf->filp_mode & R_BIT))
				result = EBADF;
			else
				result = read_write(fp, PEEKING, req_fd, vf,
				    0, length, VM_PROC_NR, &pos);

			break;
		}
		case VMVFSREQ_FDMAPWRITE:
		{
			/* A process is about to write to a page of a shared
			 * mapping of the file.  Not locked, as for FDIO.
			 */
			struct filp *vf;
			struct vnode *vp;

			if ((vf = vmfd_get(req_fd)) == NULL) {
				result = err_code;
				break;
			}
			vp = vf->filp_vno;
			if (!(vf->filp_mode & W_BIT))
				result = EACCES;
			else if (!S_ISREG(vp->v_mode) ||
			    !(vp->v_vmnt->m_fs_flags & RES_HASMAPWRITE))
				result = ENODEV;
			else
				result = req_mapwrite(vp->v_fs_e,
				    vp->v_inode_nr, (off_t) offset, length);
			break;
		}
		case VMVFSREQ_FDSYNC:
		{
			/* msync(MS_SYNC): as fsync(2) on the file. */
			struct filp *vf;

			if ((vf = vmfd_get(req_fd)) == NULL)
				result = err_code;
			else
				result = sync_dev(vf->filp_vno->v_dev);
			break;
		}
		default:
			panic("VFS: bad request code from VM\n");
			break;
	}

reqdone:
	if(f)
		unlock_filp(f);

	/* fp is VM still. */
	assert(fp == vmf);
	job_m_out.VMV_ENDPOINT = ep;
	job_m_out.VMV_RESULT = result;
	job_m_out.VMV_REQID = req_id;

	/* Reply asynchronously as VM may not be able to receive
	 * an ipc_sendnb() message.
	 */
	job_m_out.m_type = VM_VFS_REPLY;
	r = asynsend3(VM_PROC_NR, &job_m_out, 0);
	if(r != OK) printf("VFS: couldn't asynsend3() to VM\n");

	/* VFS does not reply any further */
	return SUSPEND;
}

/*===========================================================================*
 *				pm_reboot				     *
 *===========================================================================*/
void
pm_reboot(void)
{
/* Perform the VFS side of the reboot call. This call is performed from the PM
 * process context.
 */
  message m_out;
  int i, r;
  struct fproc *rfp, *pmfp;

  pmfp = fp;

  do_sync();

  /* Do exit processing for all leftover processes and servers, but don't
   * actually exit them (if they were really gone, PM will tell us about it).
   * Skip processes that handle parts of the file system; we first need to give
   * them the chance to unmount (which should be possible as all normal
   * processes have no open files anymore).
   */
  /* This is the only place where we allow special modification of "fp". The
   * reboot procedure should really be implemented as a PM message broadcasted
   * to all processes, so that each process will be shut down cleanly by a
   * thread operating on its behalf. Doing everything here is simpler, but it
   * requires an exception to the strict model of having "fp" be the process
   * that owns the current worker thread.
   */
  for (i = 0; i < NR_PROCS; i++) {
	rfp = &fproc[i];

	/* Don't just free the proc right away, but let it finish what it was
	 * doing first */
	if (rfp != fp) lock_proc(rfp);
	if (rfp->fp_endpoint != NONE && find_vmnt(rfp->fp_endpoint) == NULL) {
		worker_set_proc(rfp);	/* temporarily fake process context */
		free_proc(0);
		worker_set_proc(pmfp);	/* restore original process context */
	}
	if (rfp != fp) unlock_proc(rfp);
  }

  /* VM's mapped-file handles are not in its descriptor table, so freeing VM
   * above left them open; they would keep the file systems busy. */
  vmfd_close_all();

  do_sync();
  unmount_all(0 /* Don't force */);

  /* Try to exit all processes again including File Servers */
  for (i = 0; i < NR_PROCS; i++) {
	rfp = &fproc[i];

	/* Don't just free the proc right away, but let it finish what it was
	 * doing first */
	if (rfp != fp) lock_proc(rfp);
	if (rfp->fp_endpoint != NONE) {
		worker_set_proc(rfp);	/* temporarily fake process context */
		free_proc(0);
		worker_set_proc(pmfp);	/* restore original process context */
	}
	if (rfp != fp) unlock_proc(rfp);
  }

  do_sync();
  unmount_all(1 /* Force */);

  /* Reply to PM for synchronization */
  memset(&m_out, 0, sizeof(m_out));

  m_out.m_type = VFS_PM_REBOOT_REPLY;

  if ((r = ipc_send(PM_PROC_NR, &m_out)) != OK)
	panic("pm_reboot: ipc_send failed: %d", r);
}

/*===========================================================================*
 *				pm_fork					     *
 *===========================================================================*/
void pm_fork(endpoint_t pproc, endpoint_t cproc, pid_t cpid)
{
/* Perform those aspects of the fork() system call that relate to files.
 * In particular, let the child inherit its parent's file descriptors.
 * The parent and child parameters tell who forked off whom. The file
 * system uses the same slot numbers as the kernel.  Only PM makes this call.
 */
  struct fproc *cp;
  struct fproc *pp;
  int i, parentno, childno;
  mutex_t c_fp_lock;

  /* Check up-to-dateness of fproc. */
  okendpt(pproc, &parentno);

  /* PM gives child endpoint, which implies process slot information.
   * Don't call isokendpt, because that will verify if the endpoint
   * number is correct in fproc, which it won't be.
   */
  childno = _ENDPOINT_P(cproc);
  if (childno < 0 || childno >= NR_PROCS)
	panic("VFS: bogus child for forking: %d", cproc);
  if (fproc[childno].fp_pid != PID_FREE)
	panic("VFS: forking on top of in-use child: %d", childno);

  /* Copy the parent's fproc struct to the child. */
  /* However, the mutex variables belong to a slot and must stay the same. */
  c_fp_lock = fproc[childno].fp_lock;
  fproc[childno] = fproc[parentno];
  fproc[childno].fp_lock = c_fp_lock;

  cp = &fproc[childno];
  pp = &fproc[parentno];

  /* fork() gives the child an independent copy of the open-file table (the
   * struct copy above aliased fp_fd to the parent's).  Give the child its own
   * same-slot filedesc and copy the parent's table into it. */
  cp->fp_fd = &fdesc[childno];
  *cp->fp_fd = *pp->fp_fd;
  cp->fp_fd->fd_refcnt = 1;
  FD_ZERO(&cp->fp_fd->fd_reserved);	/* the parent's calls in progress */
  cp->fp_fd->fd_kqsig = FALSE;		/* its kqueues are not inherited */

  /* Increase the counters in the 'filp' table; kqueues are not inherited. */
  for (i = 0; i < OPEN_MAX; i++) {
	if (cp->fp_fd->fd_filp[i] != NULL) {
		if (cp->fp_fd->fd_filp[i]->filp_kq != NULL) {
			cp->fp_fd->fd_filp[i] = NULL;
			FD_CLR(i, &cp->fp_fd->fd_cloexec_set);
		} else {
			cp->fp_fd->fd_filp[i]->filp_count++;
		}
	}
  }

  /* Fill in new process and endpoint id. */
  cp->fp_pid = cpid;
  cp->fp_tgid = cpid;
  cp->fp_endpoint = cproc;

#if !defined(NDEBUG)
  /* A forking process cannot possibly be suspended on anything. */
  assert(pp->fp_blocked_on == FP_BLOCKED_ON_NONE);
#endif /* !defined(NDEBUG) */

  /* A child is not a process leader, not being revived, etc. */
  cp->fp_flags = FP_NOFLAGS;

  /* For kqueue's EVFILT_PROC: the parent process has forked. */
  kq_proc_fork(pp->fp_tgid, cp);

  /* Record the fact that both root and working dir have another user. */
  if (cp->fp_fd->fd_rd) dup_vnode(cp->fp_fd->fd_rd);
  if (cp->fp_fd->fd_wd) dup_vnode(cp->fp_fd->fd_wd);
}

/*===========================================================================*
 *				pm_lwp					     *
 *===========================================================================*/
void pm_lwp(endpoint_t leader_e, endpoint_t thread_e, pid_t pid)
{
/* A new thread (LWP) of an existing process has been created.  Unlike fork(),
 * the thread SHARES the leader's open-file table: its fproc points fp_fd at the
 * leader's filedesc and bumps the refcount, so all threads of the process see
 * one fd namespace, cwd, root and umask (POSIX).  Only PM makes this call.
 */
  struct fproc *lp, *tp;
  int leaderno, threadno;
  mutex_t t_fp_lock;

  okendpt(leader_e, &leaderno);

  /* As in pm_fork(), don't isokendpt() the new thread: its endpoint is not yet
   * recorded in fproc. */
  threadno = _ENDPOINT_P(thread_e);
  if (threadno < 0 || threadno >= NR_PROCS)
	panic("VFS: bogus thread for lwp: %d", thread_e);
  if (fproc[threadno].fp_pid != PID_FREE)
	panic("VFS: lwp on top of in-use slot: %d", threadno);

  lp = &fproc[leaderno];
  tp = &fproc[threadno];

  /* Copy the leader's process state to the thread (creds, name, tty, ...),
   * keeping the slot's own mutex. */
  t_fp_lock = tp->fp_lock;
  *tp = *lp;
  tp->fp_lock = t_fp_lock;

  /* SHARE the leader's open-file table rather than duplicating it: no per-fd
   * filp_count++ and no dup_vnode() of cwd/root — the single table keeps those
   * references, counted once.  We only add a sharer of the table itself. */
  tp->fp_fd = lp->fp_fd;
  tp->fp_fd->fd_refcnt++;

  tp->fp_pid = pid;		/* the thread's own; fp_tgid stays the process's */
  tp->fp_endpoint = thread_e;
  tp->fp_flags = FP_NOFLAGS;

  /* The copy also took the leader's call in progress, if it is in one: when
   * another thread makes this one, the leader may be inside any call, active
   * in a worker or suspended (on a pipe, say).  The new thread makes no call
   * yet.  Left in place, its first call looked like a second one ("process
   * has two calls"), and waking the leader's pipe woke it too.
   */
  tp->fp_blocked_on = FP_BLOCKED_ON_NONE;
  memset(&tp->fp_u, 0, sizeof(tp->fp_u));
  tp->fp_worker = NULL;
  tp->fp_func = NULL;
  tp->fp_sigarm_call = 0;
#if LOCK_DEBUG
  tp->fp_vp_rdlocks = 0;
  tp->fp_vmnt_rdlocks = 0;
#endif
}

/*===========================================================================*
 *				free_proc				     *
 *===========================================================================*/
static void free_proc(int flags)
{
  int i;
  register struct fproc *rfp;
  register struct filp *rfilp;
  register struct vnode *vp;
  dev_t dev;

  if (fp->fp_endpoint == NONE)
	panic("free_proc: already free");

  if (fp_is_blocked(fp))
	unpause(FALSE);

  /* Detach from the (possibly shared) open-file table.  On a real exit we
   * decrement the refcount and tear the table down only when the last sharer
   * leaves: a thread (LWP) leaving a table its siblings still use must NOT
   * close their fds or release their cwd/root.  The reboot path (no FP_EXITING)
   * closes unconditionally — it is idempotent and may run more than once per
   * process, so it must not touch the refcount. */
  if (!(flags & FP_EXITING) || --fp->fp_fd->fd_refcnt == 0) {
	/* Loop on file descriptors, closing any that are open. */
	for (i = 0; i < OPEN_MAX; i++) {
		(void) close_fd(fp, i, FALSE /*may_suspend*/);
	}
	if (flags & FP_EXITING)
		kq_fdtab_gone(fp->fp_fd);	/* kqueues inherited elsewhere */

	/* Release root and working directories. */
	if (fp->fp_fd->fd_rd) { put_vnode(fp->fp_fd->fd_rd); fp->fp_fd->fd_rd = NULL; }
	if (fp->fp_fd->fd_wd) { put_vnode(fp->fp_fd->fd_wd); fp->fp_fd->fd_wd = NULL; }
  }

  /* The rest of these actions is only done when processes actually exit. */
  if (!(flags & FP_EXITING)) return;

  fp->fp_flags |= FP_EXITING;

  /* Check if any process is SUSPENDed on this driver.
   * If a driver exits, unmap its entries in the dmap table.
   * (unmapping has to be done after the first step, because the
   * dmap/smap tables are used in the first step.)
   */
  unsuspend_by_endpt(fp->fp_endpoint);
  dmap_unmap_by_endpt(fp->fp_endpoint);
  smap_unmap_by_endpt(fp->fp_endpoint);

  worker_stop_by_endpt(fp->fp_endpoint); /* Unblock waiting threads */
  vmnt_unmap_by_endpt(fp->fp_endpoint); /* Invalidate open files if this
					     * was an active FS */

  /* If a session leader exits and it has a controlling tty, then revoke
   * access to its controlling tty from all other processes using it.
   */
  if ((fp->fp_flags & FP_SESLDR) && fp->fp_tty != 0) {
      dev = fp->fp_tty;
      for (rfp = &fproc[0]; rfp < &fproc[NR_PROCS]; rfp++) {
	  if(rfp->fp_pid == PID_FREE) continue;
          if (rfp->fp_tty == dev) rfp->fp_tty = 0;

          for (i = 0; i < OPEN_MAX; i++) {
		if ((rfilp = rfp->fp_fd->fd_filp[i]) == NULL) continue;
		if (rfilp->filp_mode == FILP_CLOSED) continue;
		vp = rfilp->filp_vno;
		if (!S_ISCHR(vp->v_mode)) continue;
		if (vp->v_sdev != dev) continue;
		lock_filp(rfilp, VNODE_READ);
		(void) cdev_close(dev); /* Ignore any errors. */
		select_callback(rfilp, SEL_RD | SEL_WR | SEL_ERR);
		rfilp->filp_mode = FILP_CLOSED;
		unlock_filp(rfilp);
          }
      }
  }

  /* Exit done. Mark slot as free. */
  fp->fp_endpoint = NONE;
  fp->fp_pid = PID_FREE;
  fp->fp_flags = FP_NOFLAGS;
}

/*===========================================================================*
 *				pm_exit					     *
 *===========================================================================*/
void pm_exit(void)
{
/* Perform the file system portion of the exit(status) system call.
 * This function is called from the context of the exiting process.
 */

  free_proc(FP_EXITING);
}

/*===========================================================================*
 *				pm_setgid				     *
 *===========================================================================*/
void
pm_setgid(endpoint_t proc_e, int egid, int rgid)
{
/* Group ids belong to the process: set them in all of its threads. */
  struct fproc *tfp, *rfp;
  int slot;

  okendpt(proc_e, &slot);
  tfp = &fproc[slot];

  for (rfp = &fproc[0]; rfp < &fproc[NR_PROCS]; rfp++) {
	if (rfp != tfp && (rfp->fp_pid == PID_FREE ||
	    rfp->fp_tgid != tfp->fp_tgid))
		continue;
	rfp->fp_effgid = egid;
	rfp->fp_realgid = rgid;
  }
}


/*===========================================================================*
 *				pm_setgroups				     *
 *===========================================================================*/
void
pm_setgroups(endpoint_t proc_e, int ngroups, gid_t *groups)
{
  struct fproc *rfp, *tfp;
  int slot;

  okendpt(proc_e, &slot);
  rfp = &fproc[slot];
  if (ngroups * sizeof(gid_t) > sizeof(rfp->fp_sgroups))
	panic("VFS: pm_setgroups: too much data to copy");
  if (sys_datacopy_wrapper(who_e, (vir_bytes) groups, SELF, (vir_bytes) rfp->fp_sgroups,
		   ngroups * sizeof(gid_t)) == OK) {
	rfp->fp_ngroups = ngroups;
  } else
	panic("VFS: pm_setgroups: datacopy failed");

  /* The groups belong to the process: copy them to its other threads. */
  for (tfp = &fproc[0]; tfp < &fproc[NR_PROCS]; tfp++) {
	if (tfp == rfp || tfp->fp_pid == PID_FREE ||
	    tfp->fp_tgid != rfp->fp_tgid)
		continue;
	memcpy(tfp->fp_sgroups, rfp->fp_sgroups, sizeof(tfp->fp_sgroups));
	tfp->fp_ngroups = ngroups;
  }
}


/*===========================================================================*
 *				pm_setuid				     *
 *===========================================================================*/
void
pm_setuid(endpoint_t proc_e, int euid, int ruid)
{
/* User ids belong to the process: set them in all of its threads. */
  struct fproc *tfp, *rfp;
  int slot;

  okendpt(proc_e, &slot);
  tfp = &fproc[slot];

  for (rfp = &fproc[0]; rfp < &fproc[NR_PROCS]; rfp++) {
	if (rfp != tfp && (rfp->fp_pid == PID_FREE ||
	    rfp->fp_tgid != tfp->fp_tgid))
		continue;
	rfp->fp_effuid = euid;
	rfp->fp_realuid = ruid;
  }
}

/*===========================================================================*
 *				pm_setsid				     *
 *===========================================================================*/
void pm_setsid(endpoint_t proc_e)
{
/* Perform the VFS side of the SETSID call, i.e. get rid of the controlling
 * terminal of a process, and make the process a session leader.
 */
  struct fproc *rfp;
  int slot;

  /* Make the process a session leader with no controlling tty. */
  okendpt(proc_e, &slot);
  rfp = &fproc[slot];
  rfp->fp_flags |= FP_SESLDR;
  rfp->fp_tty = 0;
}

/*===========================================================================*
 *				do_svrctl				     *
 *===========================================================================*/
int do_svrctl(void)
{
  unsigned long svrctl;
  vir_bytes ptr;

  svrctl = job_m_in.m_lc_svrctl.request;
  ptr = job_m_in.m_lc_svrctl.arg;

  if (IOCGROUP(svrctl) != 'F') return(EINVAL);

  switch (svrctl) {
    case VFSSETPARAM:
    case VFSGETPARAM:
	{
		struct sysgetenv sysgetenv;
		char search_key[64];
		char val[64];
		int r, s;

		/* Copy sysgetenv structure to VFS */
		if (sys_datacopy_wrapper(who_e, ptr, SELF, (vir_bytes) &sysgetenv,
				 sizeof(sysgetenv)) != OK)
			return(EFAULT);

		/*
		 * Basic sanity checking.  The key is copied into search_key
		 * and terminated at keylen, for both requests.
		 */
		if (sysgetenv.keylen == 0 ||
		    sysgetenv.keylen > (sizeof(search_key) - 1))
			return(EINVAL);
		if (svrctl == VFSSETPARAM) {
			/* Changing VFS's settings is for the superuser. */
			if (!super_user)
				return(EPERM);
			if (sysgetenv.vallen <= 0 ||
			    sysgetenv.vallen >= sizeof(val)) {
				return(EINVAL);
			}
		}

		/* Copy parameter "key" */
		if ((s = sys_datacopy_wrapper(who_e, (vir_bytes) sysgetenv.key,
				      SELF, (vir_bytes) search_key,
				      sysgetenv.keylen)) != OK)
			return(s);
		search_key[sysgetenv.keylen] = '\0'; /* Limit string */

		/* Is it a parameter we know? */
		if (svrctl == VFSSETPARAM) {
			if (!strcmp(search_key, "verbose")) {
				int verbose_val;
				if ((s = sys_datacopy_wrapper(who_e,
				    (vir_bytes) sysgetenv.val, SELF,
				    (vir_bytes) &val, sysgetenv.vallen)) != OK)
					return(s);
				val[sysgetenv.vallen] = '\0'; /* Limit string */
				verbose_val = atoi(val);
				if (verbose_val < 0 || verbose_val > 4) {
					return(EINVAL);
				}
				verbose = verbose_val;
				r = OK;
			} else {
				r = ESRCH;
			}
		} else { /* VFSGETPARAM */
			char small_buf[60];

			/* The dumps flood the console: superuser only. */
			if ((!strcmp(search_key, "print_traces") ||
			    !strcmp(search_key, "print_select")) && !super_user)
				return(EPERM);

			r = ESRCH;
			if (!strcmp(search_key, "print_traces")) {
				mthread_stacktraces();
				sysgetenv.val = 0;
				sysgetenv.vallen = 0;
				r = OK;
			} else if (!strcmp(search_key, "print_select")) {
				select_dump();
				sysgetenv.val = 0;
				sysgetenv.vallen = 0;
				r = OK;
			} else if (!strcmp(search_key, "active_threads")) {
				int active = NR_WTHREADS - worker_available();
				size_t len;

				snprintf(small_buf, sizeof(small_buf), "%d",
				    active);
				len = strlen(small_buf);
				if (sysgetenv.val != 0 &&
				    len > sysgetenv.vallen)
					return(E2BIG);
				sysgetenv.vallen = len;
				r = OK;
			}

			if (r == OK) {
				if (sysgetenv.val != 0 &&
				    sysgetenv.vallen > 0) {
					if ((s = sys_datacopy_wrapper(SELF,
					    (vir_bytes) small_buf, who_e,
					    (vir_bytes) sysgetenv.val,
					    sysgetenv.vallen)) != OK)
						return(s);
				}
				if ((s = sys_datacopy_wrapper(SELF,
				    (vir_bytes) &sysgetenv, who_e, ptr,
				    sizeof(sysgetenv))) != OK)
					return(s);
			}
		}

		return(r);
	}
    default:
	return(EINVAL);
  }
}

/*===========================================================================*
 *				pm_dumpcore				     *
 *===========================================================================*/
int pm_dumpcore(int csig, vir_bytes exe_name, vir_bytes regs_ptr)
{
  int r, core_fd;
  struct filp *f;
  char core_path[PATH_MAX];
  char proc_name[PROC_NAME_LEN];

  /* In effect, the coredump is generated through the use of calls as if made
   * by the process itself.  As such, the process must not be doing anything
   * else.  Therefore, if the process was blocked on anything, unblock it
   * first.  This step is the reason we cannot use this function to generate a
   * core dump of a process while it is still running (i.e., without
   * terminating it), as it changes the state of the process.
   */
  if (fp_is_blocked(fp))
          unpause(FALSE);

  /* open core file */
  snprintf(core_path, PATH_MAX, "%s.%d", CORE_NAME, fp->fp_pid);
  /* Atomically create a fresh regular file: refuse pre-existing symlinks,
   * hard links, devices, or FIFOs without truncating or blocking. */
  r = core_fd = common_open(core_path,
	O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_NONBLOCK, CORE_MODE,
	FALSE /*for_exec*/, NULL);
  if (r < 0) goto core_exit;

  /* get process name */
  r = sys_datacopy_wrapper(PM_PROC_NR, exe_name, VFS_PROC_NR,
	(vir_bytes) proc_name, PROC_NAME_LEN);
  if (r != OK) goto core_exit;
  proc_name[PROC_NAME_LEN - 1] = '\0';

  /* write the core dump */
  f = get_filp(core_fd, VNODE_WRITE);
  assert(f != NULL);
  write_elf_core_file(f, csig, proc_name, regs_ptr);
  unlock_filp(f);

core_exit:
  /* The core file descriptor will be closed as part of the process exit. */
  free_proc(FP_EXITING);

  return(r);
}

/*===========================================================================*
 *				 ds_event				     *
 *===========================================================================*/
void
ds_event(void)
{
  char key[DS_MAX_KEYLEN];
  char *blkdrv_prefix = "drv.blk.";
  char *chrdrv_prefix = "drv.chr.";
  char *sckdrv_prefix = "drv.sck.";
  u32_t value;
  int type, ftype, r;
  endpoint_t owner_endpoint;

  /* Get the event and the owner from DS. */
  while ((r = ds_check(key, &type, &owner_endpoint)) == OK) {
	/* Only check for block, character, socket driver up events. */
	if (!strncmp(key, blkdrv_prefix, strlen(blkdrv_prefix))) {
		ftype = S_IFBLK;
	} else if (!strncmp(key, chrdrv_prefix, strlen(chrdrv_prefix))) {
		ftype = S_IFCHR;
	} else if (!strncmp(key, sckdrv_prefix, strlen(sckdrv_prefix))) {
		ftype = S_IFSOCK;
	} else {
		continue;
	}

	if ((r = ds_retrieve_u32(key, &value)) != OK) {
		printf("VFS: ds_event: ds_retrieve_u32 failed\n");
		break;
	}
	if (value != DS_DRIVER_UP) continue;

	/* Perform up. */
	if (ftype == S_IFBLK || ftype == S_IFCHR)
		dmap_endpt_up(owner_endpoint, (ftype == S_IFBLK));
	else
		smap_endpt_up(owner_endpoint);
  }

  if (r != ENOENT) printf("VFS: ds_event: ds_check failed: %d\n", r);
}

/* A function to be called on panic(). */
void panic_hook(void)
{
  printf("VFS mthread stacktraces:\n");
  mthread_stacktraces();
}

/*===========================================================================*
 *				do_getrusage				     *
 *===========================================================================*/
int do_getrusage(void)
{
	/* Obsolete vfs_getrusage(2) call from userland. The getrusage call is
	 * now fully handled by PM, and for any future fields that should be
	 * supplied by VFS, VFS should be queried by PM rather than by the user
	 * program directly.  TODO: remove this call after the next release.
	 */
	return OK;
}
