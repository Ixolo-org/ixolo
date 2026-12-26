/* Test 130 - kqueue(2) and kevent(2). */
#include <sys/types.h>
#include <sys/event.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "common.h"

int max_error = 3;

static const struct timespec zero = { 0, 0 };

/* kevent() with one change (or none, if 'filter' is -1) and room for 'n'
 * events.
 */
static int
kev(int kq, uintptr_t ident, int filter, int flags, int fflags, int64_t data,
	struct kevent *out, int n, const struct timespec *ts)
{
	struct kevent ch;

	if (filter == -1)
		return kevent(kq, NULL, 0, out, n, ts);
	EV_SET(&ch, ident, filter, flags, fflags, data, (intptr_t)0x1234);
	return kevent(kq, &ch, 1, out, n, ts);
}

static long
elapsed_ms(struct timespec *t0)
{
	struct timespec t1;

	clock_gettime(CLOCK_MONOTONIC, &t1);
	return (t1.tv_sec - t0->tv_sec) * 1000 +
	    (t1.tv_nsec - t0->tv_nsec) / 1000000;
}

static void
test_basics(void)
{
	struct kevent ev;
	char c;
	int kq, p[2];

	subtest = 1;
	if ((kq = kqueue()) < 0) e(1);
	if (read(kq, &c, 1) != -1 || errno != EINVAL) e(2);
	if (pipe(p) != 0) e(3);
	if (kevent(p[0], NULL, 0, &ev, 1, &zero) != -1 || errno != EBADF) e(4);

	/* Nothing ready yet. */
	if (kev(kq, p[0], EVFILT_READ, EV_ADD, 0, 0, &ev, 1, &zero) != 0) e(5);
	/* Data: one event, with the byte count and the user data. */
	if (write(p[1], "abc", 3) != 3) e(6);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 1) e(7);
	if (ev.ident != (uintptr_t)p[0] || ev.filter != EVFILT_READ) e(8);
	if (ev.data != 3 || ev.udata != (void *)0x1234) e(9);
	if (ev.flags & EV_EOF) e(10);
	/* Still there (level-triggered). */
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 1) e(11);
	/* The writer goes: EOF. */
	close(p[1]);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 1) e(12);
	if (!(ev.flags & EV_EOF)) e(13);

	/* Writing end of a pipe. */
	close(p[0]);
	if (pipe(p) != 0) e(14);
	if (kev(kq, p[1], EVFILT_WRITE, EV_ADD, 0, 0, &ev, 1, &zero) != 1)
		e(15);
	if (ev.filter != EVFILT_WRITE || ev.data <= 0) e(16);

	/* Closing a descriptor removes its knotes. */
	close(p[1]);
	if (kev(kq, p[1], EVFILT_WRITE, EV_DELETE, 0, 0, &ev, 1, &zero) != 1)
		e(17);
	if (!(ev.flags & EV_ERROR) || ev.data != EBADF) e(18);	/* as BSD */
	close(p[0]);
	close(kq);
}

static void
test_flags(void)
{
	struct kevent ev[4], ch[3];
	int kq, p[2];

	subtest = 2;
	if ((kq = kqueue1(O_CLOEXEC)) < 0) e(1);
	if (!(fcntl(kq, F_GETFD) & FD_CLOEXEC)) e(2);
	if (pipe(p) != 0) e(3);
	if (write(p[1], "x", 1) != 1) e(4);

	/* EV_ONESHOT: reported once, then gone. */
	if (kev(kq, p[0], EVFILT_READ, EV_ADD | EV_ONESHOT, 0, 0, ev, 1,
	    &zero) != 1) e(5);
	if (kev(kq, 0, -1, 0, 0, 0, ev, 1, &zero) != 0) e(6);

	/* EV_DISABLE, EV_ENABLE, EV_DISPATCH. */
	if (kev(kq, p[0], EVFILT_READ, EV_ADD | EV_DISABLE, 0, 0, ev, 1,
	    &zero) != 0) e(7);
	if (kev(kq, p[0], EVFILT_READ, EV_ENABLE, 0, 0, ev, 1, &zero) != 1)
		e(8);
	if (kev(kq, p[0], EVFILT_READ, EV_ADD | EV_DISPATCH, 0, 0, ev, 1,
	    &zero) != 1) e(9);
	if (kev(kq, 0, -1, 0, 0, 0, ev, 1, &zero) != 0) e(10);
	if (kev(kq, p[0], EVFILT_READ, EV_DELETE, 0, 0, ev, 1, &zero) != 0)
		e(11);

	/* Errors: in the event list if there is room, else the call's. */
	if (kev(kq, 200, EVFILT_READ, EV_ADD, 0, 0, ev, 1, NULL) != 1) e(12);
	if (!(ev[0].flags & EV_ERROR) || ev[0].data != EBADF) e(13);
	if (kev(kq, 200, EVFILT_READ, EV_ADD, 0, 0, ev, 0, NULL) != -1 ||
	    errno != EBADF) e(14);
	if (kev(kq, 1, 99, EV_ADD, 0, 0, ev, 1, NULL) != 1 ||
	    ev[0].data != EINVAL) e(15);
	if (kev(kq, kq, EVFILT_READ, EV_ADD, 0, 0, ev, 1, NULL) != 1 ||
	    ev[0].data != EINVAL) e(16);	/* a kqueue on itself */

	/* EV_RECEIPT: a result for each change, data 0 for success. */
	EV_SET(&ch[0], p[0], EVFILT_READ, EV_ADD | EV_RECEIPT, 0, 0, 0);
	EV_SET(&ch[1], 201, EVFILT_READ, EV_ADD | EV_RECEIPT, 0, 0, 0);
	EV_SET(&ch[2], p[1], EVFILT_WRITE, EV_ADD | EV_RECEIPT, 0, 0, 0);
	if (kevent(kq, ch, 3, ev, 4, &zero) != 3) e(17);
	if (ev[0].data != 0 || ev[1].data != EBADF || ev[2].data != 0) e(18);
	/* Both ready now. */
	if (kev(kq, 0, -1, 0, 0, 0, ev, 4, &zero) != 2) e(19);
	/* With room for one only. */
	if (kev(kq, 0, -1, 0, 0, 0, ev, 1, &zero) != 1) e(20);

	close(p[0]);
	close(p[1]);
	close(kq);
}

