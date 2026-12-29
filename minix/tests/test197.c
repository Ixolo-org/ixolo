/* Test 197 - messages that only the kernel or a service may send.
 *
 * As an ordinary user:
 * Subtest 1: VM_PAGEFAULT sent to VM is refused (only the kernel reports
 * page faults).
 * Subtest 2: VFS messages typed as file-server replies, one for every
 * worker, while another process does file I/O, are refused as unknown calls.
 * Subtest 3: RS_INIT, RS_LU_PREPARE and every RS_SYSCTL request are refused.
 * The system must keep running through all of it; subtest 4 checks that a
 * root RS_SYSCTL request still works.
 */
#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <lib.h>
#include <minix/com.h>
#include <minix/vfsif.h>

#include "common.h"

#define NOBODY	9999
#define WORKERS	32	/* more than VFS has (NR_WTHREADS) */

static int
raw_call(endpoint_t ep, int type, int subtype)
{
	message m;

	memset(&m, 0, sizeof(m));
	m.m_rs_req.subtype = subtype;
	return _syscall(ep, type, &m);
}

/* Run 'func' as user NOBODY in a child; it returns 0 on success. */
static void
as_user(int (*func)(void))
{
	pid_t pid;
	int status;

	if ((pid = fork()) == -1) e(90);
	if (pid == 0) {
		if (setuid(NOBODY) != 0) _exit(1);
		_exit(func());
	}
	if (waitpid(pid, &status, 0) != pid) e(91);
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) e(92);
}

static int
vm_fault(void)
{

	errno = 0;
	if (raw_call(VM_PROC_NR, VM_PAGEFAULT, 0) != -1) return 2;
	if (errno != EPERM) return 3;
	return 0;
}

static int
vfs_transid(void)
{
	char buf[512];
	pid_t io;
	int i, round, fd, status, r = 0;

	/* Keep VFS workers busy with file I/O meanwhile. */
	if ((io = fork()) == -1) return 2;
	if (io == 0) {
		memset(buf, 'x', sizeof(buf));
		for (;;) {
			if ((fd = open("t197.io", O_RDWR | O_CREAT | O_TRUNC,
			    0600)) < 0)
				_exit(1);
			(void)write(fd, buf, sizeof(buf));
			(void)lseek(fd, 0, SEEK_SET);
			(void)read(fd, buf, sizeof(buf));
			(void)close(fd);
		}
	}

	for (round = 0; round < 50 && r == 0; round++) {
		for (i = 0; i < WORKERS; i++) {
			errno = 0;
			if (raw_call(VFS_PROC_NR,
			    TRNS_ADD_ID(0, VFS_TRANSID + i), 0) != -1) {
				r = 3;
				break;
			}
		}
	}

	(void)kill(io, SIGKILL);
	if (waitpid(io, &status, 0) != io) return 4;
	(void)unlink("t197.io");
	return r;
}

static int
rs_msgs(void)
{
	static const int sub[] = { RS_SYSCTL_SRV_STATUS, RS_SYSCTL_UPD_START,
	    RS_SYSCTL_UPD_RUN, RS_SYSCTL_UPD_STOP, RS_SYSCTL_UPD_STATUS };
	unsigned int i;

	errno = 0;
	if (raw_call(RS_PROC_NR, RS_INIT, 0) != -1 || errno != EPERM)
		return 2;
	errno = 0;
	if (raw_call(RS_PROC_NR, RS_LU_PREPARE, 0) != -1 || errno != EPERM)
		return 3;
	for (i = 0; i < __arraycount(sub); i++) {
		errno = 0;
		if (raw_call(RS_PROC_NR, RS_SYSCTL, sub[i]) != -1 ||
		    errno != EPERM)
			return 4 + i;
	}
	return 0;
}

int
main(int argc, char **argv)
{

	start(197);

	subtest = 1;
	as_user(vm_fault);
	subtest = 2;
	as_user(vfs_transid);
	subtest = 3;
	as_user(rs_msgs);

	subtest = 4;
	if (geteuid() == 0 &&
	    raw_call(RS_PROC_NR, RS_SYSCTL, RS_SYSCTL_UPD_STATUS) != 0)
		e(1);

	quit();
	return 0;
}
