/* Test 193 - FIONREAD on pipes and named FIFOs.
 *
 * Subtest 1: pipe(2).  Subtest 2: a named FIFO opened with open().  Both
 * check that FIONREAD reports 0 when empty, N after writing N bytes, N-k after
 * reading k, a full PIPE_BUF, and the count left after the writer closes.
 * Subtest 3: other ioctls on a pipe still fail with ENOTTY, and a bad
 * pointer gives EFAULT.
 */
#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include "common.h"

#define FIFO	"fifo193"

static int
nread(int fd)
{
	int n = -1;

	if (ioctl(fd, FIONREAD, &n) != 0) e(100);
	return n;
}

static void
check_counts(int rfd, int wfd)
{
	char buf[PIPE_BUF];

	memset(buf, 'x', sizeof(buf));

	if (nread(rfd) != 0) e(1);
	if (write(wfd, buf, 100) != 100) e(2);
	if (nread(rfd) != 100) e(3);
	if (read(rfd, buf, 30) != 30) e(4);
	if (nread(rfd) != 70) e(5);
	if (write(wfd, buf, 5) != 5) e(6);
	if (nread(rfd) != 75) e(7);
	if (read(rfd, buf, sizeof(buf)) != 75) e(8);
	if (nread(rfd) != 0) e(9);

	/* A full PIPE_BUF. */
	if (write(wfd, buf, PIPE_BUF) != PIPE_BUF) e(10);
	if (nread(rfd) != PIPE_BUF) e(11);
	if (read(rfd, buf, 1) != 1) e(12);
	if (nread(rfd) != PIPE_BUF - 1) e(13);

	/* Data left when the writer closes is still counted, then drained. */
	if (close(wfd) != 0) e(14);
	if (nread(rfd) != PIPE_BUF - 1) e(15);
	if (read(rfd, buf, sizeof(buf)) != PIPE_BUF - 1) e(16);
	if (nread(rfd) != 0) e(17);
	if (read(rfd, buf, 1) != 0) e(18);	/* EOF */
	if (close(rfd) != 0) e(19);
}

static void
test_pipe(void)
{
	int fd[2];

	subtest = 1;
	if (pipe(fd) != 0) e(1);
	check_counts(fd[0], fd[1]);
}

static void
test_fifo(void)
{
	int rfd, wfd;

	subtest = 2;
	(void)unlink(FIFO);
	if (mkfifo(FIFO, 0600) != 0) e(1);
	if ((rfd = open(FIFO, O_RDONLY | O_NONBLOCK)) < 0) e(2);
	if ((wfd = open(FIFO, O_WRONLY)) < 0) e(3);
	if (fcntl(rfd, F_SETFL, 0) != 0) e(4);
	check_counts(rfd, wfd);

	/* A new opener starts from an empty FIFO. */
	if ((rfd = open(FIFO, O_RDONLY | O_NONBLOCK)) < 0) e(5);
	if (nread(rfd) != 0) e(6);
	if (close(rfd) != 0) e(7);
	if (unlink(FIFO) != 0) e(8);
}

static void
test_errors(void)
{
	struct termios tio;
	int fd[2];

	subtest = 3;
	if (pipe(fd) != 0) e(1);
	if (isatty(fd[0])) e(2);
	errno = 0;
	if (tcgetattr(fd[0], &tio) != -1 || errno != ENOTTY) e(3);
	errno = 0;
	if (ioctl(fd[0], FIONREAD, (int *)NULL) != -1 || errno != EFAULT)
		e(4);
	if (write(fd[1], "ab", 2) != 2) e(5);
	if (nread(fd[0]) != 2) e(6);
	if (close(fd[0]) != 0) e(7);
	if (close(fd[1]) != 0) e(8);
}

int
main(int argc, char **argv)
{
	start(193);

	test_pipe();
	test_fifo();
	test_errors();

	quit();
	return 0;
}