static void
test_wait(void)
{
	struct timespec t0, ts;
	struct kevent ev;
	pid_t pid;
	int kq, p[2], s[2], status;

	subtest = 3;
	if ((kq = kqueue()) < 0) e(1);
	if (pipe(p) != 0) e(2);
	if (kev(kq, p[0], EVFILT_READ, EV_ADD, 0, 0, NULL, 0, NULL) != 0) e(3);

	/* Woken by a write from elsewhere. */
	if ((pid = fork()) < 0) e(4);
	if (pid == 0) {
		usleep(200000);
		(void)write(p[1], "y", 1);
		_exit(0);
	}
	clock_gettime(CLOCK_MONOTONIC, &t0);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, NULL) != 1) e(5);
	if (ev.ident != (uintptr_t)p[0]) e(6);
	if (elapsed_ms(&t0) < 100) e(7);
	if (waitpid(pid, &status, 0) != pid) e(8);

	/* A timeout. */
	{
		char c;
		if (read(p[0], &c, 1) != 1) e(9);
	}
	ts.tv_sec = 0;
	ts.tv_nsec = 300000000;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &ts) != 0) e(10);
	if (elapsed_ms(&t0) < 250) e(11);

	/* Sockets, through their driver. */
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, s) != 0) e(12);
	if (kev(kq, s[0], EVFILT_READ, EV_ADD, 0, 0, &ev, 1, &zero) != 0)
		e(13);
	if (write(s[1], "z", 1) != 1) e(14);
	ts.tv_sec = 2;
	ts.tv_nsec = 0;
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &ts) != 1) e(15);
	if (ev.ident != (uintptr_t)s[0]) e(16);

	/* A child cannot use the kqueue it inherits. */
	if ((pid = fork()) < 0) e(17);
	if (pid == 0)
		_exit(kevent(kq, NULL, 0, &ev, 1, &zero) == -1 &&
		    errno == EBADF ? 0 : 1);
	if (waitpid(pid, &status, 0) != pid || status != 0) e(18);

	close(s[0]);
	close(s[1]);
	close(p[0]);
	close(p[1]);
	close(kq);
}

static void
test_timer(void)
{
	struct timespec t0;
	struct kevent ev;
	int kq;

	subtest = 4;
	if ((kq = kqueue()) < 0) e(1);

	/* Periodic, every 50 ms. */
	clock_gettime(CLOCK_MONOTONIC, &t0);
	if (kev(kq, 7, EVFILT_TIMER, EV_ADD, 0, 50, &ev, 1, NULL) != 1) e(2);
	if (ev.ident != 7 || ev.filter != EVFILT_TIMER || ev.data < 1) e(3);
	if (elapsed_ms(&t0) < 40) {
		printf("first expiry after %ld ms\n", elapsed_ms(&t0));
		e(4);
	}
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, NULL) != 1) e(5);
	if (elapsed_ms(&t0) < 90) {
		printf("second expiry after %ld ms\n", elapsed_ms(&t0));
		e(6);
	}
	/* Missed periods are counted. */
	usleep(220000);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 1 || ev.data < 3) e(7);
	if (kev(kq, 7, EVFILT_TIMER, EV_DELETE, 0, 0, &ev, 1, &zero) != 0)
		e(8);

	/* One-shot: once, then gone. */
	if (kev(kq, 8, EVFILT_TIMER, EV_ADD | EV_ONESHOT, 0, 30, &ev, 1,
	    NULL) != 1) e(9);
	if (kev(kq, 8, EVFILT_TIMER, EV_DELETE, 0, 0, &ev, 1, &zero) != 1 ||
	    ev.data != ENOENT) e(10);

	close(kq);
}

static int ukq;

static void *
trigger(void *arg)
{
	struct kevent ch;

	usleep(200000);
	EV_SET(&ch, 9, EVFILT_USER, 0, NOTE_TRIGGER | NOTE_FFOR | 0x5, 0, 0);
	(void)kevent(ukq, &ch, 1, NULL, 0, NULL);
	return NULL;
}

static void
test_user(void)
{
	struct timespec t0;
	struct kevent ev;
	pthread_t t;

	subtest = 5;
	if ((ukq = kqueue()) < 0) e(1);
	if (kev(ukq, 9, EVFILT_USER, EV_ADD | EV_CLEAR, 0, 0, &ev, 1,
	    &zero) != 0) e(2);
	if (kev(ukq, 9, EVFILT_USER, 0, NOTE_TRIGGER | NOTE_FFCOPY | 0x12, 0,
	    &ev, 1, &zero) != 1) e(3);
	if (ev.ident != 9 || ev.fflags != 0x12) e(4);
	/* EV_CLEAR: not again until triggered again. */
	if (kev(ukq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 0) e(5);

	/* Triggered by another thread while waiting. */
	clock_gettime(CLOCK_MONOTONIC, &t0);
	if (pthread_create(&t, NULL, trigger, NULL) != 0) e(6);
	if (kev(ukq, 0, -1, 0, 0, 0, &ev, 1, NULL) != 1) e(7);
	if (ev.ident != 9 || ev.fflags != 0x17) e(8);
	if (elapsed_ms(&t0) < 100) e(9);
	if (pthread_join(t, NULL) != 0) e(10);
	close(ukq);
}

static void
test_file(void)
{
	struct timespec ts;
	struct kevent ev[2];
	pid_t pid;
	char buf[16];
	int kq, fd, wfd, status;

	subtest = 6;
	if ((kq = kqueue()) < 0) e(1);
	if ((fd = open("t130", O_RDWR | O_CREAT | O_TRUNC, 0644)) < 0) e(2);
	if (write(fd, "hello", 5) != 5) e(3);
	if (lseek(fd, 0, SEEK_SET) != 0) e(4);

	/* Readable while not at the end: data is what is left. */
	if (kev(kq, fd, EVFILT_READ, EV_ADD, 0, 0, ev, 1, &zero) != 1) e(5);
	if (ev[0].data != 5) e(6);
	if (read(fd, buf, 5) != 5) e(7);
	if (kev(kq, 0, -1, 0, 0, 0, ev, 1, &zero) != 0) e(8);

	/* Appended to by another process: wakes up the wait, as for tail -f;
	 * also a vnode note.
	 */
	if (kev(kq, fd, EVFILT_VNODE, EV_ADD | EV_CLEAR,
	    NOTE_WRITE | NOTE_EXTEND, 0, ev, 1, &zero) != 0) e(9);
	if ((pid = fork()) < 0) e(10);
	if (pid == 0) {
		usleep(200000);
		if ((wfd = open("t130", O_WRONLY | O_APPEND)) < 0) _exit(1);
		_exit(write(wfd, "world", 5) == 5 ? 0 : 2);
	}
	ts.tv_sec = 5;
	ts.tv_nsec = 0;
	{
		int i, n, got_read = 0, got_vnode = 0, tries;

		/* Both events come, in one call or two. */
		for (tries = 0; tries < 3 && !(got_read && got_vnode);
		    tries++) {
			if ((n = kev(kq, 0, -1, 0, 0, 0, ev, 2, &ts)) < 1)
				e(11);
			for (i = 0; i < n; i++) {
				if (ev[i].filter == EVFILT_READ) {
					if (ev[i].data != 5) e(13);
					got_read = 1;
				} else if (ev[i].filter == EVFILT_VNODE) {
					if (ev[i].fflags !=
					    (NOTE_WRITE | NOTE_EXTEND)) e(14);
					got_vnode = 1;
				} else
					e(15);
			}
		}
		if (!got_read || !got_vnode) e(16);
	}
	if (waitpid(pid, &status, 0) != pid || status != 0) e(12);
	/* The vnode note is cleared once reported. */
	if (kev(kq, fd, EVFILT_READ, EV_DELETE, 0, 0, ev, 1, &zero) != 0)
		e(18);
	if (kev(kq, 0, -1, 0, 0, 0, ev, 1, &zero) != 0) e(19);

	close(fd);
	close(kq);
	(void)unlink("t130");
}

#define ALL_NOTES (NOTE_DELETE | NOTE_WRITE | NOTE_EXTEND | NOTE_ATTRIB | \
	NOTE_LINK | NOTE_RENAME | NOTE_REVOKE)

