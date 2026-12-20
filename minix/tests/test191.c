/* Test 191 - process signals that one other thread takes; nanosleep() just
 * under a second; clock().
 *
 * Subtest 1: the main thread blocks SIGUSR1 and one other thread takes it,
 * while that thread spins, waits on a condition variable or waits on a
 * semaphore.  The main thread sends the process SIGUSR1 again and again, each
 * time as soon as the handler has posted a semaphore, so the next signal
 * often comes while the taker still runs that handler.  No thread takes it
 * then, and it stays pending for the process.  PM handed it on to nobody when
 * the taker returned from the handler: the second signal was never delivered.
 * Subtest 2: the same with the Open POSIX tests' shape (pthread_cond_signal
 * 4-2 and others): a sender thread kills the process each time the handler
 * posts its semaphore; the count must keep going up.
 * Subtest 3: nanosleep() of 999999900 ns rounded up to a million
 * microseconds, which select() refused (EINVAL).
 * Subtest 4: clock() counts in CLOCKS_PER_SEC (a million, XSI) the processor
 * time of all the threads of the process; it counted only user time, in
 * clock ticks, which are not CLOCKS_PER_SEC.
 * Each subtest runs in a child of its own.
 */
#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "common.h"

#define SIGNALS	500		/* signals per mode in subtest 1 */
#define TIMEOUT	60		/* seconds a subtest may take */

enum { SPIN, COND, SEM, SENDER };

static int mode;
static _Atomic int stop;
static _Atomic unsigned long got;
static sem_t hsem, ssem, never;
static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cnd = PTHREAD_COND_INITIALIZER;
static sigset_t usr1;

static void
handler(int sig)
{
	(void)sig;
	got++;
	sem_post(&hsem);
	if (mode == SENDER)
		sem_post(&ssem);
}

