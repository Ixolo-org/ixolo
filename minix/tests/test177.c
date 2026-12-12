/* Test 177 - mutex and condition variable corner cases.
 *
 * pthread_mutex_timedlock(3) with a bad abs_timeout fails with EINVAL when it
 * would block (and locks a free mutex without looking at it); a zero-filled
 * mutex and condition variable work as statically initialized ones, as with
 * glibc; and a thread cancelled while blocked in pthread_cond_wait(3) on a
 * private or a process-shared condition variable leaves it, with the mutex
 * locked again for its clean-up handlers.  A signal caught by a thread in
 * pthread_join(3) runs its handler then, and the join goes on.  A thread
 * cancelled while blocked in sem_wait(3) or sem_timedwait(3) is cancelled
 * (not returned EINTR), and the semaphore still works after it.  A thread
 * cancelled as its read(2) returns data is either cancelled with the data
 * left unread, or returns it: the cancellation never eats it; the same for
 * readv(2), and for write(2) and writev(2), whose data is either written and
 * returned or not written.  A thread cancelled in pselect(2) or ppoll(2) runs
 * its clean-up handlers with its own signal mask back, not the call's; one
 * cancelled in sigwait(3) is cancelled (not left waiting).  sem_wait(3) and
 * sem_timedwait(3) on process-shared and named semaphores are cancellation
 * points as well, and all of them act upon a cancellation pending on entry
 * even when the semaphore could be taken, leaving it as it was.
 */
#include <sys/types.h>
#include <sys/select.h>
#include <sys/uio.h>
#include <poll.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "common.h"

int max_error = 4;

static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
static int ret;

static void *
relock(void *arg)
{
	struct timespec *ts = arg;

	if (pthread_mutex_lock(&mtx) != 0) e(1);
	ret = pthread_mutex_timedlock(&mtx, ts);	/* would deadlock */
	if (pthread_mutex_unlock(&mtx) != 0) e(2);
	return NULL;
}

/* A bad abs_timeout: EINVAL only once the mutex is not free. */
static void
test177a(void)
{
	struct timespec ts;
	pthread_t t;
	long bad[2] = { -1, 1000000000L };
	int i;

	subtest = 1;

	for (i = 0; i < 2; i++) {
		if (clock_gettime(CLOCK_REALTIME, &ts) != 0) e(3);
		ts.tv_sec += 3;
		ts.tv_nsec = bad[i];

		/* Free: locked, the timeout not looked at. */
		if (pthread_mutex_timedlock(&mtx, &ts) != 0) e(4);
		if (pthread_mutex_unlock(&mtx) != 0) e(5);

		/* Held: EINVAL, at once. */
		ret = -1;
		if (pthread_create(&t, NULL, relock, &ts) != 0) e(6);
		if (pthread_join(t, NULL) != 0) e(7);
		if (ret != EINVAL) e(8);
	}
}

static struct {
	pthread_mutex_t m;
	pthread_cond_t c;
	int flag;
} *z;

static void *
zsignal(void *arg)
{
	(void)arg;

	if (pthread_mutex_lock(&z->m) != 0) e(10);
	z->flag = 1;
	if (pthread_cond_signal(&z->c) != 0) e(11);
	if (pthread_mutex_unlock(&z->m) != 0) e(12);
	return NULL;
}

