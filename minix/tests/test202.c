/* Test 202 - statvfs in netbsd-11's layout and in the one before.
 *
 * Subtest 1: statvfs(), fstatvfs(), getvfsstat() and getmntinfo() work, the
 * root file system shows up, and pathconf(_PC_NO_TRUNC) still holds.
 * Subtest 2: a request without a structure size (what the libc of binaries
 * built before sends) gets the old layout: 32-bit f_spare, no
 * f_mntfromlabel, ST_NOTRUNC on its old bit; getvfsstat() steps through the
 * buffer by the old size.
 * Subtest 3: a request with a size VFS does not know is refused.
 */
#include <sys/types.h>
#include <sys/statvfs.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <lib.h>

#include "common.h"

struct statvfs90 {
	unsigned long	f_flag, f_bsize, f_frsize, f_iosize;
	fsblkcnt_t	f_blocks, f_bfree, f_bavail, f_bresvd;
	fsfilcnt_t	f_files, f_ffree, f_favail, f_fresvd;
	uint64_t	f_syncreads, f_syncwrites, f_asyncreads, f_asyncwrites;
	fsid_t		f_fsidx;
	unsigned long	f_fsid, f_namemax;
	uid_t		f_owner;
	uint32_t	f_spare[4];
	char		f_fstypename[_VFS_NAMELEN];
	char		f_mntonname[_VFS_MNAMELEN];
	char		f_mntfromname[_VFS_MNAMELEN];
};
#define ST_ONOTRUNC	0x00200000UL

static int
raw_statvfs(const char *path, void *buf, size_t size)
{
	message m;

	memset(&m, 0, sizeof(m));
	m.m_lc_vfs_statvfs1.name = (vir_bytes)path;
	m.m_lc_vfs_statvfs1.buf = (vir_bytes)buf;
	m.m_lc_vfs_statvfs1.flags = ST_WAIT;
	m.m_lc_vfs_statvfs1.size = size;
	return _syscall(VFS_PROC_NR, VFS_STATVFS1, &m);
}

static int
raw_getvfsstat(void *buf, size_t len, size_t size)
{
	message m;

	memset(&m, 0, sizeof(m));
	m.m_lc_vfs_getvfsstat.buf = (vir_bytes)buf;
	m.m_lc_vfs_getvfsstat.len = len;
	m.m_lc_vfs_getvfsstat.flags = ST_NOWAIT;
	m.m_lc_vfs_getvfsstat.size = size;
	return _syscall(VFS_PROC_NR, VFS_GETVFSSTAT, &m);
}

static void
test202a(void)
{
	struct statvfs sv, *list;
	int fd, n, i, root = 0;

	subtest = 1;

	if (statvfs("/", &sv) != 0) e(1);
	if (strcmp(sv.f_mntonname, "/") != 0) e(2);
	if (sv.f_bsize == 0 || sv.f_namemax == 0) e(3);
	if ((fd = open("/", O_RDONLY)) < 0) e(4);
	memset(&sv, 0, sizeof(sv));
	if (fstatvfs(fd, &sv) != 0) e(5);
	if (strcmp(sv.f_mntonname, "/") != 0) e(6);
	close(fd);

	if ((n = getmntinfo(&list, ST_NOWAIT)) <= 0) e(7);
	for (i = 0; i < n; i++)
		if (strcmp(list[i].f_mntonname, "/") == 0)
			root++;
	if (root != 1) e(8);

	if (pathconf("/", _PC_NO_TRUNC) != 1) e(9);
}

static void
test202b(void)
{
	struct statvfs nsv;
	struct statvfs90 osv, *olist;
	int n, i, root = 0;

	subtest = 2;

	if (statvfs("/", &nsv) != 0) e(1);
	memset(&osv, 0xa5, sizeof(osv));
	if (raw_statvfs("/", &osv, 0) != 0) e(2);
	if (strcmp(osv.f_mntonname, "/") != 0) e(3);
	if (strcmp(osv.f_fstypename, nsv.f_fstypename) != 0) e(4);
	if (osv.f_bsize != nsv.f_bsize || osv.f_blocks != nsv.f_blocks) e(5);
	if ((nsv.f_flag & ST_NOTRUNC) && !(osv.f_flag & ST_ONOTRUNC)) e(6);
	if (osv.f_flag & ST_NOTRUNC) e(7);	/* bit 32 is not in the old one */

	if ((olist = calloc(16, sizeof(*olist))) == NULL) e(8);
	if ((n = raw_getvfsstat(olist, 16 * sizeof(*olist), 0)) <= 0) e(9);
	for (i = 0; i < n; i++)
		if (strcmp(olist[i].f_mntonname, "/") == 0)
			root++;
	if (root != 1) e(10);
	free(olist);
}

static void
test202c(void)
{
	char buf[8192];

	subtest = 3;

	errno = 0;
	if (raw_statvfs("/", buf, sizeof(struct statvfs) - 8) != -1) e(1);
	if (errno != EINVAL) e(2);
	errno = 0;
	if (raw_getvfsstat(buf, sizeof(buf), 12) != -1) e(3);
	if (errno != EINVAL) e(4);
}

int
main(int argc, char **argv)
{

	start(202);

	test202a();
	test202b();
	test202c();

	quit();
	return 0;
}