static double
now(clockid_t c)
{
	struct timespec ts;

	if (clock_gettime(c, &ts) != 0) e(99);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void *
taker(void *arg)
{
	(void)arg;
	if (pthread_sigmask(SIG_UNBLOCK, &usr1, NULL) != 0) e(10);
	switch (mode) {
	case SPIN:
	case SENDER:
		while (!stop)
			;
		break;
	case COND:
		if (pthread_mutex_lock(&mtx) != 0) e(11);
		while (!stop)
			(void)pthread_cond_wait(&cnd, &mtx);
		if (pthread_mutex_unlock(&mtx) != 0) e(12);
		break;
	case SEM:
		while (!stop)
			(void)sem_wait(&never);
		break;
	}
	return NULL;
}

static void *
sender(void *arg)
{
	(void)arg;
	while (!stop) {
		if (sem_wait(&ssem) != 0) continue;	/* EINTR */
		if (stop) break;
		if (kill(getpid(), SIGUSR1) != 0) e(20);
	}
	return NULL;
}

static void
setup(void)
{
	struct sigaction sa;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = handler;
	if (sigaction(SIGUSR1, &sa, NULL) != 0) e(1);
	sigemptyset(&usr1);
	sigaddset(&usr1, SIGUSR1);
	if (pthread_sigmask(SIG_BLOCK, &usr1, NULL) != 0) e(2);
	if (sem_init(&hsem, 0, 0) != 0) e(3);
	if (sem_init(&ssem, 0, 1) != 0) e(4);
	if (sem_init(&never, 0, 0) != 0) e(5);
}

/* Stop the taker, wherever it waits, and join it. */
static void
end_taker(pthread_t t)
{
	stop = 1;
	if (pthread_mutex_lock(&mtx) != 0) e(30);
	if (pthread_cond_broadcast(&cnd) != 0) e(31);
	if (pthread_mutex_unlock(&mtx) != 0) e(32);
	if (sem_post(&never) != 0) e(33);
	if (pthread_join(t, NULL) != 0) e(34);
}

static void
t_handover(void)
{
	struct timespec dl;
	pthread_t t;
	int i;

	subtest = 1;
	setup();
	for (mode = SPIN; mode <= SEM; mode++) {
		stop = 0;
		got = 0;
		if (pthread_create(&t, NULL, taker, NULL) != 0) { e(40); return; }
		usleep(50000);	/* let it get to where it waits */
		for (i = 0; i < SIGNALS; i++) {
			if (kill(getpid(), SIGUSR1) != 0) e(41);
			if (clock_gettime(CLOCK_REALTIME, &dl) != 0) e(42);
			dl.tv_sec += 5;
			while (sem_timedwait(&hsem, &dl) != 0) {
				if (errno == EINTR)
					continue;
				e(43);	/* not delivered */
				end_taker(t);
				return;
			}
		}
		if (got != SIGNALS) e(44);
		end_taker(t);
	}
}

static void
t_sender(void)
{
	pthread_t t, s;
	unsigned long last = 0;
	double t0, tl;

	subtest = 2;
	setup();
	mode = SENDER;
	if (pthread_create(&t, NULL, taker, NULL) != 0) { e(50); return; }
	if (pthread_create(&s, NULL, sender, NULL) != 0) { e(51); return; }
	t0 = tl = now(CLOCK_MONOTONIC);
	while (now(CLOCK_MONOTONIC) - t0 < 2) {
		usleep(10000);
		if (got != last) {
			last = got;
			tl = now(CLOCK_MONOTONIC);
		} else if (now(CLOCK_MONOTONIC) - tl > 2) {
			e(52);	/* a signal was not delivered */
			break;
		}
	}
	if (got < 100) e(53);
	/* The sender waits for a post that may not come any more. */
	stop = 1;
	if (sem_post(&ssem) != 0) e(54);
	if (pthread_join(s, NULL) != 0) e(55);
	end_taker(t);
}

static void
t_nanosleep(void)
{
	struct timespec rq, rm;
	double t0, slept;

	subtest = 3;
	rq.tv_sec = 0;
	rq.tv_nsec = 999999900;
	t0 = now(CLOCK_MONOTONIC);
	if (nanosleep(&rq, &rm) != 0) e(60);
	slept = now(CLOCK_MONOTONIC) - t0;
	if (slept < 0.9999999) e(61);
	if (slept > 5) e(62);

	rq.tv_nsec = 1000000000;	/* out of range */
	if (nanosleep(&rq, &rm) != -1 || errno != EINVAL) e(63);
}

static void *
burner(void *arg)
{
	double t0;

	(void)arg;
	t0 = now(CLOCK_THREAD_CPUTIME_ID);
	while (now(CLOCK_THREAD_CPUTIME_ID) - t0 < 0.3)
		;
	return NULL;
}

static void
t_clock(void)
{
	pthread_t t;
	clock_t c0, c1;
	double p0, p1, dc, dp;

	subtest = 4;
	if (CLOCKS_PER_SEC != 1000000) e(70);

	/* The main thread burns 0.3 s, then another thread does. */
	c0 = clock();
	p0 = now(CLOCK_PROCESS_CPUTIME_ID);
	if (c0 == (clock_t)-1) e(71);
	burner(NULL);
	if (pthread_create(&t, NULL, burner, NULL) != 0) { e(72); return; }
	if (pthread_join(t, NULL) != 0) e(73);
	c1 = clock();
	p1 = now(CLOCK_PROCESS_CPUTIME_ID);

	dc = (double)(c1 - c0) / CLOCKS_PER_SEC;
	dp = p1 - p0;
	/* Both threads: at least 0.6 s, and what the process clock says. */
	if (dc < 0.55) e(74);
	if (dc > dp + 0.05 || dc < dp - 0.1) e(75);
}

/* Run a subtest in a child, so that its threads do not outlive it. */
static void
child(void (*f)(void))
{
	pid_t pid;
	int status;

	if ((pid = fork()) < 0) { e(90); return; }
	if (pid == 0) {
		/* Too many errors make e() call cleanup(), which is the
		 * parent's job, not the child's. */
		common_test_nr = -1;
		errct = 0;
		alarm(TIMEOUT);		/* SIGALRM kills a child that hangs */
		f();
		exit(errct > 255 ? 255 : errct);	/* the status has 8 bits */
	}
	if (waitpid(pid, &status, 0) != pid) { e(91); return; }
	if (!WIFEXITED(status)) e(92);
	else errct += WEXITSTATUS(status);
}

int
main(int argc, char **argv)
{

	start(191);
	child(t_handover);
	child(t_sender);
	child(t_nanosleep);
	child(t_clock);
	quit();
	return 0;
}
