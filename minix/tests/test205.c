/* Test 205 - file holes read into copy-on-write pages.
 *
 * A file system fills a hole in a file with zeroes by a kernel memset into
 * the reader's buffer.  After fork() the parent and child share each private
 * page until one writes it, so that memset must go through VM like any other
 * write: the child's read() must not change the parent's copy.
 *
 * Subtest 1: an anonymous private page.
 * Subtest 2: a private mapping of a file page.
 */
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

#define PG	4096
#define HOLEFILE "t205.hole"
#define DATAFILE "t205.data"

static int
make_hole(void)
{
	int fd;

	/* One byte at 1 MB: everything before it is a hole. */
	if ((fd = open(HOLEFILE, O_RDWR | O_CREAT | O_TRUNC, 0600)) < 0) e(100);
	if (pwrite(fd, "x", 1, 1024 * 1024) != 1) e(101);
	return fd;
}

static void
check_cow(char *p, int fd, char fill)
{
	pid_t pid;
	int i, status;

	if ((pid = fork()) < 0) e(1);
	if (pid == 0) {
		/* Read zeroes from the hole straight into the shared page. */
		if (pread(fd, p, PG, 0) != PG) _exit(1);
		for (i = 0; i < PG; i++)
			if (p[i] != 0) _exit(2);
		_exit(0);
	}
	if (waitpid(pid, &status, 0) != pid) e(2);
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) e(3);

	for (i = 0; i < PG; i++)
		if (p[i] != fill) {
			e(4);
			break;
		}
}

static void
test_anon(int fd)
{
	char *p;

	subtest = 1;
	if ((p = mmap(NULL, PG, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE,
	    -1, 0)) == MAP_FAILED) e(10);
	memset(p, 'A', PG);
	check_cow(p, fd, 'A');
	munmap(p, PG);
}

static void
test_file(int fd)
{
	char buf[PG], *p;
	int dfd;

	subtest = 2;
	memset(buf, 'B', sizeof(buf));
	if ((dfd = open(DATAFILE, O_RDWR | O_CREAT | O_TRUNC, 0600)) < 0) e(10);
	if (write(dfd, buf, PG) != PG) e(11);
	if ((p = mmap(NULL, PG, PROT_READ | PROT_WRITE, MAP_PRIVATE, dfd, 0)) ==
	    MAP_FAILED) e(12);
	if (p[0] != 'B') e(13);		/* fault it in, still shared */
	check_cow(p, fd, 'B');
	munmap(p, PG);

	/* The file itself is unchanged too. */
	if (pread(dfd, buf, PG, 0) != PG) e(14);
	if (buf[0] != 'B' || buf[PG - 1] != 'B') e(15);
	close(dfd);
}

int
main(int argc, char **argv)
{
	int fd;

	start(205);

	fd = make_hole();
	test_anon(fd);
	test_file(fd);
	close(fd);

	quit();
	return 0;
}
