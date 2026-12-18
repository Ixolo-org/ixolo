#include "fs.h"
#include "inode.h"
#include <sys/time.h>
#include <sys/stat.h>


/*===========================================================================*
 *				ns_kept					     *
 *===========================================================================*/
static long ns_kept(struct inode *rip, long ns)
{
/* The nanoseconds a time set on this inode keeps: all of them on a V4 file
 * system with MFS_COMPAT_NSEC, none elsewhere (whole seconds on disk).
 */
  if (rip->i_sp->s_feature_compat & MFS_COMPAT_NSEC)
	return(ns);
  return(0);
}


/*===========================================================================*
 *				fs_utime				     *
 *===========================================================================*/
int fs_utime(ino_t ino_nr, struct timespec *atime, struct timespec *mtime)
{
  register struct inode *rip;

  /* Temporarily open the file. */
  if( (rip = get_inode(fs_dev, ino_nr)) == NULL)
        return(EINVAL);

  /* An immutable or append-only file's timestamps may not be set (V4). */
  if(rip->i_flags & (UF_IMMUTABLE | SF_IMMUTABLE | UF_APPEND | SF_APPEND)) {
	put_inode(rip);
	return(EPERM);
  }

  rip->i_update = CTIME; /* discard any stale ATIME and MTIME flags */

  switch (atime->tv_nsec) {
  case UTIME_NOW:
	rip->i_update |= ATIME;
	break;
  case UTIME_OMIT: /* do not touch */
	break;
  default:
	/* Nanoseconds are kept with MFS_COMPAT_NSEC, else rounded down. */
	rip->i_atime = atime->tv_sec;
	rip->i_atime_ns = ns_kept(rip, atime->tv_nsec);
	break;
  }

  switch (mtime->tv_nsec) {
  case UTIME_NOW:
	rip->i_update |= MTIME;
	break;
  case UTIME_OMIT: /* do not touch */
	break;
  default:
	/* Nanoseconds are kept with MFS_COMPAT_NSEC, else rounded down. */
	rip->i_mtime = mtime->tv_sec;
	rip->i_mtime_ns = ns_kept(rip, mtime->tv_nsec);
	break;
  }

  IN_MARKDIRTY(rip);

  put_inode(rip);
  return(OK);
}

