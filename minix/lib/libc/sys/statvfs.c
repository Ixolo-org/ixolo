#include <sys/cdefs.h>
#include <lib.h>
#include "namespace.h"

#include <sys/types.h>
#include <sys/statvfs.h>
#include <string.h>

/*
 * <sys/statvfs.h> renames these to netbsd-11's __statvfs190/__statvfs90.
 * Keep the plain names too: configure scripts link against them without the
 * header.
 */
#ifdef __weak_alias
__weak_alias(statvfs, __statvfs90)
__weak_alias(statvfs1, __statvfs190)
#endif

int statvfs1(const char *name, struct statvfs *buffer, int flags)
{
  message m;

  memset(&m, 0, sizeof(m));
  m.m_lc_vfs_statvfs1.len = 0;	/* VFS copies the path */
  m.m_lc_vfs_statvfs1.name =  (vir_bytes)name;
  m.m_lc_vfs_statvfs1.buf = (vir_bytes)buffer;
  m.m_lc_vfs_statvfs1.flags = flags;
  m.m_lc_vfs_statvfs1.size = sizeof(*buffer);	/* 0 means the old layout */
  return(_syscall(VFS_PROC_NR, VFS_STATVFS1, &m));
}

int statvfs(const char *name, struct statvfs *buffer)
{
  return statvfs1(name, buffer, ST_WAIT);
}