/* A kqueue watching 'fd' for all the vnode notes. */
static int
watch(int fd)
{
	int kq;

	if ((kq = kqueue()) < 0) e(90);
	if (kev(kq, fd, EVFILT_VNODE, EV_ADD | EV_CLEAR, ALL_NOTES, 0, NULL,
	    0, NULL) != 0) e(91);
	return kq;
}

/* The vnode notes pending on a watch() kqueue (EV_CLEAR: reading clears). */
static int
notes(int kq)
{
	struct kevent ev;
	int n;

	if ((n = kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero)) < 0) e(92);
	if (n == 0)
		return 0;
	if (ev.filter != EVFILT_VNODE) e(93);
	return ev.fflags;
}

static void
test_vnode_notes(void)
{
	struct timeval tv[2];
	int dkq, fkq, xkq, dfd, ffd, xfd, fd;

	subtest = 9;
	/* Watching a directory, and all the notes, as libuv's fs_event does
	 * (only writes to regular files used to be accepted).
	 */
	if (mkdir("d", 0755) != 0) e(1);
	if ((fd = open("d/f", O_RDWR | O_CREAT, 0644)) < 0) e(2);
	close(fd);
	if ((dfd = open("d", O_RDONLY)) < 0) e(3);
	if ((ffd = open("d/f", O_RDONLY)) < 0) e(4);
	dkq = watch(dfd);
	fkq = watch(ffd);
	if (notes(dkq) != 0 || notes(fkq) != 0) e(5);

	/* An entry added: a write to the directory, nothing for the file. */
	if ((fd = open("d/g", O_RDWR | O_CREAT, 0644)) < 0) e(6);
	close(fd);
	if (notes(dkq) != NOTE_WRITE) e(7);
	if (notes(fkq) != 0) e(8);

	/* Attributes. */
	if (chmod("d/f", 0600) != 0) e(9);
	if (notes(fkq) != NOTE_ATTRIB) e(10);
	memset(tv, 0, sizeof(tv));
	if (utimes("d/f", tv) != 0) e(11);
	if (notes(fkq) != NOTE_ATTRIB) e(12);
	if (notes(dkq) != 0) e(13);

	/* Links. */
	if (link("d/f", "d/h") != 0) e(14);
	if (notes(fkq) != NOTE_LINK) e(15);
	if (notes(dkq) != NOTE_WRITE) e(16);
	if (unlink("d/h") != 0) e(17);
	if (notes(fkq) != NOTE_LINK) e(18);	/* not its last link */
	if (notes(dkq) != NOTE_WRITE) e(19);

	/* Renamed. */
	if (rename("d/f", "d/f2") != 0) e(20);
	if (notes(fkq) != NOTE_RENAME) e(21);
	if (notes(dkq) != NOTE_WRITE) e(22);

	/* A subdirectory: also a link count change of the parent. */
	if (mkdir("d/sub", 0755) != 0) e(23);
	if (notes(dkq) != (NOTE_WRITE | NOTE_LINK)) e(24);
	if (rmdir("d/sub") != 0) e(25);
	if (notes(dkq) != (NOTE_WRITE | NOTE_LINK)) e(26);

	/* Replaced by a rename: that was its last link. */
	if (rename("d/g", "d/f2") != 0) e(27);
	if (notes(fkq) != NOTE_DELETE) e(28);
	if (notes(dkq) != NOTE_WRITE) e(29);

	/* Unlinked, its last link. */
	if ((fd = open("d/x", O_RDWR | O_CREAT, 0644)) < 0) e(30);
	close(fd);
	if ((xfd = open("d/x", O_RDONLY)) < 0) e(31);
	xkq = watch(xfd);
	(void)notes(dkq);
	if (unlink("d/x") != 0) e(32);
	if (notes(xkq) != NOTE_DELETE) e(33);
	if (notes(dkq) != NOTE_WRITE) e(34);

	close(xkq);
	close(fkq);
	close(dkq);
	close(xfd);
	close(ffd);
	close(dfd);
	(void)unlink("d/f2");
	(void)rmdir("d");
}

static int ckq;

static void *
closer(void *arg)
{

	usleep(200000);
	close(ckq);
	return NULL;
}

static void
test_close_while_waiting(void)
{
	struct kevent ev;
	pthread_t t;

	subtest = 8;
	/* Another thread closes the kqueue: the wait ends, with EBADF. */
	if ((ckq = kqueue()) < 0) e(1);
	if (pthread_create(&t, NULL, closer, NULL) != 0) e(2);
	if (kev(ckq, 0, -1, 0, 0, 0, &ev, 1, NULL) != -1 || errno != EBADF)
		e(3);
	if (pthread_join(t, NULL) != 0) e(4);
}

static void
on_alarm(int sig)
{
}

static void
test_eintr(void)
{
	struct sigaction sa;
	struct kevent ev;
	int kq, p[2];

	subtest = 7;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_alarm;
	if (sigaction(SIGALRM, &sa, NULL) != 0) e(1);
	if ((kq = kqueue()) < 0) e(2);
	if (pipe(p) != 0) e(3);
	if (kev(kq, p[0], EVFILT_READ, EV_ADD, 0, 0, NULL, 0, NULL) != 0) e(4);
	alarm(1);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, NULL) != -1 || errno != EINTR)
		e(5);
	close(p[0]);
	close(p[1]);
	close(kq);
}

static void
sock_pair(int domain, int fd[2])
{
	struct sockaddr_in sin;
	socklen_t len;
	int l;

	if (domain == AF_UNIX) {
		if (socketpair(AF_UNIX, SOCK_STREAM, 0, fd) != 0) e(1);
		return;
	}
	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	len = sizeof(sin);
	if ((l = socket(AF_INET, SOCK_STREAM, 0)) < 0) e(2);
	if (bind(l, (struct sockaddr *)&sin, sizeof(sin)) != 0) e(3);
	if (listen(l, 1) != 0) e(4);
	if (getsockname(l, (struct sockaddr *)&sin, &len) != 0) e(5);
	if ((fd[0] = socket(AF_INET, SOCK_STREAM, 0)) < 0) e(6);
	if (connect(fd[0], (struct sockaddr *)&sin, sizeof(sin)) != 0) e(7);
	if ((fd[1] = accept(l, NULL, NULL)) < 0) e(8);
	close(l);
}

