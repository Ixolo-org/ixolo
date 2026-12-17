/* Test 188 - setreuid(2) and setregid(2).
 *
 * They set the real and the effective id (-1 keeps one), and the saved id
 * follows the POSIX rule: it becomes the new effective id when the real id is
 * set, or when the effective id is set to other than the real id.  The
 * super-user may set any id; another user may set the real id to the real or
 * the effective one only, and the effective id to the real, effective or
 * saved one.  Each subtest runs in a child of its own, which starts as root
 * with all three ids 0.  The test is setuid root.
 */
#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>
#include <stdlib.h>
#include <unistd.h>

#include "common.h"

#define A	1234
#define B	5678
#define C	4321

static void
uids(uid_t r, uid_t e, uid_t s, int n)
{
	uid_t cr, ce, cs;

	if (getresuid(&cr, &ce, &cs) != 0) e(n);
	if (cr != r || ce != e || cs != s) e(n + 1);
	if (getuid() != r || geteuid() != e) e(n + 2);
}

static void
gids(gid_t r, gid_t e, gid_t s, int n)
{
	gid_t cr, ce, cs;

	if (getresgid(&cr, &ce, &cs) != 0) e(n);
	if (cr != r || ce != e || cs != s) e(n + 1);
	if (getgid() != r || getegid() != e) e(n + 2);
}

/* Run 'f' in a child, as root with every id 0. */
static void
child(void (*f)(void))
{
	pid_t pid;
	int status;

	if ((pid = fork()) < 0) e(90);
	if (pid == 0) {
		errct = 0;
		if (setresgid(0, 0, 0) != 0) e(91);
		if (setresuid(0, 0, 0) != 0) e(92);
		f();
		exit(errct);
	}
	if (waitpid(pid, &status, 0) != pid) e(93);
	if (!WIFEXITED(status)) e(94);
	errct += WEXITSTATUS(status);
}

/* The super-user moves the effective id away and back: the way a server
 * drops its rights for a while (MariaDB around mlockall()). */
static void
t_effective(void)
{

	subtest = 1;
	if (setreuid(-1, A) != 0) e(1);
	uids(0, A, A, 2);		/* effective != real: saved follows */
	if (setreuid(-1, 0) != 0) e(5);	/* back to the real id */
	uids(0, 0, A, 6);		/* effective == real: saved stays */
	if (setreuid(-1, -1) != 0) e(9);
	uids(0, 0, A, 10);
}

/* Set both; then, no longer the super-user, swap them, and nothing else. */
static void
t_swap(void)
{

	subtest = 2;
	if (setreuid(A, B) != 0) e(1);
	uids(A, B, B, 2);
	/* Real to the effective id, effective to the real one. */
	if (setreuid(B, A) != 0) e(5);
	uids(B, A, A, 6);
	if (setreuid(-1, C) != -1 || errno != EPERM) e(9);
	if (setreuid(C, -1) != -1 || errno != EPERM) e(10);
	uids(B, A, A, 11);
	/* The real id to the effective one leaves the effective one. */
	if (setreuid(A, -1) != 0) e(14);
	uids(A, A, A, 15);
	/* Every id is A now: there is no way back to 0. */
	if (setreuid(-1, 0) != -1 || errno != EPERM) e(18);
	if (setreuid(0, -1) != -1 || errno != EPERM) e(19);
}

/* The real id may be set to the effective one, but not to the saved one,
 * which setresuid() would allow. */
static void
t_real_from_saved(void)
{

	subtest = 3;
	if (setresuid(A, B, C) != 0) e(1);
	if (setreuid(C, -1) != -1 || errno != EPERM) e(2);
	uids(A, B, C, 3);
	if (setreuid(B, -1) != 0) e(6);
	uids(B, B, B, 7);		/* the real id set: saved follows */
}

/* setregid(): the same rules; the super-user is the one with effective
 * user id 0. */
static void
t_gid(void)
{

	subtest = 4;
	if (setregid(-1, A) != 0) e(1);
	gids(0, A, A, 2);
	if (setregid(A, B) != 0) e(5);
	gids(A, B, B, 6);
	/* Give up the user id 0: now the group rules apply. */
	if (setresuid(A, A, A) != 0) e(9);
	if (setregid(B, A) != 0) e(10);
	gids(B, A, A, 11);
	if (setregid(-1, C) != -1 || errno != EPERM) e(14);
	if (setregid(C, -1) != -1 || errno != EPERM) e(15);
	gids(B, A, A, 16);
}

int
main(int argc, char **argv)
{

	start(188);
	if (geteuid() != 0) {
		/* Not installed setuid root: nothing to test. */
		quit();
		return 0;
	}
	child(t_effective);
	child(t_swap);
	child(t_real_from_saved);
	child(t_gid);
	quit();
	return 0;
}
