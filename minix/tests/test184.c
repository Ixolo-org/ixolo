/*
 * test184: tcsetpgrp() to the process group of a zombie.
 *
 * A zombie is still in its process group until it is waited for, so its
 * group is still one of the session's, and tcsetpgrp() to it works.  A shell
 * that makes a job's group the foreground one can find the job exited
 * already, on another CPU, but not yet waited for (only the shell does
 * that); PM took the group for gone, and the shell failed with "Cannot set
 * tty process group (Operation not permitted)".
 *
 * In a session of its own, on a pseudo-terminal: a child makes a group of
 * its own and exits; while it is a zombie, tcsetpgrp() to its group must
 * work, and once it has been waited for, fail with EPERM.
 */
#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <termios.h>
#include <unistd.h>

#include "common.h"

/* In the session leader: exit status 0, or the number of the check that
 * failed. */
static int
session(const char *slave)
{
	pid_t child;
	int s, status;

	if (setsid() == -1)
		return 1;
	if ((s = open(slave, O_RDWR)) == -1)	/* the controlling terminal */
		return 2;
	if (tcgetpgrp(s) != getpgrp())
		return 3;
	if ((child = fork()) == -1)
		return 4;
	if (child == 0) {
		(void)setpgid(0, 0);
		_exit(0);
	}
	(void)setpgid(child, child);		/* either one of us makes it */

	/* Let it exit, and stay a zombie: waitpid() even with WNOHANG would
	 * reap it. */
	usleep(300000);

	/* tcsetpgrp() from the background is SIGTTOU: not to us. */
	(void)signal(SIGTTOU, SIG_IGN);
	if (tcsetpgrp(s, child) != 0)
		return 5;
	if (tcgetpgrp(s) != child)
		return 6;
	if (tcsetpgrp(s, getpgrp()) != 0)
		return 7;

	if (waitpid(child, &status, 0) != child)
		return 8;
	errno = 0;
	if (tcsetpgrp(s, child) != -1 || errno != EPERM)
		return 9;
	return 0;
}

int
main(int argc, char **argv)
{
	char *slave;
	pid_t pid;
	int m, status;

	start(184);

	if ((m = posix_openpt(O_RDWR | O_NOCTTY)) == -1) e(1);
	if (grantpt(m) == -1 || unlockpt(m) == -1) e(2);
	if ((slave = ptsname(m)) == NULL) e(3);
	if (errct > 0)
		quit();

	if ((pid = fork()) == -1) e(4);
	if (pid == 0)
		_exit(session(slave));
	if (waitpid(pid, &status, 0) != pid) e(5);
	else if (!WIFEXITED(status)) e(6);
	else if (WEXITSTATUS(status) != 0)
		e(10 + WEXITSTATUS(status));
	close(m);

	quit();
	return 0;
}
