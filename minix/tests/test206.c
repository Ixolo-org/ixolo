/* Test 206 - rename() into a sticky directory, and #! scripts.
 *
 * Subtest 1: in a sticky directory, rename() over another user's file fails
 *	with EPERM; over one's own file, or as the directory's owner, it works.
 * Subtest 2: a #! script gets the interpreter, its arguments, the script's
 *	path and the caller's arguments, whether the script's path is shorter
 *	or longer than the caller's argv[0].
 *
 * Needs root (it switches between two users).
 */
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

#define DIR	"t206.d"
#define UID_A	9001
#define UID_B	9002

static void
make_file(const char *path)
{
	int fd;

	if ((fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644)) < 0) _exit(10);
	close(fd);
}

/* Run fn as 'uid' in a child; return its exit status. */
static int
as_user(uid_t uid, int (*fn)(void))
{
	pid_t pid;
	int status;

	if ((pid = fork()) < 0) e(90);
	if (pid == 0) {
		if (setgid(uid) != 0 || setuid(uid) != 0) _exit(99);
		_exit(fn());
	}
	if (waitpid(pid, &status, 0) != pid) e(91);
	if (!WIFEXITED(status)) return -1;
	return WEXITSTATUS(status);
}

static int
a_creates(void)
{
	make_file(DIR "/a1");
	make_file(DIR "/a2");
	return 0;
}

static int
b_renames(void)
{
	make_file(DIR "/b1");
	make_file(DIR "/b2");
	/* Over A's file: refused, and both files stay. */
	if (rename(DIR "/b1", DIR "/a1") != -1) return 1;
	if (errno != EPERM) return 2;
	if (access(DIR "/b1", F_OK) != 0 || access(DIR "/a1", F_OK) != 0)
		return 3;
	/* Over its own file: fine. */
	if (rename(DIR "/b1", DIR "/b2") != 0) return 4;
	/* To a new name: fine. */
	if (rename(DIR "/b2", DIR "/b3") != 0) return 5;
	return 0;
}

static void
test_sticky(void)
{
	struct stat st;

	subtest = 1;
	if (mkdir(DIR, 0777) != 0) e(1);
	if (chmod(DIR, 01777) != 0) e(2);

	if (as_user(UID_A, a_creates) != 0) e(3);
	if (as_user(UID_B, b_renames) != 0) e(4);

	/* The directory's owner (root here) may replace anyone's file. */
	if (rename(DIR "/b3", DIR "/a2") != 0) e(5);
	if (stat(DIR "/a2", &st) != 0) e(6);
	if (st.st_uid != UID_B) e(7);

	/* Not system("rm"): sh drops the set-uid root this test runs with. */
	if (unlink(DIR "/a1") != 0 || unlink(DIR "/a2") != 0) e(8);
	if (rmdir(DIR) != 0) e(9);
}

static void
run_script(const char *script, const char *argv0)
{
	char line[256], expect[256];
	FILE *f;
	pid_t pid;
	int status;

	if ((pid = fork()) < 0) e(1);
	if (pid == 0) {
		char *argv[] = { (char *)argv0, "x1", "x2", NULL };
		execv(script, argv);
		_exit(1);
	}
	if (waitpid(pid, &status, 0) != pid) e(2);
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) e(3);

	/* sh sees the script's path as $0, then the caller's arguments. */
	snprintf(expect, sizeof(expect), "[%s] [x1] [x2]\n", script);
	if ((f = fopen("t206.out", "r")) == NULL) e(4);
	if (fgets(line, sizeof(line), f) == NULL) e(5);
	fclose(f);
	if (strcmp(line, expect) != 0) e(6);
}

static void
test_script(void)
{
	static const char body[] =
	    "#!/bin/sh\n"
	    "echo \"[$0] [$1] [$2]\" > t206.out\n";
	static const char *names[] = { "s", "t206.a-rather-long-script-name" };
	unsigned int i;
	int fd;

	subtest = 2;
	for (i = 0; i < 2; i++) {
		if ((fd = open(names[i], O_WRONLY | O_CREAT | O_TRUNC, 0755)) < 0)
			e(10);
		if (write(fd, body, sizeof(body) - 1) != sizeof(body) - 1)
			e(11);
		close(fd);
		/* Caller's argv[0] much shorter, and much longer. */
		run_script(names[i], "z");
		run_script(names[i], "an-argv0-much-longer-than-any-script-path"
		    "-so-the-replacement-shrinks-it");
		unlink(names[i]);
	}
	unlink("t206.out");
}

int
main(int argc, char **argv)
{
	start(206);

	if (geteuid() != 0) {
		e(99);		/* must be run as root */
		quit();
	}

	test_sticky();
	test_script();

	quit();
	return 0;
}
