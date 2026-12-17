/*
 * test186: how many shared POSIX semaphores a process may have.
 *
 * The IPC server held 256 shared semaphores, of which a user other than root
 * could have 64, and 128 named ones, each pinning a descriptor of the server
 * even after sem_unlink().  POSIX wants at least 256 per process
 * (_POSIX_SEM_NSEMS_MAX), and Python's multiprocessing makes a named
 * semaphore for every lock, unlinking it at once.  Now:
 *
 *  1. sysconf(_SC_SEM_NSEMS_MAX) is a real limit of at least 256;
 *  2. a user has that many process-shared unnamed semaphores (sem_init with
 *     pshared), and a user other than root no more;
 *  3. 600 named semaphores, each unlinked once open, all work, the last one
 *     also from a child (its id is past the old 9 bits);
 *  4. 150 named semaphores keep their names at once;
 *  5. a new semaphore of the name of an unlinked one is a new semaphore,
 *     even though its token may have the old token's inode number.
 */
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

#define UNNAMED_MAX	5000	/* more than the server holds */
#define UNLINKED	600
#define LINKED		150

static sem_t *named[UNLINKED];

static void
name(char *buf, size_t sz, const char *what, int i)
{

	snprintf(buf, sz, "/t186.%d.%s.%d", (int)getpid(), what, i);
}

static void
test_sysconf(void)
{
	long n;

	subtest = 1;
	n = sysconf(_SC_SEM_NSEMS_MAX);
	if (n < 256) e(1);
}

static void
test_unnamed(void)
{
	sem_t *sems;
	long limit;
	int i, n;

	subtest = 2;
	limit = sysconf(_SC_SEM_NSEMS_MAX);
	sems = mmap(NULL, UNNAMED_MAX * sizeof(sem_t), PROT_READ | PROT_WRITE,
	    MAP_SHARED | MAP_ANON, -1, 0);
	if (sems == MAP_FAILED) {
		e(1);
		return;
	}
	for (n = 0; n < UNNAMED_MAX; n++)
		if (sem_init(&sems[n], 1, 1) != 0)
			break;
	if (n == UNNAMED_MAX) e(2);		/* the server has no limit? */
	else if (errno != ENOSPC) e(3);
	if (n < 256) e(4);
	if (getuid() != 0 && n != limit) e(5);
	/* All of them work. */
	for (i = 0; i < n; i++)
		if (sem_wait(&sems[i]) != 0 || sem_post(&sems[i]) != 0) {
			e(6);
			break;
		}
	for (i = 0; i < n; i++)
		if (sem_destroy(&sems[i]) != 0) {
			e(7);
			break;
		}
	munmap(sems, UNNAMED_MAX * sizeof(sem_t));
}

static void
test_unlinked(void)
{
	char buf[64];
	pid_t pid;
	int i, n, status, val;

	subtest = 3;
	for (n = 0; n < UNLINKED; n++) {
		name(buf, sizeof(buf), "u", n);
		named[n] = sem_open(buf, O_CREAT | O_EXCL, 0600, 0);
		if (named[n] == SEM_FAILED) {
			e(1);
			break;
		}
		if (sem_unlink(buf) != 0) e(2);
	}
	for (i = 0; i < n; i++) {
		if (sem_post(named[i]) != 0 || sem_getvalue(named[i], &val) != 0
		    || val != 1) {
			e(3);
			break;
		}
	}
	if (n == UNLINKED) {
		/* The last one from a child: it takes the token we put, and
		 * puts two back. */
		if ((pid = fork()) < 0) e(4);
		else if (pid == 0) {
			if (sem_wait(named[n - 1]) != 0 ||
			    sem_post(named[n - 1]) != 0 ||
			    sem_post(named[n - 1]) != 0)
				_exit(1);
			_exit(0);
		} else {
			if (waitpid(pid, &status, 0) != pid ||
			    !WIFEXITED(status) || WEXITSTATUS(status) != 0)
				e(5);
			if (sem_getvalue(named[n - 1], &val) != 0 || val != 2)
				e(6);
		}
	}
	for (i = 0; i < n; i++)
		if (sem_close(named[i]) != 0) {
			e(7);
			break;
		}
}

static void
test_linked(void)
{
	char buf[64];
	int i, n;

	subtest = 4;
	for (n = 0; n < LINKED; n++) {
		name(buf, sizeof(buf), "l", n);
		named[n] = sem_open(buf, O_CREAT | O_EXCL, 0600, 1);
		if (named[n] == SEM_FAILED) {
			e(1);
			break;
		}
	}
	/* Opening one again by its name gives the same semaphore. */
	if (n > 0) {
		sem_t *again;
		int val;

		name(buf, sizeof(buf), "l", 0);
		if ((again = sem_open(buf, 0)) == SEM_FAILED) e(2);
		else {
			if (sem_wait(again) != 0) e(3);
			if (sem_getvalue(named[0], &val) != 0 || val != 0)
				e(4);
			if (sem_post(named[0]) != 0) e(5);
			if (sem_close(again) != 0) e(6);
		}
	}
	for (i = 0; i < n; i++) {
		name(buf, sizeof(buf), "l", i);
		if (sem_close(named[i]) != 0 || sem_unlink(buf) != 0) {
			e(7);
			break;
		}
	}
}

static void
test_reuse(void)
{
	char buf[64];
	sem_t *old, *new;
	int i, val;

	subtest = 5;
	name(buf, sizeof(buf), "r", 0);
	/* Again and again, so that a new token gets an old inode number. */
	for (i = 0; i < 20; i++) {
		if ((old = sem_open(buf, O_CREAT | O_EXCL, 0600, 5)) ==
		    SEM_FAILED) {
			e(1);
			return;
		}
		if (sem_unlink(buf) != 0) e(2);
		if ((new = sem_open(buf, O_CREAT | O_EXCL, 0600, 0)) ==
		    SEM_FAILED) {
			e(3);
			return;
		}
		if (sem_getvalue(new, &val) != 0 || val != 0) e(4);
		if (sem_getvalue(old, &val) != 0 || val != 5) e(5);
		if (sem_unlink(buf) != 0) e(6);
		if (sem_close(old) != 0 || sem_close(new) != 0) e(7);
	}
}

int
main(void)
{

	start(186);
	test_sysconf();
	test_unnamed();
	test_unlinked();
	test_linked();
	test_reuse();
	quit();
	return 0;
}
