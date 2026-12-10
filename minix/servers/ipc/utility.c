#include "inc.h"

int
check_perm(struct ipc_perm * req, endpoint_t who, int mode)
{
	int req_mode;
	uid_t uid;
	gid_t gid;

	uid = getnuid(who);
	gid = getngid(who);
	mode &= 0700;

	/* Root is allowed to do anything. */
	if (uid == 0)
		return TRUE;

	if (uid == req->uid || uid == req->cuid) {
		/* Same user. */
		req_mode = req->mode & 0700;
	} else if (gid == req->gid || gid == req->cgid) {
		/* Same group. */
		req_mode = req->mode & 0070;
		mode >>= 3;
	} else {
		/* Other user and group. */
		req_mode = req->mode & 0007;
		mode >>= 6;
	}

	return (mode && ((mode & req_mode) == mode));
}

/*
 * Copy over an ipc_perm structure to an ipc_perm_sysctl structure.
 */
void
prepare_mib_perm(struct ipc_perm_sysctl * perms, const struct ipc_perm * perm)
{

	memset(perms, 0, sizeof(*perms));
	perms->_key = perm->_key;
	perms->uid = perm->uid;
	perms->gid = perm->gid;
	perms->cuid = perm->cuid;
	perms->cgid = perm->cgid;
	perms->mode = perm->mode;
	perms->_seq = perm->_seq;
}

/*
 * A key for a process-shared object (psync.c, psem.c): what a process must
 * show, with the object's id, to use it.  Never 0, which no caller that
 * did not get a key may pass for one.  RDRAND where the CPU has it (see
 * minix_rand32()); otherwise far weaker, but still not the slot number.
 */
uint64_t
ipc_key64(void)
{
	uint64_t key;

	do
		key = ((uint64_t)minix_rand32() << 32) | minix_rand32();
	while (key == 0);
	return key;
}

/*
 * Timed waits (psync.c, psem.c, mqueue.c).  A wait until a time on
 * CLOCK_REALTIME keeps that time, and its timer goes off at least every
 * IPC_RT_RECHECK to look at the clock again, so that a clock_settime(2)
 * meanwhile moves the end of the wait, sooner or later, as POSIX has it
 * (within that much: PM tells nobody but its own timers of a clock step).
 */
#define IPC_RT_RECHECK	1000000000ULL		/* ns */

/* The end of a wait until 'sec', 'nsec' on CLOCK_REALTIME if 'rt', else on
 * CLOCK_MONOTONIC: OK, ETIMEDOUT if it has passed, EINVAL. */
int
ipc_deadline(int rt, int64_t sec, long nsec, struct ipc_deadline *dl)
{
	u64_t due;
	int r;

	if ((r = abs_deadline_ns(rt, sec, nsec, &due)) != OK)
		return r;
	dl->due = due;
	dl->rt = rt;
	dl->rt_ns = rt ? (int64_t)due + realtime_ahead_ns() : 0;
	return OK;
}

/* The ticks to set a wait's timer to, or 0 if the wait is over. */
clock_t
ipc_deadline_ticks(struct ipc_deadline *dl)
{
	u64_t now, when;
	int64_t due;

	if (dl->rt) {
		due = dl->rt_ns - realtime_ahead_ns();
		dl->due = (due > 0) ? (u64_t)due : 0;
	}
	now = uptime_ns(NULL);
	if (now >= dl->due)
		return 0;
	when = dl->due;
	if (dl->rt && when - now > IPC_RT_RECHECK)
		when = now + IPC_RT_RECHECK;
	return deadline_ticks(when);
}

/*
 * The token file of a named semaphore or message queue, as the caller's
 * descriptor 'fd' for it has it, rather than as the caller says it is: its
 * dev and ino, and its access mode (O_ACCMODE).  With 'lfdp', the server
 * keeps a descriptor of its own for the file there, which pins its inode:
 * no other file gets the same dev and ino while the object lives.
 * OK, or EBADF.
 */
/* fcntl(fd, F_GETFL), which the system library has not. */
static int
getfl(int fd)
{
	message m;

	memset(&m, 0, sizeof(m));
	m.m_lc_vfs_fcntl.fd = fd;
	m.m_lc_vfs_fcntl.cmd = F_GETFL;
	return _syscall(VFS_PROC_NR, VFS_FCNTL, &m);
}

int
ipc_token(endpoint_t endpt, int fd, uint64_t *dev, uint64_t *ino, int *accp,
	int *lfdp)
{
	struct stat st;
	int lfd, fl;

	if (fd < 0 || (lfd = copyfd(endpt, fd, COPYFD_FROM)) < 0)
		return EBADF;
	if (fstat(lfd, &st) != 0 || !S_ISREG(st.st_mode) ||
	    (fl = getfl(lfd)) < 0) {
		(void)close(lfd);
		return EBADF;
	}
	*dev = st.st_dev;
	*ino = st.st_ino;
	if (accp != NULL)
		*accp = fl & O_ACCMODE;
	if (lfdp != NULL)
		*lfdp = lfd;
	else
		(void)close(lfd);
	return OK;
}

/* Has the token file the server keeps 'lfd' for lost its last name? */
int
ipc_token_unlinked(int lfd)
{
	struct stat st;

	return fstat(lfd, &st) == 0 && st.st_nlink == 0;
}
