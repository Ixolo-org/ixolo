/* Test 208 - processes that changed their ids, and PM parameters.
 *
 * Subtest 1: a process that changed its ids is tainted: issetugid() says so,
 *	an unprivileged process of the same uid cannot ptrace-attach to it,
 *	and it dumps no core.  A process of that uid that did not change ids
 *	(it exec'd since) can still be attached to.
 * Subtest 2: PMSETPARAM (a boot parameter override) is root only.
 * Subtest 3: core dump refuses pre-existing hard links and FIFOs without
 *	truncating or blocking, and still creates a fresh core file.
 *
 * Needs root (it switches users).
 */
#include <sys/types.h>
#include <sys/ptrace.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/svrctl.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

#define UID_A	9003
#define DIR	"t208.d"

static void
become(uid_t uid)
{
	if (setgid(uid) != 0 || setuid(uid) != 0) _exit(99);
}

static int
wait_status(pid_t pid)
{
	int status;

	if (waitpid(pid, &status, 0) != pid) return -1;
	return status;
}

/* Tracer side, as UID_A: try to attach to 'pid'.  0 if attached (and
 * detached again), else the errno. */
static int
try_attach(pid_t pid)
{
	int status;

	if (ptrace(T_ATTACH, pid, 0, 0) == -1)
		return errno;
	if (waitpid(pid, &status, 0) != pid) return 100;
	if (ptrace(T_DETACH, pid, 0, 0) == -1) return 101;
	return 0;
}

static void
test_tainted(void)
{
	struct rlimit rl;
	pid_t victim, clean, tracer, dumper;
	char core[64];
	int status;

	subtest = 1;

	/* A process that changed its ids, then waits to be killed. */
	if ((victim = fork()) < 0) e(1);
	if (victim == 0) {
		become(UID_A);
		if (issetugid() != 1) _exit(2);
		for (;;) pause();
	}

	/* One of the same uid that exec'd since: not tainted. */
	if ((clean = fork()) < 0) e(2);
	if (clean == 0) {
		become(UID_A);
		execl("/bin/sleep", "sleep", "60", (char *)NULL);
		_exit(3);
	}
	sleep(1);

	if ((tracer = fork()) < 0) e(3);
	if (tracer == 0) {
		become(UID_A);
		if (try_attach(victim) != EPERM) _exit(4);
		if (try_attach(clean) != 0) _exit(5);
		_exit(0);
	}
	status = wait_status(tracer);
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) e(4);

	kill(victim, SIGKILL);
	kill(clean, SIGKILL);
	status = wait_status(victim);
	if (WIFEXITED(status)) e(5);	/* issetugid() was wrong */
	wait_status(clean);

	/* No core from a tainted process. */
	if (mkdir(DIR, 0777) != 0 || chmod(DIR, 0777) != 0) e(6);
	if ((dumper = fork()) < 0) e(7);
	if (dumper == 0) {
		become(UID_A);
		rl.rlim_cur = rl.rlim_max = RLIM_INFINITY;
		setrlimit(RLIMIT_CORE, &rl);
		if (chdir(DIR) != 0) _exit(8);
		raise(SIGQUIT);
		_exit(9);
	}
	status = wait_status(dumper);
	if (!WIFSIGNALED(status) || WTERMSIG(status) != SIGQUIT) e(8);
	if (WCOREDUMP(status)) e(9);
	snprintf(core, sizeof(core), DIR "/core.%d", (int)dumper);
	if (access(core, F_OK) == 0) {
		e(10);
		unlink(core);
	}
	if (rmdir(DIR) != 0) e(11);
}

static void
test_setparam(void)
{
	struct sysgetenv sge;
	char key[] = "t208key", val[] = "1";
	pid_t pid;
	int status;

	subtest = 2;

	if ((pid = fork()) < 0) e(1);
	if (pid == 0) {
		become(UID_A);
		sge.key = key;
		sge.keylen = sizeof(key);
		sge.val = val;
		sge.vallen = sizeof(val);
		if (svrctl(PMSETPARAM, &sge) != -1) _exit(1);
		if (errno != EPERM) _exit(2);
		_exit(0);
	}
	status = wait_status(pid);
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) e(2);
}

static void
test_core_hardening(void)
{
	static const char sentinel[] = "keep\n";
	char core[64], target[64], buf[16];
	struct rlimit rl;
	int pfd[2], fd, status, i;
	ssize_t n;
	pid_t pid;
	char ch = 'g';

	subtest = 3;

	if (mkdir(DIR, 0777) != 0) { e(1); return; }
	snprintf(target, sizeof(target), DIR "/target");

	for (i = 0; i < 3; i++) {
		if (pipe(pfd) != 0) { e(2); break; }
		if ((pid = fork()) < 0) {
			e(3);
			close(pfd[0]);
			close(pfd[1]);
			break;
		}
		if (pid == 0) {
			close(pfd[1]);
			rl.rlim_cur = rl.rlim_max = RLIM_INFINITY;
			if (setrlimit(RLIMIT_CORE, &rl) != 0) _exit(10);
			if (chdir(DIR) != 0) _exit(11);
			/* This test runs set-uid, so this process is tainted
			 * and would never dump core.  Become uid 0 for real
			 * and exec a shell (exec clears the taint); it waits
			 * for the go byte on stdin and then kills itself with
			 * SIGQUIT.  The pid stays the same across the exec.
			 */
			if (setuid(0) != 0) _exit(14);
			if (dup2(pfd[0], 0) < 0) _exit(15);
			close(pfd[0]);
			execl("/bin/sh", "sh", "-c", "read x; kill -QUIT $$",
			    (char *)NULL);
			_exit(13);
		}
		close(pfd[0]);
		snprintf(core, sizeof(core), DIR "/core.%d", (int)pid);

		if (i == 0) {
			/* Pre-existing hard link to a regular target file. */
			if ((fd = open(target, O_WRONLY | O_CREAT | O_TRUNC,
			    0600)) < 0) e(4);
			else {
				if (write(fd, sentinel,
				    sizeof(sentinel) - 1) !=
				    (ssize_t)(sizeof(sentinel) - 1)) e(5);
				close(fd);
			}
			if (link(target, core) != 0) e(6);
		} else if (i == 1) {
			/* Pre-existing FIFO must not block or accept core. */
			if (mkfifo(core, 0600) != 0) e(7);
		}

		if (write(pfd[1], &ch, 1) != 1) e(8);
		close(pfd[1]);

		status = wait_status(pid);
		if (!WIFSIGNALED(status) || WTERMSIG(status) != SIGQUIT)
			e(9 + i * 4);

		if (i == 0) {
			if (WCOREDUMP(status)) e(10);
			if ((fd = open(target, O_RDONLY)) < 0) e(11);
			else {
				memset(buf, 0, sizeof(buf));
				n = read(fd, buf, sizeof(buf));
				close(fd);
				if (n != (ssize_t)(sizeof(sentinel) - 1) ||
				    memcmp(buf, sentinel,
				    sizeof(sentinel) - 1) != 0) e(12);
			}
			unlink(core);
			unlink(target);
		} else if (i == 1) {
			if (WCOREDUMP(status)) e(14);
			unlink(core);
		} else {
			if (!WCOREDUMP(status)) e(18);
			if (access(core, F_OK) != 0) e(19);
			unlink(core);
		}
	}

	if (rmdir(DIR) != 0) e(20);
}

int
main(int argc, char **argv)
{
	start(208);

	if (geteuid() != 0) {
		e(99);		/* must be run as root */
		quit();
	}

	test_tainted();
	test_setparam();
	test_core_hardening();

	quit();
	return 0;
}
