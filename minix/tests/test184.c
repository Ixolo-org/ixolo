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
 * work, and so must setpgid() of another child into it (a shell does that
 * for the next command of a pipeline, whose first one may have exited
 * already); once it has been waited for, both must fail with EPERM.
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

/* A child of the session leader, in the session, that waits to be killed;
 * -1 on failure. */
static pid_t
sleeper(void)
{
	pid_t pid;

	if ((pid = fork()) == 0) {
		for (;;)
			pause();
	}
	return pid;
}

/* In the session leader: exit status 0, or the number of the check that
 * failed. */
static int
session(const char *slave)
{
	siginfo_t si;
	pid_t child, other;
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

	/* Let it exit, and stay a zombie: WNOWAIT leaves it to be waited
	 * for. */
	if (waitid(P_PID, child, &si, WEXITED | WNOWAIT) != 0 ||
	    si.si_pid != child)
		return 10;

	/* tcsetpgrp() to the zombie's group, in which it is alone.  The
	 * second one, from the background, would be SIGTTOU: not to us. */
	(void)signal(SIGTTOU, SIG_IGN);
	if (tcsetpgrp(s, child) != 0)
		return 5;
	if (tcgetpgrp(s) != child)
		return 6;
	if (tcsetpgrp(s, getpgrp()) != 0)
		return 7;

	/* setpgid() into the zombie's group, as a shell does for the next
	 * command of a pipeline whose first one has exited already. */
	if ((other = sleeper()) == -1)
		return 11;
	if (setpgid(other, child) != 0)
		return 12;
	if (kill(other, SIGKILL) != 0 || waitpid(other, &status, 0) != other)
		return 13;

	/* Waited for, its group is gone: for tcsetpgrp(), for setpgid(). */
	if (waitpid(child, &status, 0) != child)
		return 8;
	errno = 0;
	if (tcsetpgrp(s, child) != -1 || errno != EPERM)
		return 9;
	if ((other = sleeper()) == -1)
		return 14;
	errno = 0;
	if (setpgid(other, child) != -1 || errno != EPERM)
		status = 15;
	else
		status = 0;
	(void)kill(other, SIGKILL);
	(void)waitpid(other, NULL, 0);
	return status;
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
