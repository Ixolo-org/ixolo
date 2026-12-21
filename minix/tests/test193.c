/* Test 193 - a thread's call returns while another thread keeps forking.
 *
 * The kernel copies the reply of a call into the caller's message buffer,
 * which for a thread is on its stack.  A fork() by another thread makes that
 * page copy-on-write: the copy fails, and the kernel asks VM to make the page
 * writable and tries again.  On one CPU the forking thread often ran again
 * first and forked once more, so the second try failed as well, and the kernel
 * took two failures in a row for a bad buffer: the thread got SIGSEGV, with
 * "WARNING wrong user pointer" in the kernel log, and no handler could run on
 * that page either.  Open POSIX pthread_cond_broadcast/1-2 died this way.
 *
 * Subtest 1: a thread calls getppid() in a loop while the main thread forks.
 * Subtest 2: the thread waits in read() on a pipe, which a child of each fork
 * writes to, so the reply comes while the main thread forks.
 * Subtest 3: a thread waits on a semaphore (as a timer thread does) while the
 * main thread forks, then is woken.
 * Each subtest runs in a child of its own, which must not die of a signal.
 */
#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdlib.h>
#include <unistd.h>

#include "common.h"

#define FORKS	2000		/* forks per subtest */
#define TIMEOUT	120		/* seconds a subtest may take */

static _Atomic int stop;
static _Atomic unsigned long calls;
static int p[2];
static sem_t sem;

static void *
caller(void *arg)
{
	(void)arg;
	while (!stop) {
		(void)getppid();
		calls++;
	}
	return NULL;
}

static void *
reader(void *arg)
{
	char c;

	(void)arg;
	while (read(p[0], &c, 1) == 1 && c != 'q')
		calls++;
	return NULL;
}

static void *
sleeper(void *arg)
{
	(void)arg;
	while (sem_wait(&sem) != 0)
		if (errno != EINTR) {
			e(30);
			break;
		}
	return NULL;
}

/* Fork FORKS short-lived children; 'write_pipe' has each write a byte to p. */
static void
forks(int write_pipe)
{
	int i, st;
	pid_t pid;

	for (i = 0; i < FORKS; i++) {
		if ((pid = fork()) < 0) {
			if (errno == EAGAIN) {	/* process table full: reap */
				while (waitpid(-1, &st, 0) > 0)
					;
				continue;
			}
			e(10);
			break;
		}
		if (pid == 0) {
			if (write_pipe && write(p[1], "x", 1) != 1)
				_exit(1);
			_exit(0);
		}
		if (i % 32 == 31) {
			while (waitpid(-1, &st, WNOHANG) > 0)
				if (!WIFEXITED(st) || WEXITSTATUS(st) != 0)
					e(11);
		}
	}
	while (waitpid(-1, &st, 0) > 0)
		if (!WIFEXITED(st) || WEXITSTATUS(st) != 0)
			e(12);
}

static void
t_calls(void)
{
	pthread_t t;

	subtest = 1;
	if (pthread_create(&t, NULL, caller, NULL) != 0) { e(1); return; }
	forks(0);
	stop = 1;
	if (pthread_join(t, NULL) != 0) e(2);
	if (calls == 0) e(3);
}

static void
t_read(void)
{
	pthread_t t;

	subtest = 2;
	if (pipe(p) != 0) { e(1); return; }
	if (pthread_create(&t, NULL, reader, NULL) != 0) { e(2); return; }
	forks(1);
	if (write(p[1], "q", 1) != 1) e(3);
	if (pthread_join(t, NULL) != 0) e(4);
	if (calls != FORKS) e(5);
}

static void
t_sem(void)
{
	pthread_t t;

	subtest = 3;
	if (sem_init(&sem, 0, 0) != 0) { e(1); return; }
	if (pthread_create(&t, NULL, sleeper, NULL) != 0) { e(2); return; }
	usleep(10000);
	forks(0);
	if (sem_post(&sem) != 0) e(3);
	if (pthread_join(t, NULL) != 0) e(4);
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
	if (!WIFEXITED(status)) e(92);		/* SIGSEGV: the bug */
	else errct += WEXITSTATUS(status);
}

int
main(int argc, char **argv)
{

	start(193);
	child(t_calls);
	child(t_read);
	child(t_sem);
	quit();
	return 0;
}