/* Zero-filled objects are statically initialized ones. */
static void
test177b(void)
{
	struct timespec ts;
	pthread_t t;

	subtest = 2;

	if ((z = calloc(1, sizeof(*z))) == NULL) e(13);

	if (pthread_mutex_trylock(&z->m) != 0) e(14);
	if (pthread_mutex_unlock(&z->m) != 0) e(15);
	if (pthread_cond_broadcast(&z->c) != 0) e(16);

	/* A timed wait times out... */
	if (pthread_mutex_lock(&z->m) != 0) e(17);
	if (clock_gettime(CLOCK_REALTIME, &ts) != 0) e(18);
	ts.tv_nsec += 50000000;
	if (ts.tv_nsec >= 1000000000) {
		ts.tv_sec++;
		ts.tv_nsec -= 1000000000;
	}
	if (pthread_cond_timedwait(&z->c, &z->m, &ts) != ETIMEDOUT) e(19);

	/* ...and a wait is woken. */
	if (pthread_create(&t, NULL, zsignal, NULL) != 0) e(20);
	while (!z->flag)
		if (pthread_cond_wait(&z->c, &z->m) != 0) e(21);
	if (pthread_mutex_unlock(&z->m) != 0) e(22);
	if (pthread_join(t, NULL) != 0) e(23);

	if (pthread_cond_destroy(&z->c) != 0) e(24);
	if (pthread_mutex_destroy(&z->m) != 0) e(25);
	free(z);

	/* A destroyed mutex is not taken for a zero-filled one. */
	{
		pthread_mutex_t m;

		if (pthread_mutex_init(&m, NULL) != 0) e(26);
		if (pthread_mutex_destroy(&m) != 0) e(27);
		if (pthread_mutex_lock(&m) != EINVAL) e(28);
	}

	/* Untouched zero-filled objects can be destroyed directly, and
	 * unlocking an untouched zero-filled mutex fails with EPERM. */
	if ((z = calloc(1, sizeof(*z))) == NULL) e(29);
	if (pthread_mutex_unlock(&z->m) != EPERM) e(60);
	if (pthread_cond_destroy(&z->c) != 0) e(61);
	if (pthread_cond_destroy(&z->c) != EINVAL) e(62);
	if (pthread_mutex_destroy(&z->m) != 0) e(63);
	if (pthread_mutex_destroy(&z->m) != EINVAL) e(64);
	free(z);
}

static pthread_mutex_t cm;
static pthread_cond_t cc;
static volatile int waiting, cleaned, cond_flag;

static void
cancel_cleanup(void *arg)
{
	(void)arg;

	/* The mutex is ours again: an error-checking one says so. */
	if (pthread_mutex_unlock(&cm) != 0) e(30);
	cleaned = 1;
}

static void *
waiter(void *arg)
{
	(void)arg;

	if (pthread_mutex_lock(&cm) != 0) e(31);
	pthread_cleanup_push(cancel_cleanup, NULL);
	waiting++;
	while (!cond_flag)
		(void)pthread_cond_wait(&cc, &cm);
	pthread_cleanup_pop(0);
	if (pthread_mutex_unlock(&cm) != 0) e(65);
	return NULL;
}

static void
timeout(int sig)
{
	(void)sig;

	e(32);					/* the cancel did not get there */
	quit();
}

/* Cancel a thread blocked in pthread_cond_wait(). */
static void
cancel_wait(int pshared)
{
	pthread_mutexattr_t ma;
	pthread_condattr_t ca;
	pthread_t t, t2;
	struct timespec bad_ts;
	void *rv;

	if (pthread_mutexattr_init(&ma) != 0) e(33);
	if (pthread_mutexattr_settype(&ma, PTHREAD_MUTEX_ERRORCHECK) != 0)
		e(34);
	if (pthread_condattr_init(&ca) != 0) e(35);
	if (pshared &&
	    (pthread_mutexattr_setpshared(&ma, PTHREAD_PROCESS_SHARED) != 0 ||
	    pthread_condattr_setpshared(&ca, PTHREAD_PROCESS_SHARED) != 0))
		e(36);
	if (pthread_mutex_init(&cm, &ma) != 0) e(37);
	if (pthread_cond_init(&cc, &ca) != 0) e(38);

	/* Invalid abstime in pthread_cond_timedwait(): EINVAL without
	 * releasing the mutex. */
	if (pthread_mutex_lock(&cm) != 0) e(66);
	bad_ts.tv_sec = 0;
	bad_ts.tv_nsec = -1;
	if (pthread_cond_timedwait(&cc, &cm, &bad_ts) != EINVAL) e(67);
	/* Before the epoch: not invalid, gone by; the mutex locked again. */
	bad_ts.tv_sec = -1;
	bad_ts.tv_nsec = 0;
	if (pthread_cond_timedwait(&cc, &cm, &bad_ts) != ETIMEDOUT) e(82);
	if (pthread_mutex_unlock(&cm) != 0) e(68);

	waiting = cleaned = cond_flag = 0;
	if (pthread_create(&t, NULL, waiter, NULL) != 0) e(39);
	while (waiting < 1)
		usleep(1000);
	/* It has the mutex until it waits. */
	if (pthread_mutex_lock(&cm) != 0) e(40);
	if (pthread_mutex_unlock(&cm) != 0) e(41);
	usleep(50000);

	signal(SIGALRM, timeout);
	alarm(10);
	if (pthread_cancel(t) != 0) e(42);
	if (pthread_join(t, &rv) != 0) e(43);
	alarm(0);
	if (rv != PTHREAD_CANCELED) e(44);
	if (!cleaned) e(45);

	/* Cancelling one of two waiters concurrently with pthread_cond_signal()
	 * must not consume the signal meant for the surviving waiter. */
	{
		pthread_t victim, survivor;

		waiting = cleaned = cond_flag = 0;
		if (pthread_create(&t, NULL, waiter, NULL) != 0) e(69);
		while (waiting < 1)
			usleep(1000);
		if (pthread_mutex_lock(&cm) != 0) e(70);
		if (pthread_mutex_unlock(&cm) != 0) e(71);
		usleep(10000);

		if (pthread_create(&t2, NULL, waiter, NULL) != 0) e(72);
		while (waiting < 2)
			usleep(1000);
		if (pthread_mutex_lock(&cm) != 0) e(73);
		usleep(20000);

		cond_flag = 1;
		if (pthread_cond_signal(&cc) != 0) e(74);
		usleep(20000);
		/* Cancel the waiter that pthread_cond_signal() woke (FIFO for
		 * pshared, LIFO for private) while it is blocked re-locking cm,
		 * so it must forward the signal to the surviving waiter. */
		victim = pshared ? t : t2;
		survivor = pshared ? t2 : t;
		if (pthread_cancel(victim) != 0) e(75);
		if (pthread_mutex_unlock(&cm) != 0) e(76);
		alarm(10);
		if (pthread_join(victim, &rv) != 0) e(77);
		if (rv != PTHREAD_CANCELED) e(78);
		if (pthread_join(survivor, &rv) != 0) e(79);
		if (rv != NULL) e(80);
		alarm(0);
		if (!cleaned) e(81);
	}

	if (pthread_cond_destroy(&cc) != 0) e(46);
	if (pthread_mutex_destroy(&cm) != 0) e(47);
}

