/* Test 189 - user and group ids are the same in every thread.
 *
 * The ids belong to the process: when one thread changes them, the others
 * must see the change, both in PM (getuid() and friends) and in VFS (which
 * decides who may open a file).  Each subtest runs in a child of its own,
 * which starts as root with every id 0, and has a second thread that waits
 * for the main thread to tell it what to check.  The test is setuid root.
 */
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>

#include "common.h"

#define A	1234
#define G	4321		/* a group neither root nor A is in */
#define FILE_U	"T189.u"	/* root's, mode 0600 */
#define FILE_G	"T189.g"	/* root's, group G, mode 0040 */

static int cmd[2], ack[2];	/* main thread -> other thread, and back */

/* What the other thread checks, on a word from the main thread. */
enum { CHK_UID_A, CHK_UID_0, CHK_GROUPS_G, CHK_DROP, CHK_QUIT };

static int
can_open(const char *path)
{
	int fd;

	if ((fd = open(path, O_RDONLY)) < 0) {
		if (errno != EACCES) e(80);
		return 0;
	}
	close(fd);
	return 1;
}

static void *
other(void *arg)
{
	gid_t groups[4];
	uid_t r, ef, s;
	int c, ok;

	(void)arg;
	for (;;) {
		if (read(cmd[0], &c, sizeof(c)) != sizeof(c)) e(50);
		ok = 1;
		switch (c) {
		case CHK_UID_A:
			/* The main thread made the effective uid A. */
			if (geteuid() != A) ok = 0;
			if (getresuid(&r, &ef, &s) != 0 || r != 0 || ef != A ||
			    s != 0) ok = 0;
			if (can_open(FILE_U)) ok = 0;
			break;
		case CHK_UID_0:
			if (geteuid() != 0) ok = 0;
			if (!can_open(FILE_U)) ok = 0;
			break;
		case CHK_GROUPS_G:
			/* Effective uid A, and G a supplementary group. */
			if (getgroups(4, groups) != 1 || groups[0] != G) ok = 0;
			if (!can_open(FILE_G)) ok = 0;
			if (can_open(FILE_U)) ok = 0;
			break;
		case CHK_DROP:
			/* This thread gives up root for the whole process. */
			if (setresuid(A, A, A) != 0) ok = 0;
			break;
		case CHK_QUIT:
			return NULL;
		}
		if (write(ack[1], &ok, sizeof(ok)) != sizeof(ok)) e(51);
	}
}

/* Have the other thread check 'c'; error 'n' if it says no. */
static void
ask(int c, int n)
{
	int ok;

	if (write(cmd[1], &c, sizeof(c)) != sizeof(c)) e(60);
	if (read(ack[0], &ok, sizeof(ok)) != sizeof(ok)) e(61);
	if (!ok) e(n);
}

/* Run 'f' in a child, as root with every id 0, with the other thread up. */
static void
child(void (*f)(void))
{
	pthread_t t;
	pid_t pid;
	int status, c;

	if ((pid = fork()) < 0) {
		e(90);
		return;
	}
	if (pid == 0) {
		errct = 0;
		if (setgroups(0, NULL) != 0) e(91);
		if (setresgid(0, 0, 0) != 0) e(92);
		if (setresuid(0, 0, 0) != 0) e(93);
		if (pipe(cmd) != 0 || pipe(ack) != 0) e(94);
		if (pthread_create(&t, NULL, other, NULL) != 0) e(95);
		f();
		c = CHK_QUIT;
		if (write(cmd[1], &c, sizeof(c)) != sizeof(c)) e(96);
		if (pthread_join(t, NULL) != 0) e(97);
		exit(errct > 255 ? 255 : errct);	/* the status has 8 bits */
	}
	if (waitpid(pid, &status, 0) != pid) {
		e(98);
		return;
	}
	if (!WIFEXITED(status)) e(99);
	errct += WEXITSTATUS(status);
}

/* The main thread changes the effective uid; the other thread sees it. */
static void
t_euid(void)
{

	subtest = 1;
	if (seteuid(A) != 0) e(1);
	ask(CHK_UID_A, 2);
	if (seteuid(0) != 0) e(3);
	ask(CHK_UID_0, 4);
}

/* The main thread sets the supplementary groups as root, then gives up the
 * effective uid; the other thread has the groups, and not root. */
static void
t_groups(void)
{
	gid_t g = G;

	subtest = 2;
	if (setgroups(1, &g) != 0) e(1);
	if (seteuid(A) != 0) e(2);
	ask(CHK_GROUPS_G, 3);
}

/* The other thread gives up root; the main thread has lost it too. */
static void
t_from_other(void)
{
	uid_t r, ef, s;

	subtest = 3;
	ask(CHK_DROP, 1);
	if (getresuid(&r, &ef, &s) != 0 || r != A || ef != A || s != A) e(2);
	if (can_open(FILE_U)) e(3);
	if (seteuid(0) != -1 || errno != EPERM) e(4);
}

/* A setgroups() that fails changes nothing, in either thread. */
static void
t_bad_groups(void)
{
	gid_t g = G, bad[2], groups[4];

	subtest = 4;
	if (setgroups(1, &g) != 0) e(1);
	bad[0] = G + 1;
	bad[1] = (gid_t) GID_MAX + 1;
	if (setgroups(2, bad) != -1 || errno != EINVAL) e(2);
	if (getgroups(4, groups) != 1 || groups[0] != G) e(3);
	if (seteuid(A) != 0) e(4);
	ask(CHK_GROUPS_G, 5);
}

static void
make_file(const char *path, gid_t gid, mode_t mode)
{
	int fd;

	if ((fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0600)) < 0) e(70);
	close(fd);
	if (chown(path, 0, gid) != 0) e(71);
	if (chmod(path, mode) != 0) e(72);
}

int
main(int argc, char **argv)
{

	start(189);
	if (geteuid() != 0) {
		/* Not installed setuid root: nothing to test. */
		quit();
		return 0;
	}
	/* Others must get to the files: the test directory is root's. */
	if (chmod(".", 0755) != 0) e(1);
	make_file(FILE_U, 0, 0600);
	make_file(FILE_G, G, 0040);

	child(t_euid);
	child(t_groups);
	child(t_from_other);
	child(t_bad_groups);
	quit();
	return 0;
}