/* Wait up to a second for one event, as TCP delivers asynchronously. */
static int
kev_wait(int kq, struct kevent *ev)
{
	static const struct timespec sec = { 1, 0 };

	return kev(kq, 0, -1, 0, 0, 0, ev, 1, &sec);
}

static void
test_sock_eof_domain(int domain)
{
	struct kevent ev;
	char buf[4];
	int kq, fd[2], i;

	if ((kq = kqueue()) < 0) e(10);

	/* Data, but the peer may still send more: no EV_EOF. */
	sock_pair(domain, fd);
	if (kev(kq, fd[0], EVFILT_READ, EV_ADD, 0, 0, NULL, 0, NULL) != 0)
		e(11);
	if (write(fd[1], "ab", 2) != 2) e(12);
	if (kev_wait(kq, &ev) != 1) e(13);
	if (ev.filter != EVFILT_READ || (ev.flags & EV_EOF)) e(14);

	/* The peer is done sending: once the data is read, EV_EOF. */
	if (shutdown(fd[1], SHUT_WR) != 0) e(15);
	if (read(fd[0], buf, sizeof(buf)) != 2) e(16);
	if (kev_wait(kq, &ev) != 1) e(17);
	if (ev.filter != EVFILT_READ || !(ev.flags & EV_EOF)) e(18);
	if (read(fd[0], buf, sizeof(buf)) != 0) e(19);
	if (kev(kq, fd[0], EVFILT_READ, EV_DELETE, 0, 0, NULL, 0, NULL) != 0)
		e(20);

	/* Writable; then the peer goes away, and nothing can be sent.  Over
	 * TCP that takes a send, answered by a reset.
	 */
	if (kev(kq, fd[0], EVFILT_WRITE, EV_ADD, 0, 0, &ev, 1, &zero) != 1)
		e(21);
	if (ev.filter != EVFILT_WRITE || (ev.flags & EV_EOF)) e(22);
	close(fd[1]);
	if (domain == AF_INET)
		(void)write(fd[0], "c", 1);
	for (i = 0; i < 50; i++) {
		if (kev_wait(kq, &ev) != 1) e(23);
		if (ev.filter != EVFILT_WRITE) e(24);
		if (ev.flags & EV_EOF)
			break;
		usleep(20000);
	}
	if (i == 50) e(25);
	close(fd[0]);

	/* Our own shutdown for reading is end-of-file too. */
	sock_pair(domain, fd);
	if (kev(kq, fd[0], EVFILT_READ, EV_ADD, 0, 0, &ev, 1, &zero) != 0)
		e(26);
	if (shutdown(fd[0], SHUT_RD) != 0) e(27);
	if (kev_wait(kq, &ev) != 1) e(28);
	if (ev.filter != EVFILT_READ || !(ev.flags & EV_EOF)) e(29);
	close(fd[0]);
	close(fd[1]);
	close(kq);
}

/* Sockets report EV_EOF, as pipes do. */
static void
test_sock_eof(void)
{
	void (*old)(int);

	subtest = 10;
	old = signal(SIGPIPE, SIG_IGN);
	test_sock_eof_domain(AF_UNIX);
	test_sock_eof_domain(AF_INET);
	signal(SIGPIPE, old);
}

/* EV_SET(): each argument evaluated once; udata a pointer or a plain int. */
static void
test_ev_set(void)
{
	static int sentinel;
	struct kevent ch[2], *kp, ev[2];
	int kq, p[2], tag = 7, i, seen;

	subtest = 11;
	kp = ch;
	EV_SET(kp++, 1, EVFILT_READ, EV_ADD, 0, 0, NULL);
	EV_SET(kp++, 2, EVFILT_READ, EV_ADD, 0, 0, tag);
	if (kp != ch + 2) e(200);
	if (ch[0].ident != 1 || ch[1].ident != 2) e(201);
	if (ch[1].udata != (void *)(intptr_t)7) e(202);

	if ((kq = kqueue()) < 0) e(203);
	if (pipe(p) != 0) e(204);
	EV_SET(&ch[0], p[0], EVFILT_READ, EV_ADD, 0, 0, &sentinel);
	EV_SET(&ch[1], p[1], EVFILT_WRITE, EV_ADD, 0, 0, tag);
	if (kevent(kq, ch, 2, NULL, 0, &zero) != 0) e(205);
	if (write(p[1], "x", 1) != 1) e(206);
	if (kevent(kq, NULL, 0, ev, 2, &zero) != 2) e(207);
	for (i = seen = 0; i < 2; i++) {
		if (ev[i].ident == (uintptr_t)p[0]) {
			if (ev[i].udata != &sentinel) e(208);
			seen |= 1;
		} else if (ev[i].ident == (uintptr_t)p[1]) {
			if ((intptr_t)ev[i].udata != tag) e(209);
			seen |= 2;
		}
	}
	if (seen != 3) e(210);
	close(p[0]);
	close(p[1]);
	close(kq);
}

/* Wait at most 'ms' milliseconds for events.  Returns their number, with the
 * first one in 'ev', and the time waited in '*waited'.
 */
static int
wait_ms(int kq, long ms, struct kevent *ev, long *waited)
{
	struct timespec ts, t0;
	int r;

	ts.tv_sec = ms / 1000;
	ts.tv_nsec = (ms % 1000) * 1000000;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	r = kevent(kq, NULL, 0, ev, 1, &ts);
	*waited = elapsed_ms(&t0);
	return r;
}

/* After 'ms' milliseconds, write a byte to 'fd' in a child process. */
static pid_t
later(int fd, long ms)
{
	pid_t pid;

	if ((pid = fork()) == 0) {
		usleep(ms * 1000);
		_exit(write(fd, "L", 1) == 1 ? 0 : 1);
	}
	return pid;
}

static int
reaped(pid_t pid)
{
	int st;

	return waitpid(pid, &st, 0) == pid && WIFEXITED(st) &&
	    WEXITSTATUS(st) == 0;
}

/* EV_CLEAR on EVFILT_READ and EVFILT_WRITE is edge-triggered: an event, once
 * reported, is not reported again until something changes.  It used to be
 * reported as long as the descriptor was ready, so that a socket that stayed
 * writable woke its process up on every call: a busy loop.
 */
