/* Test 195 - VFS svrctl(VFSGETPARAM/VFSSETPARAM) argument and privilege checks.
 *
 * Subtest 1: as an ordinary user, VFSGETPARAM with a key length of 64, 65,
 * 4096 and SIZE_MAX fails with EINVAL, and VFS keeps answering.
 * Subtest 2: as an ordinary user, VFSSETPARAM and the console dump keys of
 * VFSGETPARAM fail with EPERM; "active_threads" still works.
 * Subtest 3: as root, the length check holds too, and "verbose" can be set.
 */
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/svrctl.h>
#include <sys/wait.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

#define NOBODY	9999

static char keybuf[8192];

static int
getparam(const char *key, size_t keylen, char *val, size_t vallen)
{
	struct sysgetenv sge;

	memset(&sge, 0, sizeof(sge));
	sge.key = (char *)key;
	sge.keylen = keylen;
	sge.val = val;
	sge.vallen = vallen;
	return svrctl(VFSGETPARAM, &sge);
}

static int
setparam(const char *key, const char *val)
{
	struct sysgetenv sge;

	memset(&sge, 0, sizeof(sge));
	sge.key = (char *)key;
	sge.keylen = strlen(key);
	sge.val = (char *)val;
	sge.vallen = strlen(val);
	return svrctl(VFSSETPARAM, &sge);
}

static void
check_lengths(void)
{
	static const size_t lens[] = { 64, 65, 4096, SIZE_MAX };
	char val[64];
	struct stat st;
	unsigned int i;

	memset(keybuf, 'a', sizeof(keybuf));
	for (i = 0; i < __arraycount(lens); i++) {
		errno = 0;
		if (getparam(keybuf, lens[i], val, sizeof(val)) != -1) e(1);
		if (errno != EINVAL) e(2);
		if (stat("/", &st) != 0) e(3);	/* VFS still answers */
	}
	errno = 0;
	if (getparam(keybuf, 0, val, sizeof(val)) != -1) e(4);
	if (errno != EINVAL) e(5);
}

static void
test195a(void)
{
	pid_t pid;
	int status;

	subtest = 1;

	if ((pid = fork()) == -1) e(1);
	if (pid == 0) {
		if (setuid(NOBODY) != 0) _exit(1);
		check_lengths();
		_exit(errct > 0 ? 2 : 0);
	}
	if (waitpid(pid, &status, 0) != pid) e(2);
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) e(3);
}

static void
test195b(void)
{
	char val[64];
	pid_t pid;
	int status;

	subtest = 2;

	if ((pid = fork()) == -1) e(1);
	if (pid == 0) {
		if (setuid(NOBODY) != 0) _exit(1);
		errno = 0;
		if (setparam("verbose", "4") != -1 || errno != EPERM) _exit(2);
		errno = 0;
		if (getparam("print_traces", strlen("print_traces"), val,
		    sizeof(val)) != -1 || errno != EPERM) _exit(3);
		errno = 0;
		if (getparam("print_select", strlen("print_select"), val,
		    sizeof(val)) != -1 || errno != EPERM) _exit(4);
		memset(val, 0, sizeof(val));
		if (getparam("active_threads", strlen("active_threads"), val,
		    sizeof(val)) != 0) _exit(5);
		if (atoi(val) < 1) _exit(6);
		val[0] = 'Z';
		errno = 0;
		if (getparam("active_threads", strlen("active_threads"), val,
		    0) != -1 || errno != E2BIG || val[0] != 'Z') _exit(7);
		{
			struct sysgetenv sge;

			memset(&sge, 0, sizeof(sge));
			sge.key = (char *)"active_threads";
			sge.keylen = strlen(sge.key);
			sge.val = NULL;
			sge.vallen = 0;
			if (svrctl(VFSGETPARAM, &sge) != 0 || sge.vallen < 1)
				_exit(8);
		}
		_exit(0);
	}
	if (waitpid(pid, &status, 0) != pid) e(2);
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) e(3);
}

static void
test195c(void)
{

	subtest = 3;

	if (geteuid() != 0) return;	/* not run as root: nothing to check */
	check_lengths();
	if (setparam("verbose", "0") != 0) e(10);
	errno = 0;
	if (setparam("verbose", "5") != -1 || errno != EINVAL) e(11);
}

int
main(int argc, char **argv)
{

	start(195);

	test195a();
	test195b();
	test195c();

	quit();
	return 0;
}
