/* Test 190 - a new thread does not inherit the leader's call in progress.
 *
 * VFS gives a new thread a copy of the process leader's state.  The leader may
 * be inside a call when another thread creates the thread; that call must stay
 * the leader's.  Subtest 1: the leader is suspended reading an empty pipe, and
 * a new thread writes to it (VFS panicked: the writer looked like a second
 * reader).  Subtest 2: the leader loops in fsync() while new threads call
 * fstatat() (VFS panicked with "process has two calls").  Each subtest runs in
 * a child of its own.
 */
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

#define CREATES	100		/* threads made in subtest 2 */

static int p[2];
static volatile int stop;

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
	char c = 0;

	subtest = 1;
	if (pipe(p) != 0) e(1);
	if (pthread_create(&t, NULL, spawner, NULL) != 0) e(2);
	if (read(p[0], &c, 1) != 1) e(3);
	if (c != 'x') e(4);
	if (pthread_join(t, NULL) != 0) e(5);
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
	if ((fd = open("T190.f", O_RDWR | O_CREAT | O_TRUNC, 0600)) < 0) e(50);
	memset(buf, 'a', sizeof(buf));
	if (pthread_create(&t, NULL, creator, NULL) != 0) e(51);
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
		errct = 0;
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