static void
test_clear(void)
{
	struct kevent ev;
	char buf[64], path[] = "t130.clear";
	int kq, p[2], s[2], fd, fd2;
	long ms;
	pid_t pid;

	subtest = 12;
	if ((kq = kqueue()) < 0) e(1);

	/* A pipe's reading end. */
	if (pipe(p) != 0) e(2);
	if (write(p[1], "abc", 3) != 3) e(3);
	if (kev(kq, p[0], EVFILT_READ, EV_ADD | EV_CLEAR, 0, 0, &ev, 1,
	    &zero) != 1 || ev.data != 3) e(4);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 0) e(5);	/* no change */
	if (write(p[1], "d", 1) != 1) e(6);			/* more data */
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 1 || ev.data != 4) e(7);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 0) e(8);
	if (read(p[0], buf, 1) != 1) e(9);			/* a read */
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 1 || ev.data != 3) e(10);
	/* A wait is not ended by what was reported already... */
	if (wait_ms(kq, 300, &ev, &ms) != 0 || ms < 250) e(11);
	/* ...but by more data, written while it waits. */
	pid = later(p[1], 100);
	if (wait_ms(kq, 5000, &ev, &ms) != 1 || ev.ident != (uintptr_t)p[0] ||
	    ev.data != 4 || ms > 4000) e(12);
	if (!reaped(pid)) e(13);
	/* Without EV_CLEAR, as before: reported as long as it is ready. */
	if (kev(kq, p[0], EVFILT_READ, EV_ADD, 0, 0, &ev, 1, &zero) != 1)
		e(14);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 1) e(15);
	if (kev(kq, p[0], EVFILT_READ, EV_DELETE, 0, 0, &ev, 1, &zero) != 0)
		e(16);

	/* A pipe's writing end: room, then none reported, then room made. */
	if (kev(kq, p[1], EVFILT_WRITE, EV_ADD | EV_CLEAR, 0, 0, &ev, 1,
	    &zero) != 1) e(17);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 0) e(18);
	if (wait_ms(kq, 200, &ev, &ms) != 0 || ms < 150) e(19);
	if (write(p[1], "e", 1) != 1) e(20);		/* a write */
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 1) e(21);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 0) e(22);
	if (read(p[0], buf, sizeof(buf)) != 5) e(23);	/* room made */
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 1) e(24);
	/* Pipe EOF under EV_CLEAR after data was already reported, plus dup()
	 * interaction (closing a dup'd writer must not trigger EOF, and a
	 * suppressed EV_CLEAR fd must not hide readiness on a dup'd fd).
	 */
	if (kev(kq, p[1], EVFILT_WRITE, EV_DELETE, 0, 0, &ev, 1, &zero) != 0)
		e(51);
	if (write(p[1], "z", 1) != 1) e(52);
	if (kev(kq, p[0], EVFILT_READ, EV_ADD | EV_CLEAR, 0, 0, &ev, 1,
	    &zero) != 1 || ev.data != 1 || (ev.flags & EV_EOF)) e(53);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 0) e(54);
	{
		int rdup = dup(p[0]), wdup = dup(p[1]);

		if (rdup < 0 || wdup < 0) e(56);
		if (kev(kq, rdup, EVFILT_READ, EV_ADD, 0, 0, &ev, 1,
		    &zero) != 1 || ev.ident != (uintptr_t)rdup ||
		    ev.data != 1) e(57);
		close(rdup);
		close(wdup);
		if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 0) e(58);
	}
	close(p[1]);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 1 ||
	    !(ev.flags & EV_EOF) || ev.data != 1) e(55);
	close(p[0]);

	/* Blocked EV_CLEAR wait on an empty pipe sees EV_EOF once on close. */
	if (pipe(p) != 0) e(59);
	if (kev(kq, p[0], EVFILT_READ, EV_ADD | EV_CLEAR, 0, 0, &ev, 1,
	    &zero) != 0) e(60);
	if ((pid = fork()) == 0) {
		close(p[0]);
		usleep(100 * 1000);
		close(p[1]);
		_exit(0);
	}
	close(p[1]);
	if (wait_ms(kq, 5000, &ev, &ms) != 1 || ev.ident != (uintptr_t)p[0] ||
	    !(ev.flags & EV_EOF) || ev.data != 0 || ms > 4000) e(61);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 0) e(62);
	if (!reaped(pid)) e(63);
	close(p[0]);

	/* A socket that stays writable is reported once. */
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, s) != 0) e(25);
	if (kev(kq, s[0], EVFILT_WRITE, EV_ADD | EV_CLEAR, 0, 0, &ev, 1,
	    &zero) != 1) e(26);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 0) e(27);
	if (wait_ms(kq, 200, &ev, &ms) != 0 || ms < 150) e(28);
	if (send(s[0], "f", 1, 0) != 1) e(29);		/* a send */
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 1) e(30);
	if (kev(kq, s[0], EVFILT_WRITE, EV_DELETE, 0, 0, &ev, 1, &zero) != 0)
		e(31);
	/* Its other end: the data, once; emptied; then new data, waited for,
	 * which only the driver's notification can tell.
	 */
	if (kev(kq, s[1], EVFILT_READ, EV_ADD | EV_CLEAR, 0, 0, &ev, 1,
	    &zero) != 1) e(32);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 0) e(33);
	if (recv(s[1], buf, sizeof(buf), 0) != 1) e(34);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 0) e(35);	/* empty */
	pid = later(s[0], 100);
	if (wait_ms(kq, 5000, &ev, &ms) != 1 || ev.ident != (uintptr_t)s[1] ||
	    ms > 4000) e(36);
	if (!reaped(pid)) e(37);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 0) e(38);
	close(s[0]);
	close(s[1]);

	/* A regular file: again after a write to it, from anywhere. */
	if ((fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644)) < 0) e(39);
	if ((fd2 = open(path, O_WRONLY)) < 0) e(40);
	if (write(fd2, "gh", 2) != 2) e(41);
	if (kev(kq, fd, EVFILT_READ, EV_ADD | EV_CLEAR, 0, 0, &ev, 1,
	    &zero) != 1 || ev.data != 2) e(42);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 0) e(43);
	if (write(fd2, "i", 1) != 1) e(44);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 1 || ev.data != 3) e(45);
	if (kev(kq, fd, EVFILT_READ, EV_DELETE, 0, 0, &ev, 1, &zero) != 0)
		e(46);
	if (kev(kq, fd, EVFILT_WRITE, EV_ADD | EV_CLEAR, 0, 0, &ev, 1,
	    &zero) != 1) e(47);
	if (kev(kq, 0, -1, 0, 0, 0, &ev, 1, &zero) != 0) e(48);
	pid = later(fd2, 100);
	if (wait_ms(kq, 5000, &ev, &ms) != 1 || ev.ident != (uintptr_t)fd ||
	    ms > 4000) e(49);
	if (!reaped(pid)) e(50);
	close(fd);
	close(fd2);
	unlink(path);
	close(kq);
}

/* EVFILT_TIMER in seconds, microseconds and nanoseconds, and at an absolute
 * time (NOTE_ABSTIME), as NetBSD 10 has them.
 */
