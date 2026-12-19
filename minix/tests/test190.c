/* Test 190 - a new thread does not inherit the leader's call in progress.
 *
 * VFS gives a new thread a copy of the process leader's state.  The leader may
 * be inside a call when another thread creates the thread; that call must stay
 * the leader's.  Subtest 1: the leader is suspended reading an empty pipe, and
 * a new thread writes to it.  VFS panicked (the writer looked like a second
 * reader), or, when the writer's slot came after the leader's, the leader woke
 * up fine and the writer's exit dropped VFS's count of suspended processes
 * below zero; after that, no write woke a reader.  So the subtest does it
 * twice: the second read never returns, and an alarm turns that into an
 * error.  Subtest 2: the leader loops in fsync() while new threads call
 * fstatat() (VFS panicked with "process has two calls").  Each subtest runs in
 * a child of its own.
 */
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

#define CREATES	100		/* threads made in subtest 2 */
#define ROUNDS	2		/* pipe reads in subtest 1; see above */
#define TIMEOUT	60		/* seconds a subtest may take */

static int p[2];
static _Atomic int stop;

static void *
writer(void *arg)
{
	struct stat st;

	(void)arg;
	if (stat(".", &st) != 0) e(10);
	if (write(p[1], "x", 1) != 1) e(11);
	if (stat(".", &st) != 0) e(12);
	return NULL;
}

static void *
spawner(void *arg)
{
	pthread_t t;

	(void)arg;
	/* Give the leader time to block in read().  Should it not be there yet,
	 * the subtest still passes; it just tests less. */
	usleep(200000);
	if (pthread_create(&t, NULL, writer, NULL) != 0) e(20);
	else if (pthread_join(t, NULL) != 0) e(21);
	return NULL;
}

static void
t_pipe(void)
{
	pthread_t t;
	char c;
	int i;

	subtest = 1;
	if (pipe(p) != 0) { e(1); return; }
	for (i = 0; i < ROUNDS; i++) {
		/* No thread, no writer: the read would never return. */
		if (pthread_create(&t, NULL, spawner, NULL) != 0) {
			e(2);
			return;
		}
		c = 0;
		if (read(p[0], &c, 1) != 1) e(3);
		if (c != 'x') e(4);
		if (pthread_join(t, NULL) != 0) e(5);
	}
}

static void *
statter(void *arg)
{
	struct stat st;

	(void)arg;
	if (fstatat(AT_FDCWD, ".", &st, 0) != 0) e(30);
	return NULL;
}

static void *
creator(void *arg)
{
	pthread_t t;
	int i;

	(void)arg;
	for (i = 0; i < CREATES; i++) {
		if (pthread_create(&t, NULL, statter, NULL) != 0) {
			e(40);
			break;
		}
		if (pthread_join(t, NULL) != 0) e(41);
	}
	stop = 1;
	return NULL;
}

static void
t_fsync(void)
{
	static char buf[16384];
	pthread_t t;
	int fd, n = 0;

	subtest = 2;
	if ((fd = open("T190.f", O_RDWR | O_CREAT | O_TRUNC, 0600)) < 0) {
		e(50);
		return;
	}
	memset(buf, 'a', sizeof(buf));
	/* No thread, nobody to set stop. */
	if (pthread_create(&t, NULL, creator, NULL) != 0) { e(51); return; }
	while (!stop) {
		if (pwrite(fd, buf, sizeof(buf), (off_t)(n++ % 16) *
		    sizeof(buf)) != sizeof(buf)) e(52);
		if (fsync(fd) != 0) e(53);
	}
	if (pthread_join(t, NULL) != 0) e(54);
	if (close(fd) != 0) e(55);
	if (unlink("T190.f") != 0) e(56);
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

	start(190);
	child(t_pipe);
	child(t_fsync);
	quit();
	return 0;
}
