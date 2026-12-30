#include <sys/cdefs.h>
#include <lib.h>
#include "namespace.h"

#include <string.h>
#include <sys/statvfs.h>

/* As in statvfs.c: netbsd-11's name, and the plain one as an alias. */
#if defined(__weak_alias)
__weak_alias(getvfsstat, __getvfsstat90)
#endif

int getvfsstat(struct statvfs *buf, size_t bufsize, int flags)
{
  message m;

  memset(&m, 0, sizeof(m));
  m.m_lc_vfs_getvfsstat.buf = (vir_bytes) buf;
  m.m_lc_vfs_getvfsstat.len = bufsize;
  m.m_lc_vfs_getvfsstat.flags = flags;
  m.m_lc_vfs_getvfsstat.size = sizeof(*buf);	/* 0 means the old layout */
  return(_syscall(VFS_PROC_NR, VFS_GETVFSSTAT, &m));
}