static void
test177c(void)
{
	subtest = 3;
	cancel_wait(0);
}

static void
test177d(void)
{
	subtest = 4;
	cancel_wait(1);
}

static int pfd[2];
static volatile int caught;

static void *
blocked(void *arg)
{
	char c;

	(void)arg;

	if (read(pfd[0], &c, 1) != 1) e(50);
	return NULL;
}

static void
release(int sig)
{
	(void)sig;

	caught = 1;
	(void)write(pfd[1], "x", 1);
}

/* A signal handler runs while the thread is in pthread_join(); here it is
 * the one that lets the joined thread end. */
static void
test177e(void)
{
	struct sigaction sa;
	sigset_t set;
	pthread_t t;

	subtest = 5;

	if (pipe(pfd) != 0) e(51);
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = release;
	if (sigaction(SIGALRM, &sa, NULL) != 0) e(52);
	caught = 0;
	/* Only the main thread may take it: the new one starts with it
	 * blocked. */
	sigemptyset(&set);
	sigaddset(&set, SIGALRM);
	if (pthread_sigmask(SIG_BLOCK, &set, NULL) != 0) e(53);
	if (pthread_create(&t, NULL, blocked, NULL) != 0) e(54);
	if (pthread_sigmask(SIG_UNBLOCK, &set, NULL) != 0) e(57);
	alarm(1);
	if (pthread_join(t, NULL) != 0) e(55);	/* never EINTR */
	if (!caught) e(56);
	close(pfd[0]);
	close(pfd[1]);
}

static sem_t sm;
static volatile int sem_started;

static void *
sem_waiter(void *arg)
{
	struct timespec ts;

	sem_started = 1;
	if (arg == NULL) {
		(void)sem_wait(&sm);
	} else {
		if (clock_gettime(CLOCK_REALTIME, &ts) != 0) e(83);
		ts.tv_sec += 60;
		(void)sem_timedwait(&sm, &ts);
	}
	return NULL;			/* not cancelled */
}

/* Cancel a thread blocked in sem_wait() and sem_timedwait(). */
static void
test177f(void)
{
	pthread_t t;
	void *rv;
	int i;

	subtest = 6;

	if (sem_init(&sm, 0, 0) != 0) e(84);
	for (i = 0; i < 2; i++) {
		sem_started = 0;
		if (pthread_create(&t, NULL, sem_waiter,
		    i ? (void *)&sm : NULL) != 0) e(85);
		while (!sem_started)
			usleep(1000);
		usleep(50000);
		signal(SIGALRM, timeout);
		alarm(10);
		if (pthread_cancel(t) != 0) e(86);
		if (pthread_join(t, &rv) != 0) e(87);
		if (rv != PTHREAD_CANCELED) e(88);
		/* Not left locked, nor counted as waiting. */
		if (sem_post(&sm) != 0) e(89);
		if (sem_trywait(&sm) != 0) e(90);
		alarm(0);
	}
	if (sem_destroy(&sm) != 0) e(91);
}

