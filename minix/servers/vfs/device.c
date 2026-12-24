/*
 * This file contains a number of device-type independent device routines.
 *
 * The entry points in this file are:
 *   do_ioctl:          perform the IOCTL system call
 *   make_ioctl_grant:  make a grant for an IOCTL request to a device
 */

#include "fs.h"
#include "vnode.h"
#include "file.h"
#include <sys/ioctl.h>

/*
 * Perform the ioctl(2) system call.
 */
int
do_ioctl(void)
{
	unsigned long request;
	struct filp *f;
	register struct vnode *vp;
	vir_bytes arg;
	int r, fd;

	fd = job_m_in.m_lc_vfs_ioctl.fd;
	request = job_m_in.m_lc_vfs_ioctl.req;
	arg = (vir_bytes)job_m_in.m_lc_vfs_ioctl.arg;

	if ((f = get_filp(fd, VNODE_READ)) == NULL)
		return(err_code);
	vp = f->filp_vno;		/* get vnode pointer */

	switch (vp->v_mode & S_IFMT) {
	case S_IFBLK:
		f->filp_ioctl_fp = fp;

		r = bdev_ioctl(vp->v_sdev, who_e, request, arg);

		f->filp_ioctl_fp = NULL;
		break;

	case S_IFCHR:
		r = cdev_io(CDEV_IOCTL, vp->v_sdev, who_e, arg, 0, request,
		    f->filp_flags);
		break;

	case S_IFSOCK:
		r = sdev_ioctl(vp->v_sdev, request, arg, f->filp_flags);
		break;

	case S_IFIFO:
		/* FIONREAD on a pipe or FIFO: the bytes waiting to be read, which
		 * VFS keeps in v_size.  get_filp() locked the pipe's vnode
		 * exclusively, so no read or write is halfway through changing
		 * it.  A kqueue(2) descriptor also sits on a FIFO vnode, but is no
		 * pipe.  Clamp the count, since v_size comes from the hosting
		 * file system for a FIFO that was never opened before.
		 */
		if (request == FIONREAD && f->filp_kq == NULL) {
			int n;

			if (vp->v_size <= 0)
				n = 0;
			else if (vp->v_size > PIPE_BUF)
				n = PIPE_BUF;
			else
				n = (int)vp->v_size;

			r = sys_datacopy_wrapper(SELF, (vir_bytes)&n, who_e,
			    arg, sizeof(n));
		} else {
			r = ENOTTY;
		}
		break;

	default:
		r = ENOTTY;
	}

	unlock_filp(f);

	return r;
}

/*
 * Create a magic grant for the given IOCTL request.
 */
cp_grant_id_t
make_ioctl_grant(endpoint_t driver_e, endpoint_t user_e, vir_bytes buf,
	unsigned long request)
{
	cp_grant_id_t grant;
	int access;
	size_t size;

	/*
	 * For IOCTLs, the bytes parameter contains the IOCTL request.
	 * This request encodes the requested access method and buffer size.
	 */
	access = 0;
	if (_MINIX_IOCTL_IOR(request)) access |= CPF_WRITE;
	if (_MINIX_IOCTL_IOW(request)) access |= CPF_READ;
	if (_MINIX_IOCTL_BIG(request))
		size = _MINIX_IOCTL_SIZE_BIG(request);
	else
		size = _MINIX_IOCTL_SIZE(request);

	/*
	 * Grant access to the buffer even if no I/O happens with the ioctl,
	 * although now that we no longer identify responses based on grants,
	 * this is not strictly necessary.
	 */
	grant = cpf_grant_magic(driver_e, user_e, buf, size, access);

	if (!GRANT_VALID(grant))
		panic("VFS: cpf_grant_magic failed");

	return grant;
}
