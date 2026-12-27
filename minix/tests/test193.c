/* Test 193 - FIONREAD on pipes and named FIFOs.
 *
 * Subtest 1: pipe(2).  Subtest 2: a named FIFO opened with open().  Both
 * check that FIONREAD reports 0 when empty, N after writing N bytes, N-k after
 * reading k, a full PIPE_BUF, and the count left after the writer closes.  A
 * FIFO closed with unread data is empty when it is opened again and its size
 * on the file system stays 0, an immutable FIFO still opens, and neither
 * truncate() nor ftruncate() can change a FIFO's count.  Subtest 3: other
 * ioctls on a pipe still fail with ENOTTY, a bad pointer gives EFAULT,
 * ftruncate() on a pipe fails with EINVAL, and a kqueue(2) descriptor, which
 * VFS also keeps on a FIFO vnode, has no FIONREAD.
 */
#include <sys/types.h>
#include <sys/event.h>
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
	struct stat st;
	int rfd, wfd;

	subtest = 2;
	(void)unlink(FIFO);
	if (mkfifo(FIFO, 0600) != 0) e(1);
	if ((rfd = open(FIFO, O_RDONLY | O_NONBLOCK)) < 0) e(2);
	if ((wfd = open(FIFO, O_WRONLY)) < 0) e(3);
	if (fcntl(rfd, F_SETFL, 0) != 0) e(4);
	check_counts(rfd, wfd);

	/* Neither truncate() nor ftruncate() changes the count. */
	if ((rfd = open(FIFO, O_RDONLY | O_NONBLOCK)) < 0) e(5);
	if ((wfd = open(FIFO, O_WRONLY)) < 0) e(6);
	if (write(wfd, "abcdefghij", 10) != 10) e(7);
	errno = 0;
	if (ftruncate(wfd, 0x80000000LL) != -1 || errno != EINVAL) e(8);
	errno = 0;
	if (ftruncate(wfd, 0) != -1 || errno != EINVAL) e(9);
	errno = 0;
	if (truncate(FIFO, 4096) != -1 || errno != EINVAL) e(10);
	if (nread(rfd) != 10) e(11);

	/* Data left unread when the last descriptor closes is gone: a new
	 * opener starts from an empty FIFO.
	 */
	if (close(wfd) != 0) e(12);
	if (close(rfd) != 0) e(13);
	if ((rfd = open(FIFO, O_RDONLY | O_NONBLOCK)) < 0) e(14);
	if (nread(rfd) != 0) e(15);
	if (close(rfd) != 0) e(16);

	/* The unread count is not inode metadata: closing a FIFO with data
	 * in it leaves its size on the file system at 0.
	 */
	if ((rfd = open(FIFO, O_RDONLY | O_NONBLOCK)) < 0) e(17);
	if ((wfd = open(FIFO, O_WRONLY)) < 0) e(18);
	if (write(wfd, "abcdefghij", 10) != 10) e(19);
	if (close(wfd) != 0) e(21);
	if (close(rfd) != 0) e(22);
	if (stat(FIFO, &st) != 0) e(23);
	if (st.st_size != 0) e(24);

	/* Opening a FIFO writes nothing to it, so an immutable FIFO opens
	 * (where the file system has the flag).
	 */
	if (chflags(FIFO, UF_IMMUTABLE) == 0) {
		if ((rfd = open(FIFO, O_RDONLY | O_NONBLOCK)) < 0) e(25);
		if ((wfd = open(FIFO, O_WRONLY)) < 0) e(26);
		if (write(wfd, "abc", 3) != 3) e(27);
		if (nread(rfd) != 3) e(28);
		if (close(wfd) != 0) e(29);
		if (close(rfd) != 0) e(30);
		if ((rfd = open(FIFO, O_RDONLY | O_NONBLOCK)) < 0) e(31);
		if (nread(rfd) != 0) e(32);
		if (close(rfd) != 0) e(33);
		if (chflags(FIFO, 0) != 0) e(34);
	}
	if (unlink(FIFO) != 0) e(35);
}

static void
test_errors(void)
{
	struct termios tio;
	int fd[2], kq, n;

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
	errno = 0;
	if (ftruncate(fd[1], 0) != -1 || errno != EINVAL) e(7);
	if (nread(fd[0]) != 2) e(8);
	if (close(fd[0]) != 0) e(9);
	if (close(fd[1]) != 0) e(10);

	if ((kq = kqueue()) < 0) e(11);
	errno = 0;
	if (ioctl(kq, FIONREAD, &n) != -1 || errno != ENOTTY) e(12);
	if (close(kq) != 0) e(13);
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