static int cpipe[2];

static void *
reader(void *arg)
{
	char c;
	ssize_t n;

	n = read(cpipe[0], &c, 1);
	/* Not 1: that is PTHREAD_CANCELED. */
	return (void *)(intptr_t)(n == 1 ? 10 : 11);
}

/*
 * A cancellation that comes while read(2) is returning a byte: either the
 * thread is cancelled and the byte is still in the pipe, or the read has it
 * and returns.  Never both gone, as when the cancellation was acted upon
 * after the read had taken the byte.
 */
static void
test177g(void)
{
	pthread_t t;
	void *rv;
	char c;
	int i, got, cancelled, left;

	subtest = 7;

	got = cancelled = 0;
	for (i = 0; i < 300; i++) {
		if (pipe(cpipe) != 0) { e(1); break; }
		if (pthread_create(&t, NULL, reader, NULL) != 0) e(2);
		/* Into its read, mostly; sometimes still on the way. */
		if (i % 3 != 0)
			usleep(1000 * (i % 5));
		if (write(cpipe[1], "x", 1) != 1) e(3);
		if (pthread_cancel(t) != 0) e(4);
		if (pthread_join(t, &rv) != 0) e(5);
		if (fcntl(cpipe[0], F_SETFL, O_NONBLOCK) != 0) e(6);
		left = (read(cpipe[0], &c, 1) == 1);
		if (rv == PTHREAD_CANCELED) {
			cancelled++;
			if (!left) e(7);	/* the byte is lost */
		} else if (rv == (void *)10) {
			got++;
			if (left) e(8);		/* read twice? */
		} else
			e(9);
		close(cpipe[0]);
		close(cpipe[1]);
	}
	if (got + cancelled != 300) e(10);
}

/* readv(2) as read(2) above, through libc's buffer. */
static void *
vreader(void *arg)
{
	struct iovec iov;
	char c;
	ssize_t n;

	(void)arg;
	iov.iov_base = &c;
	iov.iov_len = 1;
	n = readv(cpipe[0], &iov, 1);
	return (void *)(intptr_t)(n == 1 ? 10 : 11);
}

/* write(2) or writev(2) of one byte to an empty pipe, which takes it at once:
 * either written and returned, or cancelled before, and not written. */
static void *
writer(void *arg)
{
	struct iovec iov;
	ssize_t n;

	if (arg == NULL)
		n = write(cpipe[1], "x", 1);
	else {
		iov.iov_base = "x";
		iov.iov_len = 1;
		n = writev(cpipe[1], &iov, 1);
	}
	return (void *)(intptr_t)(n == 1 ? 10 : 11);
}

static void
cancel_race(int kind)
{
	pthread_t t;
	void *rv;
	char c;
	int i, got, cancelled, left;

	got = cancelled = 0;
	for (i = 0; i < 200; i++) {
		if (pipe(cpipe) != 0) { e(1); break; }
		if (pthread_create(&t, NULL, kind == 0 ? vreader : writer,
		    kind == 2 ? (void *)&t : NULL) != 0) e(2);
		if (i % 3 != 0)
			usleep(1000 * (i % 5));
		if (kind == 0 && write(cpipe[1], "x", 1) != 1) e(3);
		if (pthread_cancel(t) != 0) e(4);
		if (pthread_join(t, &rv) != 0) e(5);
		if (fcntl(cpipe[0], F_SETFL, O_NONBLOCK) != 0) e(6);
		left = (read(cpipe[0], &c, 1) == 1);
		if (rv == PTHREAD_CANCELED) {
			cancelled++;
			/* readv: the byte still there; write: not written */
			if (left != (kind == 0)) e(7);
		} else if (rv == (void *)10) {
			got++;
			if (left != (kind != 0)) e(8);
		} else
			e(9);
		close(cpipe[0]);
		close(cpipe[1]);
	}
	if (got + cancelled != 200) e(10);
}

/* readv(), write() and writev() under a cancellation, as read() above. */
static void
test177h(void)
{
	int kind;

	subtest = 8;
	for (kind = 0; kind < 3; kind++)
		cancel_race(kind);
}

static volatile int mask_started, mask_cleaned, mask_restored;