static void
test_timer_units(void)
{
	struct timespec now;
	struct kevent ev;
	int kq;
	long ms;
	int64_t at;

	subtest = 13;
	if ((kq = kqueue()) < 0) e(1);

	if (kev(kq, 1, EVFILT_TIMER, EV_ADD | EV_ONESHOT, NOTE_SECONDS, 1,
	    NULL, 0, NULL) != 0) e(2);
	if (wait_ms(kq, 5000, &ev, &ms) != 1 || ev.ident != 1) e(3);
	if (ms < 900 || ms > 4000) e(4);

	if (kev(kq, 2, EVFILT_TIMER, EV_ADD | EV_ONESHOT, NOTE_USECONDS,
	    150000, NULL, 0, NULL) != 0) e(5);
	if (wait_ms(kq, 5000, &ev, &ms) != 1 || ev.ident != 2) e(6);
	if (ms < 130 || ms > 4000) e(7);

	if (kev(kq, 3, EVFILT_TIMER, EV_ADD | EV_ONESHOT, NOTE_NSECONDS,
	    150000000, NULL, 0, NULL) != 0) e(8);
	if (wait_ms(kq, 5000, &ev, &ms) != 1 || ev.ident != 3) e(9);
	if (ms < 130 || ms > 4000) e(10);

	/* Periodic, in microseconds. */
	if (kev(kq, 4, EVFILT_TIMER, EV_ADD, NOTE_USECONDS, 100000, NULL, 0,
	    NULL) != 0) e(11);
	if (wait_ms(kq, 5000, &ev, &ms) != 1 || ev.ident != 4) e(12);
	if (wait_ms(kq, 5000, &ev, &ms) != 1 || ev.ident != 4) e(13);
	if (kev(kq, 4, EVFILT_TIMER, EV_DELETE, 0, 0, NULL, 0, NULL) != 0)
		e(14);

	/* At a time of day, in milliseconds since the Epoch: once. */
	clock_gettime(CLOCK_REALTIME, &now);
	at = (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000 + 300;
	if (kev(kq, 5, EVFILT_TIMER, EV_ADD, NOTE_ABSTIME, at, NULL, 0,
	    NULL) != 0) e(15);
	if (wait_ms(kq, 5000, &ev, &ms) != 1 || ev.ident != 5) e(16);
	if (ms < 250 || ms > 4000) e(17);
	if (wait_ms(kq, 400, &ev, &ms) != 0) e(18);
	if (kev(kq, 5, EVFILT_TIMER, EV_DELETE, 0, 0, &ev, 1, NULL) != 1 ||
	    ev.data != ENOENT) e(19);			/* gone */
	/* In seconds, and in the past: at once. */
	if (kev(kq, 6, EVFILT_TIMER, EV_ADD, NOTE_ABSTIME | NOTE_SECONDS,
	    (int64_t)now.tv_sec - 10, NULL, 0, NULL) != 0) e(20);
	if (wait_ms(kq, 5000, &ev, &ms) != 1 || ev.ident != 6 || ms > 1000)
		e(21);

	/* Flags it does not know. */
	if (kev(kq, 7, EVFILT_TIMER, EV_ADD, 0x100, 10, &ev, 1, NULL) != 1 ||
	    !(ev.flags & EV_ERROR) || ev.data != EINVAL) e(22);

	/* Huge timeouts must clamp without overflowing set_timer() (which
	 * panics VFS on ticks > TMRDIFF_MAX) or firing immediately.  Use a
	 * NULL timeout so due == kn_expire - now is passed directly to
	 * set_timer(), and wake the wait via a pipe.
	 */
	{
		int p[2];
		pid_t pid;

		if (pipe(p) != 0) e(23);
		if (kev(kq, p[0], EVFILT_READ, EV_ADD, 0, 0, NULL, 0,
		    NULL) != 0) e(24);
		if (kev(kq, 8, EVFILT_TIMER, EV_ADD | EV_ONESHOT, NOTE_SECONDS,
		    INT64_MAX, NULL, 0, NULL) != 0) e(25);
		if (kev(kq, 9, EVFILT_TIMER, EV_ADD,
		    NOTE_ABSTIME | NOTE_SECONDS, INT64_MAX, NULL, 0,
		    NULL) != 0) e(26);
		pid = later(p[1], 50);
		if (kevent(kq, NULL, 0, &ev, 1, NULL) != 1 ||
		    ev.filter != EVFILT_READ ||
		    ev.ident != (uintptr_t)p[0]) e(27);
		if (!reaped(pid)) e(28);
		close(p[0]);
		close(p[1]);
	}
	close(kq);
}

static volatile sig_atomic_t hup_caught;

static void
on_hup(int sig)
{
	hup_caught++;
}

/* Poll for one event: return its number (0 or 1), the event in 'ev'. */
static int
poll1(int kq, struct kevent *ev)
{
	return kevent(kq, NULL, 0, ev, 1, &zero);
}

/* EVFILT_SIGNAL: the times a signal was posted to the process, whether it
 * was caught, ignored or blocked.
 */
static void
test_signal(void)
{
	struct kevent ev;
	sigset_t set, old;
	long waited;
	pid_t pid;
	int kq;

	subtest = 14;

	if ((kq = kqueue()) < 0) e(1);

	/* Not a signal. */
	if (kev(kq, 0, EVFILT_SIGNAL, EV_ADD, 0, 0, NULL, 0, NULL) != -1 ||
	    errno != EINVAL) e(2);
	if (kev(kq, _NSIG, EVFILT_SIGNAL, EV_ADD, 0, 0, NULL, 0, NULL) != -1 ||
	    errno != EINVAL) e(3);

	/* Ignored: counted all the same. */
	signal(SIGUSR1, SIG_IGN);
	if (kev(kq, SIGUSR1, EVFILT_SIGNAL, EV_ADD, 0, 0, NULL, 0,
	    NULL) != 0) e(4);
	if (poll1(kq, &ev) != 0) e(5);
	kill(getpid(), SIGUSR1);
	kill(getpid(), SIGUSR1);
	kill(getpid(), SIGUSR1);
	if (poll1(kq, &ev) != 1) e(6);
	if (ev.ident != SIGUSR1 || ev.filter != EVFILT_SIGNAL ||
	    ev.data != 3 || !(ev.flags & EV_CLEAR) ||
	    ev.udata != (void *)0x1234) e(7);
	if (poll1(kq, &ev) != 0) e(8);		/* cleared */

	/* Blocked: counted when posted, not again when delivered. */
	sigemptyset(&set);
	sigaddset(&set, SIGUSR2);
	if (sigprocmask(SIG_BLOCK, &set, &old) != 0) e(9);
	if (kev(kq, SIGUSR2, EVFILT_SIGNAL, EV_ADD, 0, 0, NULL, 0,
	    NULL) != 0) e(10);
	kill(getpid(), SIGUSR2);
	kill(getpid(), SIGUSR2);
	if (poll1(kq, &ev) != 1) e(11);
	if (ev.ident != SIGUSR2 || ev.data != 2) e(12);
	signal(SIGUSR2, SIG_IGN);
	if (sigprocmask(SIG_SETMASK, &old, NULL) != 0) e(13);
	if (poll1(kq, &ev) != 0) e(14);
	signal(SIGUSR2, SIG_DFL);

	/* Caught: the handler runs, and the event comes too. */
	hup_caught = 0;
	signal(SIGHUP, on_hup);
	if (kev(kq, SIGHUP, EVFILT_SIGNAL, EV_ADD, 0, 0, NULL, 0,
	    NULL) != 0) e(15);
	kill(getpid(), SIGHUP);
	if (hup_caught != 1) e(16);
	if (poll1(kq, &ev) != 1) e(17);
	if (ev.ident != SIGHUP || ev.data != 1) e(18);
	signal(SIGHUP, SIG_DFL);
	if (kev(kq, SIGHUP, EVFILT_SIGNAL, EV_DELETE, 0, 0, NULL, 0,
	    NULL) != 0) e(19);

	/* A signal from elsewhere ends a wait. */
	if ((pid = fork()) == 0) {
		usleep(200000);
		_exit(kill(getppid(), SIGUSR1) == 0 ? 0 : 1);
	}
	if (wait_ms(kq, 5000, &ev, &waited) != 1) e(20);
	if (ev.ident != SIGUSR1 || ev.data != 1) e(21);
	if (waited < 100 || waited > 3000) e(22);
	if (!reaped(pid)) e(23);

	/* A child's signals are its own, and it has none of the parent's
	 * knotes.
	 */
	if ((pid = fork()) == 0) {
		kill(getpid(), SIGUSR1);
		kill(getpid(), SIGUSR1);
		_exit(0);
	}
	if (!reaped(pid)) e(24);
	if (poll1(kq, &ev) != 0) e(25);

	/* Disabled: still counted, reported when enabled. */
	if (kev(kq, SIGUSR1, EVFILT_SIGNAL, EV_DISABLE, 0, 0, NULL, 0,
	    NULL) != 0) e(26);
	kill(getpid(), SIGUSR1);
	if (poll1(kq, &ev) != 0) e(27);
	if (kev(kq, SIGUSR1, EVFILT_SIGNAL, EV_ENABLE, 0, 0, &ev, 1,
	    &zero) != 1) e(28);
	if (ev.ident != SIGUSR1 || ev.data != 1) e(29);

	/* Gone with the kqueue; a new one starts afresh. */
	close(kq);
	kill(getpid(), SIGUSR1);
	if ((kq = kqueue()) < 0) e(30);
	if (kev(kq, SIGUSR1, EVFILT_SIGNAL, EV_ADD, 0, 0, NULL, 0,
	    NULL) != 0) e(31);
	if (poll1(kq, &ev) != 0) e(32);
	kill(getpid(), SIGUSR1);
	if (poll1(kq, &ev) != 1 || ev.data != 1) e(33);
	/* And when the last knote goes, nothing is counted. */
	if (kev(kq, SIGUSR1, EVFILT_SIGNAL, EV_DELETE, 0, 0, NULL, 0,
	    NULL) != 0) e(34);
	kill(getpid(), SIGUSR1);
	if (kev(kq, SIGUSR1, EVFILT_SIGNAL, EV_ADD, 0, 0, NULL, 0,
	    NULL) != 0) e(35);
	if (poll1(kq, &ev) != 0) e(36);
	close(kq);
	signal(SIGUSR1, SIG_DFL);
}

/* Wait up to 5 seconds for an EVFILT_PROC event on 'pid' (any, if -1),
 * gathering the notes of the events on it into '*notes' until one has all
 * of 'want' (or EV_EOF, if 'want' is 0).  Returns whether it came, with the
 * last event in 'ev'.
 */
static int
proc_wait(int kq, pid_t pid, uint32_t want, uint32_t *notes,
	struct kevent *ev)
{
	long waited;
	int n;

	for (n = 0; n < 50; n++) {
		if (wait_ms(kq, 5000, ev, &waited) != 1)
			return 0;
		if (ev->filter != EVFILT_PROC ||
		    (pid != -1 && ev->ident != (uintptr_t)pid))
			continue;
		*notes |= ev->fflags;
		if (want == 0 ? (ev->flags & EV_EOF) != 0 :
		    (*notes & want) == want)
			return 1;
	}
	return 0;
}

/* The exit code in a NOTE_EXIT status, or -1 if killed by a signal. */
static int
ev_exit(const struct kevent *ev)
{
	int st = (int)ev->data;

	return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* The signal that killed it, by a NOTE_EXIT status, or 0. */
static int
ev_termsig(const struct kevent *ev)
{
	int st = (int)ev->data;

	return WIFSIGNALED(st) ? WTERMSIG(st) : 0;
}

/* A child that waits for a byte on 'fd', then does 'what'. */
static pid_t
proc_child(int fd, int what)
{
	pid_t pid, gpid;
	char c;
	int st;

	if ((pid = fork()) != 0)
		return pid;
	if (read(fd, &c, 1) != 1)
		_exit(90);
	switch (what) {
	case 'x':				/* exit */
		_exit(7);
	case 'e':				/* exec */
		execl("/bin/sh", "sh", "-c", "exit 3", (char *)NULL);
		_exit(91);
	case 'f':				/* fork; the child waits too */
		if ((gpid = fork()) == 0) {
			if (read(fd, &c, 1) != 1)
				_exit(92);
			_exit(5);
		}
		if (waitpid(gpid, &st, 0) != gpid || !WIFEXITED(st) ||
		    WEXITSTATUS(st) != 5)
			_exit(93);
		_exit(0);
	default:				/* wait to be killed */
		pause();
		_exit(94);
	}
}

/* EVFILT_PROC: exit, exec, fork and tracking of another process. */
static void
test_proc(void)
{
	struct kevent ev;
	uint32_t notes, gnotes, cnotes;
	pid_t pid, gpid;
	int i, kq, p[2], st, gst, cst;

	subtest = 15;

	if ((kq = kqueue()) < 0) e(1);
	if (pipe(p) != 0) e(2);

	/* No such process (including 64-bit ident whose low 32 bits match). */
	if (kev(kq, 0x7ffffff0, EVFILT_PROC, EV_ADD, NOTE_EXIT, 0, NULL, 0,
	    NULL) != -1 || errno != ESRCH) e(3);
	if (sizeof(uintptr_t) > 4 &&
	    (kev(kq, ((uintptr_t)1 << 32) | (uintptr_t)getpid(), EVFILT_PROC,
	    EV_ADD, NOTE_EXIT, 0, NULL, 0, NULL) != -1 || errno != ESRCH))
		e(50);

	/* Exit: a failed EV_ADD on an exited pid must not drop its pending
	 * NOTE_EXIT; then collect status, EV_EOF, and verify removal.
	 */
	pid = proc_child(p[0], 'x');
	if (kev(kq, pid, EVFILT_PROC, EV_ADD, NOTE_EXIT | NOTE_EXEC, 0,
	    NULL, 0, NULL) != 0) e(4);
	if (poll1(kq, &ev) != 0) e(5);
	if (write(p[1], "x", 1) != 1) e(6);
	if (waitpid(pid, &st, 0) != pid || WEXITSTATUS(st) != 7) e(13);
	if (kev(kq, pid, EVFILT_PROC, EV_ADD, NOTE_EXIT, 0, NULL, 0,
	    NULL) != -1 || errno != ESRCH) e(51);
	notes = 0;
	if (!proc_wait(kq, pid, 0, &notes, &ev)) e(7);
	if (notes != NOTE_EXIT || !(ev.flags & EV_CLEAR)) e(8);
	if (ev_exit(&ev) != 7) e(9);
	if (ev.udata != (void *)0x1234) e(10);
	if (poll1(kq, &ev) != 0) e(11);
	if (kev(kq, pid, EVFILT_PROC, EV_DELETE, 0, 0, NULL, 0,
	    NULL) != -1 || errno != ENOENT) e(12);

	/* Exit without NOTE_EXIT asked for: EV_EOF all the same. */
	pid = proc_child(p[0], 'x');
	if (kev(kq, pid, EVFILT_PROC, EV_ADD, NOTE_FORK, 0, NULL, 0,
	    NULL) != 0) e(14);
	if (write(p[1], "x", 1) != 1) e(15);
	notes = 0;
	if (!proc_wait(kq, pid, 0, &notes, &ev)) e(16);
	if (notes != 0) e(17);
	if (waitpid(pid, &st, 0) != pid || WEXITSTATUS(st) != 7) e(18);

	/* Exec. */
	pid = proc_child(p[0], 'e');
	if (kev(kq, pid, EVFILT_PROC, EV_ADD, NOTE_EXIT | NOTE_EXEC, 0,
	    NULL, 0, NULL) != 0) e(19);
	if (write(p[1], "e", 1) != 1) e(20);
	notes = 0;
	if (!proc_wait(kq, pid, 0, &notes, &ev)) e(21);
	if (notes != (NOTE_EXEC | NOTE_EXIT)) e(22);
	if (ev_exit(&ev) != 3) e(23);
	if (waitpid(pid, &st, 0) != pid || WEXITSTATUS(st) != 3) e(24);

	/* Fork, tracked: the child's own knote, with NOTE_CHILD and the
	 * parent's pid.
	 */
	pid = proc_child(p[0], 'f');
	if (kev(kq, pid, EVFILT_PROC, EV_ADD,
	    NOTE_EXIT | NOTE_FORK | NOTE_TRACK, 0, NULL, 0, NULL) != 0) e(25);
	if (write(p[1], "f", 1) != 1) e(26);
	/* Both events, in either order. */
	gpid = -1;
	notes = 0;
	for (i = 0; i < 4 && (gpid == -1 || !(notes & NOTE_FORK)); i++) {
		long waited;

		if (wait_ms(kq, 5000, &ev, &waited) != 1 ||
		    ev.filter != EVFILT_PROC) e(27);
		if (ev.ident == (uintptr_t)pid) {
			notes |= ev.fflags;
			continue;
		}
		if (!(ev.fflags & NOTE_CHILD)) e(28);
		gpid = (pid_t)ev.ident;
		if (ev.data != pid) e(29);
		if (ev.udata != (void *)0x1234) e(30);
	}
	if (gpid == -1 || !(notes & NOTE_FORK)) e(31);
	if (write(p[1], "g", 1) != 1) e(32);	/* the grandchild exits */
	/* The child exits as soon as its waitpid() returns, so the two exits
	 * come close together and their events may be queued in either
	 * order: take both from one loop, so that neither is skipped while
	 * waiting for the other.
	 */
	gst = cst = -1;
	gnotes = cnotes = 0;
	for (i = 0; i < 50 && (gst == -1 || cst == -1); i++) {
		long waited;

		if (wait_ms(kq, 5000, &ev, &waited) != 1) break;
		if (ev.filter != EVFILT_PROC)
			continue;
		if (ev.ident == (uintptr_t)gpid) {
			gnotes |= ev.fflags;
			if (ev.flags & EV_EOF) {
				if (!(gnotes & NOTE_EXIT)) e(33);
				gst = ev_exit(&ev);
			}
		} else if (ev.ident == (uintptr_t)pid) {
			cnotes |= ev.fflags;
			if (ev.flags & EV_EOF) {
				if (!(cnotes & NOTE_EXIT)) e(35);
				cst = ev_exit(&ev);
			}
		}
	}
	if (gst != 5) e(34);
	if (cst != 0) e(36);
	if (!reaped(pid)) e(37);

	/* Killed: the signal in the status. */
	pid = proc_child(p[0], 'k');
	if (kev(kq, pid, EVFILT_PROC, EV_ADD, NOTE_EXIT, 0, NULL, 0,
	    NULL) != 0) e(38);
	kill(pid, SIGKILL);
	notes = 0;
	if (!proc_wait(kq, pid, 0, &notes, &ev)) e(39);
	if (ev_termsig(&ev) != SIGKILL)
		e(40);
	(void)waitpid(pid, &st, 0);

	/* Not root: only processes of one's own, not set-id. */
	if ((pid = fork()) == 0) {
		int r = 0;

		/* The suite may run us as root or not. */
		if (geteuid() == 0 && setuid(1234) != 0)
			_exit(1);
		if (kev(kq = kqueue(), 1, EVFILT_PROC, EV_ADD, NOTE_EXIT, 0,
		    NULL, 0, NULL) != -1 || errno != EACCES)
			r |= 2;
		if (kev(kq, getpid(), EVFILT_PROC, EV_ADD, NOTE_EXIT, 0,
		    NULL, 0, NULL) != 0)
			r |= 4;
		_exit(r);
	}
	if (waitpid(pid, &st, 0) != pid || !WIFEXITED(st)) e(41);
	if (WEXITSTATUS(st) != 0) e(42 + WEXITSTATUS(st));

	close(p[0]);
	close(p[1]);
	close(kq);
}

int
main(int argc, char **argv)
{

	start(130);

	test_basics();
	test_flags();
	test_wait();
	test_timer();
	test_user();
	test_file();
	test_eintr();
	test_close_while_waiting();
	test_vnode_notes();
	test_sock_eof();
	test_ev_set();
	test_clear();
	test_timer_units();
	test_signal();
	test_proc();

	quit();
	return 0;
}
