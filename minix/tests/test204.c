/* Test 204 - VM checks mmap() arguments itself.
 *
 * libc checks some mmap() arguments, but VM_MMAP can be sent without libc,
 * so VM must check them too.  Send raw requests:
 *
 * Subtest 1: a MAP_FIXED address that is not page aligned is refused; an
 *	unaligned hint is rounded down.
 * Subtest 2: a region of 2^32 + 1 pages is refused.  The page count used to
 *	be kept in 32 bits, so VM made such a region with a 1-entry page table.
 * Subtest 3: physical placement flags are refused to a user process.
 * Subtest 4: RLIMIT_AS is enforced, and brk() past the address space fails.
 */
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <lib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

#define PG	4096UL

static void *
raw_mmap(vir_bytes addr, size_t len, int prot, int flags, int *err)
{
	message m;

	memset(&m, 0, sizeof(m));
	m.m_mmap.addr = (void *)addr;
	m.m_mmap.len = len;
	m.m_mmap.prot = prot;
	m.m_mmap.flags = flags;
	m.m_mmap.fd = -1;
	m.m_mmap.forwhom = SELF;
	if (_syscall(VM_PROC_NR, VM_MMAP, &m) < 0) {
		*err = errno;
		return MAP_FAILED;
	}
	*err = 0;
	return m.m_mmap.retaddr;
}

static void
test_align(void)
{
	char *base, *p;
	int err;

	subtest = 1;

	/* Find a free, aligned spot, then give it back. */
	if ((base = mmap(NULL, 4 * PG, PROT_READ | PROT_WRITE,
	    MAP_ANON | MAP_PRIVATE, -1, 0)) == MAP_FAILED) e(1);
	if (munmap(base, 4 * PG) != 0) e(2);

	p = raw_mmap((vir_bytes)base + 123, PG, PROT_READ | PROT_WRITE,
	    MAP_ANON | MAP_PRIVATE | MAP_FIXED, &err);
	if (p != MAP_FAILED) {
		e(3);
		munmap((void *)((vir_bytes)p & ~(PG - 1)), 2 * PG);
	} else if (err != EINVAL) e(4);

	p = raw_mmap((vir_bytes)base + 123, PG, PROT_READ | PROT_WRITE,
	    MAP_ANON | MAP_PRIVATE, &err);
	if (p == MAP_FAILED) e(5);
	else {
		if ((vir_bytes)p % PG) e(6);
		p[0] = 1;
		p[PG - 1] = 2;
		if (munmap((void *)((vir_bytes)p & ~(PG - 1)), PG) != 0) e(7);
	}
}

static void
test_huge(void)
{
	size_t len = ((1UL << 32) + 1) * PG;	/* 16 TiB + one page */
	char *p;
	int err;

	subtest = 2;

	p = raw_mmap(0, len, PROT_NONE, MAP_ANON | MAP_PRIVATE, &err);
	if (p != MAP_FAILED) {
		/* Do not touch it: on an unfixed VM that would index far past
		 * the region's page table. */
		e(1);
		munmap(p, len);
	} else if (err != ENOMEM) e(2);

	/* Past the address space. */
	p = raw_mmap(0, (size_t)-PG, PROT_NONE, MAP_ANON | MAP_PRIVATE, &err);
	if (p != MAP_FAILED) e(3);
	else if (err != ENOMEM) e(4);
}

static void
test_flags(void)
{
	static const int bad[] = {
		MAP_CONTIG | MAP_PREALLOC,
		MAP_LOWER16M,
		MAP_LOWER1M,
	};
	unsigned int i;
	char *p;
	int err;

	subtest = 3;

	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		p = raw_mmap(0, PG, PROT_READ | PROT_WRITE,
		    MAP_ANON | MAP_PRIVATE | bad[i], &err);
		if (p != MAP_FAILED) {
			e(1 + 2 * i);
			munmap(p, PG);
		} else if (err != EINVAL) e(2 + 2 * i);
	}

	/* MAP_ALIGNED(n) shares a bit with MAP_USERMEM; it still works. */
	if ((p = mmap(NULL, PG, PROT_READ | PROT_WRITE,
	    MAP_ANON | MAP_PRIVATE | MAP_ALIGNED(21), -1, 0)) == MAP_FAILED)
		e(10);
	else {
		p[0] = 1;
		if (munmap(p, PG) != 0) e(11);
	}
}

static void
test_limits(void)
{
	struct rlimit rl;
	char *p;
	pid_t pid;
	int status;

	subtest = 4;

	if (sbrk(0) == (void *)-1) e(1);
	if (brk((char *)-PG) == 0) e(2);
	else if (errno != ENOMEM) e(3);
	if (brk((char *)sbrk(0) + ((1UL << 32) + 1) * PG) == 0) e(4);
	else if (errno != ENOMEM) e(5);

	/* In a child, so the limit goes with it. */
	if ((pid = fork()) == -1) e(6);
	if (pid == 0) {
		rl.rlim_cur = rl.rlim_max = 64 * 1024 * 1024;
		if (setrlimit(RLIMIT_AS, &rl) != 0) _exit(1);
		p = mmap(NULL, 256 * 1024 * 1024, PROT_READ | PROT_WRITE,
		    MAP_ANON | MAP_PRIVATE, -1, 0);
		if (p != MAP_FAILED) _exit(2);
		if (errno != ENOMEM) _exit(3);
		_exit(0);
	}
	if (waitpid(pid, &status, 0) != pid) e(7);
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) e(8);
}

static void
test_flags_and_offset(void)
{
	message m;
	int fd, err;
	char buf[PG];

	subtest = 5;

	/* Both MAP_SHARED and MAP_PRIVATE is invalid. */
	if (raw_mmap(0, PG, PROT_READ | PROT_WRITE,
	    MAP_ANON | MAP_SHARED | MAP_PRIVATE, &err) != MAP_FAILED) e(1);
	else if (err != EINVAL) e(2);

	/* File mappings must have a non-negative, page-aligned offset. */
	fd = open("t204_file", O_RDWR | O_CREAT | O_TRUNC, 0600);
	if (fd < 0) e(3);
	memset(buf, 0, sizeof(buf));
	if (write(fd, buf, sizeof(buf)) != (ssize_t)sizeof(buf)) e(4);

	memset(&m, 0, sizeof(m));
	m.m_mmap.len = PG;
	m.m_mmap.prot = PROT_READ;
	m.m_mmap.flags = MAP_PRIVATE;
	m.m_mmap.fd = fd;
	m.m_mmap.offset = -1;
	m.m_mmap.forwhom = SELF;
	if (_syscall(VM_PROC_NR, VM_MMAP, &m) == 0) e(5);
	else if (errno != EINVAL) e(6);

	m.m_mmap.offset = 1;
	if (_syscall(VM_PROC_NR, VM_MMAP, &m) == 0) e(7);
	else if (errno != EINVAL) e(8);

	m.m_mmap.offset = -(off_t)PG;
	if (_syscall(VM_PROC_NR, VM_MMAP, &m) == 0) e(9);
	else if (errno != EINVAL) e(10);

	close(fd);
	unlink("t204_file");
}

int
main(int argc, char **argv)
{
	start(204);

	test_align();
	test_huge();
	test_flags();
	test_limits();
	test_flags_and_offset();

	quit();
	return 0;
}