static void
mask_cleanup(void *arg)
{
	sigset_t cur;

	(void)arg;
	if (pthread_sigmask(SIG_BLOCK, NULL, &cur) == 0 &&
	    !sigismember(&cur, SIGUSR2) && sigismember(&cur, SIGUSR1))
		mask_restored = 1;
	mask_cleaned = 1;
}

/* Blocks SIGUSR1, then waits in pselect() or ppoll() with SIGUSR2 blocked
 * instead. */
static void *
mask_waiter(void *arg)
{
	struct pollfd pfd;
	sigset_t own, during;
	fd_set rfds;

	sigemptyset(&own);
	sigaddset(&own, SIGUSR1);
	if (pthread_sigmask(SIG_SETMASK, &own, NULL) != 0) e(20);
	sigemptyset(&during);
	sigaddset(&during, SIGUSR2);
	pthread_cleanup_push(mask_cleanup, NULL);
	mask_started = 1;
	if (arg == NULL) {
		FD_ZERO(&rfds);
		FD_SET(cpipe[0], &rfds);
		(void)pselect(cpipe[0] + 1, &rfds, NULL, NULL, NULL, &during);
	} else {
		pfd.fd = cpipe[0];
		pfd.events = POLLIN;
		(void)ppoll(&pfd, 1, NULL, &during);
	}
	pthread_cleanup_pop(0);
	return NULL;			/* not cancelled */
}

/* A thread cancelled in pselect() or ppoll() has its signal mask back. */
static void
test177i(void)
{
	pthread_t t;
	void *rv;
	int i;

	subtest = 9;
	for (i = 0; i < 2; i++) {
		if (pipe(cpipe) != 0) e(21);
		mask_started = mask_cleaned = mask_restored = 0;
		if (pthread_create(&t, NULL, mask_waiter,
		    i ? (void *)&t : NULL) != 0) e(22);
		while (!mask_started)
			usleep(1000);
		usleep(50000);
		signal(SIGALRM, timeout);
		alarm(10);
		if (pthread_cancel(t) != 0) e(23);
		if (pthread_join(t, &rv) != 0) e(24);
		alarm(0);
		if (rv != PTHREAD_CANCELED) e(25);
		if (!mask_cleaned) e(26);
		if (!mask_restored) e(27);
		close(cpipe[0]);
		close(cpipe[1]);
	}
}

static volatile int sw_started;

static void
sw_caught(int sig)
{
	(void)sig;
}

static void *
sw_waiter(void *arg)
{
	sigset_t set;
	int sig;

	(void)arg;
	sigemptyset(&set);
	sigaddset(&set, SIGUSR2);
	if (pthread_sigmask(SIG_BLOCK, &set, NULL) != 0) e(30);
	sw_started = 1;
	(void)sigwait(&set, &sig);
	return NULL;			/* not cancelled */
}

/* A thread in sigwait() is cancelled; a signal caught meanwhile does not end
 * the wait. */
static void
test177j(void)
{
	struct sigaction sa;
	pthread_t t;
	void *rv;

	subtest = 10;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = sw_caught;
	if (sigaction(SIGUSR1, &sa, NULL) != 0) e(31);
	sw_started = 0;
	if (pthread_create(&t, NULL, sw_waiter, NULL) != 0) e(32);
	while (!sw_started)
		usleep(1000);
	usleep(50000);
	if (pthread_kill(t, SIGUSR1) != 0) e(33);
	usleep(50000);
	signal(SIGALRM, timeout);
	alarm(10);
	if (pthread_cancel(t) != 0) e(34);
	if (pthread_join(t, &rv) != 0) e(35);
	alarm(0);
	if (rv != PTHREAD_CANCELED) e(36);
	signal(SIGUSR1, SIG_DFL);
}

static sem_t *csem;
static volatile int csem_started;

static void *
csem_waiter(void *arg)
{
	struct timespec ts;

	csem_started = 1;
	if (arg == NULL) {
		(void)sem_wait(csem);
	} else {
		if (clock_gettime(CLOCK_REALTIME, &ts) != 0) e(40);
		ts.tv_sec += 60;
		(void)sem_timedwait(csem, &ts);
	}
	return NULL;			/* not cancelled */
}

