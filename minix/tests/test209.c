/* Test 209 - what one user can learn about another user's processes.
 *
 * Subtest 1: /proc/<pid>/environ and /proc/<pid>/map of another user's
 *	process or one's own tainted process cannot be read; one's own
 *	untainted process can, and so can root.
 * Subtest 2: kern.proc_args: another user's arguments can be read, its
 *	environment cannot; that of one's own untainted process can.
 * Subtest 3: VM_INFO: a user process may list its own memory regions and
 *	usage, not those of another process; a forged VFS transaction ID sent
 *	to VM returns ENOSYS without panicking VM.
 *
 * Needs root (it switches users).
 */
#define _MINIX_SYSTEM 1
#include <sys/types.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <minix/com.h>
#include <minix/ipc.h>
#include <minix/vm.h>
#include <lib.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

#define UID_A	9004
#define UID_B	9005

static pid_t victim, mine;

static void
become(uid_t uid)
{
	if (setgid(uid) != 0 || setuid(uid) != 0) _exit(99);
}

/* Run f() in a child as 'uid'; return its exit status (0 = all good). */
static int
as_user(uid_t uid, int (*f)(void))
{
	pid_t pid;
	int status;

	if ((pid = fork()) < 0) return -1;
	if (pid == 0) {
		become(uid);
		/* procfs refreshes its process list at most once a clock
		 * tick; give it one so our own entries show the new owner. */
		usleep(100000);
		_exit(f());
	}
	if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status))
		return -1;
	return WEXITSTATUS(status);
}

/* 0 if the file can be opened and read, else the errno. */
static int
try_read(pid_t pid, const char *file)
{
	char path[64], buf[256];
	int fd, r;

	snprintf(path, sizeof(path), "/proc/%d/%s", (int)pid, file);
	if ((fd = open(path, O_RDONLY)) < 0)
		return errno;
	r = read(fd, buf, sizeof(buf));
	close(fd);
	return (r < 0) ? errno : 0;
}

/* 0 if the kern.proc_args request succeeds, else the errno. */
static int
try_args(pid_t pid, int req)
{
	int mib[4] = { CTL_KERN, KERN_PROC_ARGS, 0, 0 };
	char buf[4096];
	size_t len = sizeof(buf);

	mib[2] = pid;
	mib[3] = req;
	if (sysctl(mib, 4, buf, &len, NULL, 0) != 0)
		return errno;
	return 0;
}

/* 0 if VM_INFO 'what' on 'ep' succeeds, else the errno. */
static int
try_vminfo(endpoint_t ep, int what)
{
	static struct vm_region_info vri[4];
	static struct vm_usage_info vui;
	message m;

	memset(&m, 0, sizeof(m));
	m.m_lsys_vm_info.what = what;
	m.m_lsys_vm_info.ep = ep;
	m.m_lsys_vm_info.count = 4;
	m.m_lsys_vm_info.next = 0;
	m.m_lsys_vm_info.ptr = (what == VMIW_REGION) ? (void *)vri :
	    (void *)&vui;
	if (_syscall(VM_PROC_NR, VM_INFO, &m) < 0)
		return errno;
	return 0;
}

static int
other_user(void)
{
	message m;

	if (try_read(victim, "environ") == 0) return 1;
	if (try_read(victim, "map") == 0) return 2;
	if (try_read(victim, "psinfo") != 0) return 3;
	if (try_read(mine, "environ") != 0) return 4;
	if (try_read(mine, "map") != 0) return 5;
	if (try_read(getpid(), "environ") != EACCES) return 14;
	if (try_read(getpid(), "map") != EACCES) return 15;

	if (try_args(victim, KERN_PROC_ARGV) != 0) return 6;
	if (try_args(victim, KERN_PROC_ENV) != EPERM) return 7;
	if (try_args(victim, KERN_PROC_NENV) != EPERM) return 8;
	/* We are tainted (a set-uid binary's child); an exec'd process of
	 * ours is not, and its environment is ours to see. */
	if (try_args(mine, KERN_PROC_ENV) != 0) return 9;

	if (try_vminfo(SELF, VMIW_REGION) != 0) return 10;
	if (try_vminfo(PM_PROC_NR, VMIW_REGION) != EPERM) return 11;
	if (try_vminfo(VFS_PROC_NR, VMIW_USAGE) != EPERM) return 12;
	if (try_vminfo(VM_PROC_NR, VMIW_STATS) != 0) return 13;

	/* Forged VFS transaction ID from a non-VFS caller must not panic VM. */
	memset(&m, 0, sizeof(m));
	if (_syscall(VM_PROC_NR, VFS_TRANSACTION_BASE, &m) != -1 ||
	    errno != ENOSYS) return 16;
	if (try_vminfo(SELF, VMIW_REGION) != 0) return 17;
	return 0;
}

int
main(int argc, char **argv)
{
	char *const env[] = { "T209SECRET=1", NULL };
	int r;

	start(209);

	if (geteuid() != 0) {
		printf("skipped: needs root\n");
		quit();
	}

	/* A process of user A that exec'd with a private environment. */
	if ((victim = fork()) < 0) e(1);
	if (victim == 0) {
		become(UID_A);
		execle("/bin/sleep", "sleep", "60", (char *)NULL, env);
		_exit(98);
	}
	/* And one of user B, also exec'd. */
	if ((mine = fork()) < 0) e(5);
	if (mine == 0) {
		become(UID_B);
		execle("/bin/sleep", "sleep", "60", (char *)NULL, env);
		_exit(98);
	}
	sleep(1);

	subtest = 1;
	if (try_read(victim, "environ") != 0) e(2);	/* root can */
	if (try_read(victim, "map") != 0) e(3);
	if (try_args(victim, KERN_PROC_ENV) != 0) e(4);

	r = as_user(UID_B, other_user);
	if ((r >= 1 && r <= 5) || r == 14 || r == 15) { subtest = 1; e(10 + r); }
	else if (r >= 6 && r <= 9) { subtest = 2; e(10 + r); }
	else if ((r >= 10 && r <= 13) || r == 16 || r == 17) {
		subtest = 3; e(10 + r);
	}
	else if (r != 0) e(30);

	kill(victim, SIGKILL);
	kill(mine, SIGKILL);
	(void)waitpid(victim, NULL, 0);
	(void)waitpid(mine, NULL, 0);

	quit();
	return 0;
}
