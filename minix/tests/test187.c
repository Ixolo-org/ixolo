/*
 * test187: a process may have OPEN_MAX (1024) descriptors, and every one of
 * them works with poll(2), select(2) and kevent(2).
 *
 * The limit used to be 255, too few for a web server or a database with a
 * few hundred connections; FD_SETSIZE was 255 as well, and poll(), which
 * libc builds on select(), gave POLLNVAL for any descriptor past it.
 *
 * 1. getrlimit(RLIMIT_NOFILE), sysconf(_SC_OPEN_MAX) and getdtablesize()
 *    report at least 1024, and agree.
 * 2. Distinct open files (pipes) past 255, then dup() up to EMFILE: the last
 *    descriptor is the limit minus one.
 * 3. poll(), select() and kevent() on the highest descriptors.
 * 4. A child inherits the high descriptors; closefrom() closes them all.
 */
#include <sys/types.h>
#include <sys/event.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

#define WANT	1024		/* the least limit this test accepts */
#define NPIPES	200		/* 400 distinct files, past the old 255 */

static long lim;

static void
test_limits(void)
{
	struct rlimit rl;

	subtest = 1;

	if (getrlimit(RLIMIT_NOFILE, &rl) != 0) e(1);
	if (rl.rlim_cur < WANT || rl.rlim_max < rl.rlim_cur) e(2);
	lim = (long) rl.rlim_cur;
	if (sysconf(_SC_OPEN_MAX) != lim) e(3);
	if (getdtablesize() != lim) e(4);
	if (OPEN_MAX < WANT || FD_SETSIZE < OPEN_MAX) e(5);
}

static void
test_fill(void)
{
	int p[NPIPES][2], i, fd, hi, last;
	struct pollfd pfd[2];
	fd_set rd, wr;
	struct timeval tv;
	struct kevent kev;
	struct timespec ts;
	pid_t pid;
	int status, kq, acc, rfd, wfd;
	char c;

	subtest = 2;

	if ((kq = kqueue()) < 0) e(1);
	for (i = 0; i < NPIPES; i++)
		if (pipe(p[i]) != 0) e(2);

	/* Fill the table: the last pipe's ends again, alternately. */
	last = -1;
	for (i = 0;; i++) {
		if ((fd = dup(p[NPIPES - 1][i & 1])) < 0) {
			if (errno != EMFILE) e(3);
			break;
		}
		last = fd;
	}
	if (last != lim - 1) e(4);
	if (dup(0) != -1 || errno != EMFILE) e(5);
	if (fcntl(0, F_DUPFD, lim) != -1 || errno != EINVAL) e(6);

	/* The top two: lim - 1 is a dup of an end, as is lim - 2. */
	hi = lim - 1;
	if (write(p[NPIPES - 1][1], "x", 1) != 1) e(7);

	subtest = 3;

	/* Which of the top two is the read end depends on the count. */
	if ((acc = fcntl(hi, F_GETFL)) < 0) e(1);
	rfd = (acc & O_ACCMODE) == O_RDONLY ? hi : hi - 1;
	wfd = rfd == hi ? hi - 1 : hi;

	memset(pfd, 0, sizeof(pfd));
	pfd[0].fd = rfd;
	pfd[0].events = POLLIN;
	pfd[1].fd = wfd;
	pfd[1].events = POLLOUT;
	if (poll(pfd, 2, 1000) != 2) e(2);
	if (pfd[0].revents != POLLIN || pfd[1].revents != POLLOUT) e(3);

	FD_ZERO(&rd);
	FD_ZERO(&wr);
	FD_SET(rfd, &rd);
	FD_SET(wfd, &wr);
	tv.tv_sec = 1;
	tv.tv_usec = 0;
	if (select(hi + 1, &rd, &wr, NULL, &tv) != 2) e(4);
	if (!FD_ISSET(rfd, &rd) || !FD_ISSET(wfd, &wr)) e(5);

	EV_SET(&kev, rfd, EVFILT_READ, EV_ADD, 0, 0, NULL);
	if (kevent(kq, &kev, 1, NULL, 0, NULL) != 0) e(6);
	ts.tv_sec = 1;
	ts.tv_nsec = 0;
	memset(&kev, 0, sizeof(kev));
	if (kevent(kq, NULL, 0, &kev, 1, &ts) != 1) e(7);
	if ((int) kev.ident != rfd || kev.filter != EVFILT_READ ||
	    kev.data < 1) e(8);
	if (read(rfd, &c, 1) != 1 || c != 'x') e(9);

	subtest = 4;

	if ((pid = fork()) < 0) {
		e(1);
		return;
	}
	if (pid == 0) {
		/* The child has them all, and closefrom() closes them. */
		if (fcntl(hi, F_GETFD) < 0) _exit(1);
		if (write(p[NPIPES - 1][1], "y", 1) != 1) _exit(2);
		if (closefrom(3) != 0) _exit(3);
		if (fcntl(hi, F_GETFD) != -1 || errno != EBADF) _exit(4);
		if (fcntl(300, F_GETFD) != -1 || errno != EBADF) _exit(5);
		if (dup(0) != 3) _exit(6);
		_exit(0);
	}
	if (waitpid(pid, &status, 0) != pid) {
		e(2);
		return;
	}
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) e(3);
	if (read(p[NPIPES - 1][0], &c, 1) != 1 || c != 'y') e(4);

	if (closefrom(3) != 0) e(5);
	if (fcntl(hi, F_GETFD) != -1 || errno != EBADF) e(6);
}

int
main(int argc, char **argv)
{

	start(187);
	test_limits();
	test_fill();
	quit();
	return 0;
}
