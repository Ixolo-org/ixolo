/* Test 210 - System V shared memory is not executable.
 *
 * A shmat() attachment is data: VM maps it no-execute, like any other
 * memory a program did not ask to execute.  The test writes a one-byte
 * function (x86 "ret") into a segment and calls it in a child, which must
 * die of SIGSEGV.  It also checks that the segment still reads and writes
 * normally, and that a read-only attachment rejects writes.
 */
#include <sys/types.h>
#include <sys/ipc.h>
#include <sys/mman.h>
#include <sys/shm.h>
#include <sys/wait.h>
#include <errno.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

static void
test_noexec(int id)
{
	unsigned char *p;
	pid_t pid;
	int status;

	if ((p = shmat(id, NULL, 0)) == (void *)-1) e(1);
	memset(p, 0, 4096);
	p[0] = 0xc3;				/* ret */
	if (p[0] != 0xc3) e(2);			/* reads and writes work */

	errno = 0;
	if (mprotect(p, 4096, PROT_READ | PROT_EXEC) != -1 || errno != EACCES)
		e(7);
	errno = 0;
	if (mprotect(p, 4096, PROT_READ | PROT_WRITE | PROT_EXEC) != -1 ||
	    errno != EACCES)
		e(8);

	if ((pid = fork()) < 0) e(3);
	if (pid == 0) {
		void (*fn)(void) = (void (*)(void))p;

		fn();
		_exit(0);			/* ran: the segment is executable */
	}
	if (waitpid(pid, &status, 0) != pid) e(4);
	if (!WIFSIGNALED(status) || WTERMSIG(status) != SIGSEGV) e(5);
	if (shmdt(p) != 0) e(6);
}

static void
test_readonly(int id)
{
	volatile unsigned char *p;
	pid_t pid;
	int status;

	if ((p = shmat(id, NULL, SHM_RDONLY)) == (void *)-1) e(10);
	if (p[0] != 0xc3) e(11);		/* sees the earlier write */

	errno = 0;
	if (mprotect((void *)p, 4096, PROT_READ | PROT_WRITE) != -1 ||
	    errno != EACCES)
		e(16);
	errno = 0;
	if (mprotect((void *)p, 4096, PROT_READ | PROT_EXEC) != -1 ||
	    errno != EACCES)
		e(17);

	if ((pid = fork()) < 0) e(12);
	if (pid == 0) {
		p[1] = 1;
		_exit(0);			/* wrote: not read-only */
	}
	if (waitpid(pid, &status, 0) != pid) e(13);
	if (!WIFSIGNALED(status) || WTERMSIG(status) != SIGSEGV) e(14);
	if (shmdt((void *)p) != 0) e(15);
}

int
main(int argc, char **argv)
{
	int id;

	start(210);

	if ((id = shmget(IPC_PRIVATE, 4096, IPC_CREAT | 0600)) < 0) e(100);
	test_noexec(id);
	test_readonly(id);
	if (shmctl(id, IPC_RMID, NULL) != 0) e(101);

	quit();
	return 0;
}