/* With a cancellation pending, the semaphore up: not taken. */
static void *
csem_pending(void *arg)
{
	int old;

	if (pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &old) != 0) e(41);
	csem_started = 1;
	while (csem_started != 2)
		usleep(1000);
	if (pthread_setcancelstate(PTHREAD_CANCEL_ENABLE, &old) != 0) e(42);
	if (arg == NULL)
		(void)sem_wait(csem);
	else {
		struct timespec ts;

		if (clock_gettime(CLOCK_REALTIME, &ts) != 0) e(43);
		ts.tv_sec += 60;
		(void)sem_timedwait(csem, &ts);
	}
	return NULL;			/* not cancelled */
}

static void *
csem_racer(void *arg)
{

	csem_started = 1;
	if (sem_wait(csem) == 0)
		return (void *)10;	/* took the post */
	return (void *)11;		/* failed, not cancelled */
}

/*
 * A post and a cancel at about the same time, without waiting for the
 * waiter to block: the waiter either takes the post or is cancelled, and the
 * post is not lost when it is.  A cancel signal that comes before the IPC
 * server hears of the process (PM's events) would leave it blocked.
 */
static void
csem_race(void)
{
	pthread_t t;
	void *rv;
	int i, j;

	signal(SIGALRM, timeout);
	for (i = 0; i < 200; i++) {
		csem_started = 0;
		if (pthread_create(&t, NULL, csem_racer, NULL) != 0) e(70);
		for (j = i % 5; j > 0; j--)
			sched_yield();
		alarm(10);
		if (i & 1) {
			if (pthread_cancel(t) != 0) e(71);
			if (sem_post(csem) != 0) e(72);
		} else {
			if (sem_post(csem) != 0) e(72);
			if (pthread_cancel(t) != 0) e(71);
		}
		if (pthread_join(t, &rv) != 0) e(73);
		alarm(0);
		if (rv == PTHREAD_CANCELED) {
			if (sem_trywait(csem) != 0) e(74);	/* lost */
		} else if (rv == (void *)10) {
			if (sem_trywait(csem) != -1 || errno != EAGAIN)
				e(75);
		} else
			e(76);
	}
}

static void
csem_check(void)
{
	pthread_t t;
	void *rv;
	int i, v;

	for (i = 0; i < 2; i++) {
		/* Blocked in it. */
		csem_started = 0;
		if (pthread_create(&t, NULL, csem_waiter,
		    i ? (void *)&t : NULL) != 0) e(44);
		while (!csem_started)
			usleep(1000);
		usleep(50000);
		signal(SIGALRM, timeout);
		alarm(10);
		if (pthread_cancel(t) != 0) e(45);
		if (pthread_join(t, &rv) != 0) e(46);
		alarm(0);
		if (rv != PTHREAD_CANCELED) e(47);
		if (sem_post(csem) != 0) e(48);
		if (sem_trywait(csem) != 0) e(49);

		/* Pending on entry, with the semaphore up. */
		csem_started = 0;
		if (pthread_create(&t, NULL, csem_pending,
		    i ? (void *)&t : NULL) != 0) e(50);
		while (!csem_started)
			usleep(1000);
		if (pthread_cancel(t) != 0) e(51);
		if (sem_post(csem) != 0) e(52);
		csem_started = 2;
		alarm(10);
		if (pthread_join(t, &rv) != 0) e(53);
		alarm(0);
		if (rv != PTHREAD_CANCELED) e(54);
		if (sem_getvalue(csem, &v) != 0 || v != 1) e(55);
		if (sem_trywait(csem) != 0) e(56);
	}
	csem_race();
}

/* sem_wait() and sem_timedwait() are cancellation points on private,
 * process-shared and named semaphores. */
static void
test177k(void)
{
	static sem_t ps;
	char name[32];

	subtest = 11;
	csem = &ps;
	if (sem_init(&ps, 0, 0) != 0) e(60);
	csem_check();
	if (sem_destroy(&ps) != 0) e(61);

	if (sem_init(&ps, 1, 0) != 0) e(62);
	csem_check();
	if (sem_destroy(&ps) != 0) e(63);

	snprintf(name, sizeof(name), "/t177_%d", (int)getpid());
	(void)sem_unlink(name);
	if ((csem = sem_open(name, O_CREAT | O_EXCL, 0600, 0)) == SEM_FAILED)
		e(64);
	else {
		csem_check();
		if (sem_close(csem) != 0) e(65);
		if (sem_unlink(name) != 0) e(66);
	}
}

int
main(int argc, char **argv)
{
	start(177);

	test177a();
	test177b();
	test177c();
	test177d();
	test177e();
	test177f();
	test177g();
	test177h();
	test177i();
	test177j();
	test177k();

	quit();
	return 0;
}
