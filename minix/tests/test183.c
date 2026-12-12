/*
 * test183: POSIX and C11 interfaces that third-party software expects of
 * libc, which MINIX lacked or had in an older form:
 *
 * 1. confstr(3): _CS_PATH;
 * 2. aligned_alloc(3), C11: aligned memory, EINVAL for an invalid alignment;
 * 3. scandir(3) and alphasort(3) with POSIX.1-2008's comparison function,
 *    which takes const struct dirent ** (this file is built with
 *    -Werror=incompatible-function-pointer-types, see the Makefile);
 * 4. getlocalename_l(3), POSIX.1-2024: of a locale object and of the global
 *    locale;
 * 5. the Linux-style extended attribute calls of <sys/xattr.h>: a round
 *    trip through set, get, list and remove, with XATTR_CREATE and
 *    XATTR_REPLACE, where the file system has extended attributes;
 * 6. the main thread's stack as libpthread tells it (from AT_STACKBASE and
 *    RLIMIT_STACK): it holds a local variable of main(), and is as big as
 *    RLIMIT_STACK's soft limit.
 */
#include <sys/types.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

static void
test_confstr(void)
{
	char buf[256];
	size_t n;

	subtest = 1;
	n = confstr(_CS_PATH, NULL, 0);
	if (n == 0 || n > sizeof(buf)) e(1);
	if (confstr(_CS_PATH, buf, sizeof(buf)) != n) e(2);
	if (strlen(buf) + 1 != n) e(3);
	if (strstr(buf, "/bin") == NULL) e(4);
}

static void
test_aligned_alloc(void)
{
	size_t al;
	void *p;

	subtest = 2;
	for (al = 1; al <= 4096; al <<= 1) {
		if ((p = aligned_alloc(al, 3 * al)) == NULL) {
			e(10);
			continue;
		}
		if (((uintptr_t)p & (al - 1)) != 0) e(11);
		memset(p, 0x5a, 3 * al);
		free(p);
	}
	errno = 0;
	if (aligned_alloc(24, 48) != NULL || errno != EINVAL) e(12);
	errno = 0;
	if (aligned_alloc(0, 16) != NULL || errno != EINVAL) e(13);
}

static int
only_t183(const struct dirent *d)
{

	return strncmp(d->d_name, "t183_", 5) == 0;
}

static int
reverse(const struct dirent **a, const struct dirent **b)
{

	return -alphasort(a, b);
}

static void
test_scandir(void)
{
	static const char *const names[] = { "t183_b", "t183_c", "t183_a" };
	struct dirent **list;
	int i, n, fd;

	subtest = 3;
	for (i = 0; i < 3; i++) {
		if ((fd = open(names[i], O_CREAT | O_WRONLY, 0644)) < 0) e(20);
		else close(fd);
	}
	if ((n = scandir(".", &list, only_t183, alphasort)) != 3) e(21);
	else {
		if (strcmp(list[0]->d_name, "t183_a") != 0 ||
		    strcmp(list[2]->d_name, "t183_c") != 0) e(22);
		for (i = 0; i < n; i++)
			free(list[i]);
		free(list);
	}
	if ((n = scandir(".", &list, only_t183, reverse)) != 3) e(23);
	else {
		if (strcmp(list[0]->d_name, "t183_c") != 0) e(24);
		for (i = 0; i < n; i++)
			free(list[i]);
		free(list);
	}
	for (i = 0; i < 3; i++)
		(void)unlink(names[i]);
}

static void
test_getlocalename_l(void)
{
	const char *name;
	locale_t loc;

	subtest = 4;
	if (setlocale(LC_ALL, "C") == NULL) e(30);
	if ((name = getlocalename_l(LC_CTYPE, LC_GLOBAL_LOCALE)) == NULL ||
	    strcmp(name, "C") != 0) e(31);
	if ((loc = newlocale(LC_ALL_MASK, "C", (locale_t)0)) == (locale_t)0)
		e(32);
	else {
		if ((name = getlocalename_l(LC_NUMERIC, loc)) == NULL ||
		    strcmp(name, "C") != 0) e(33);
		if (getlocalename_l(LC_ALL, loc) != NULL) e(34);
		if (getlocalename_l(-1, loc) != NULL) e(35);
		freelocale(loc);
	}
}

static void
test_xattr(void)
{
	char buf[64], list[256];
	ssize_t n;
	int fd, found;
	char *p;

	subtest = 5;
	if ((fd = open("t183_x", O_CREAT | O_RDWR, 0644)) < 0) {
		e(40);
		return;
	}
	if (setxattr("t183_x", "user.t183", "value", 5, 0) != 0) {
		/* A file system without extended attributes: fine, if it
		 * says so. */
		if (errno != ENOTSUP && errno != EOPNOTSUPP) e(41);
		goto out;
	}
	if ((n = getxattr("t183_x", "user.t183", NULL, 0)) != 5) e(42);
	memset(buf, 0, sizeof(buf));
	if ((n = getxattr("t183_x", "user.t183", buf, sizeof(buf))) != 5 ||
	    memcmp(buf, "value", 5) != 0) e(43);
	if (fgetxattr(fd, "user.t183", buf, sizeof(buf)) != 5) e(44);

	/* XATTR_CREATE on one that is there, XATTR_REPLACE on one that is
	 * not. */
	errno = 0;
	if (setxattr("t183_x", "user.t183", "x", 1, XATTR_CREATE) != -1 ||
	    errno != EEXIST) e(45);
	errno = 0;
	if (setxattr("t183_x", "user.none", "x", 1, XATTR_REPLACE) != -1 ||
	    errno != ENOATTR) e(46);
	if (fsetxattr(fd, "user.t183", "other", 5, XATTR_REPLACE) != 0) e(47);
	if (getxattr("t183_x", "user.t183", buf, sizeof(buf)) != 5 ||
	    memcmp(buf, "other", 5) != 0) e(48);

	/* Names without a namespace are not supported. */
	errno = 0;
	if (setxattr("t183_x", "t183", "x", 1, 0) != -1 || errno != ENOTSUP)
		e(49);

	/* The list has it, with its prefix; its size first. */
	if ((n = listxattr("t183_x", NULL, 0)) <= 0) e(50);
	if (listxattr("t183_x", list, sizeof(list)) != n) e(51);
	for (found = 0, p = list; p < list + n; p += strlen(p) + 1)
		if (strcmp(p, "user.t183") == 0)
			found = 1;
	if (!found) e(52);
	if (n > 1) {
		errno = 0;
		if (listxattr("t183_x", list, (size_t)n - 1) != -1 ||
		    errno != ERANGE) e(53);
	}

	if (removexattr("t183_x", "user.t183") != 0) e(54);
	errno = 0;
	if (getxattr("t183_x", "user.t183", buf, sizeof(buf)) != -1 ||
	    errno != ENOATTR) e(55);
out:
	close(fd);
	(void)unlink("t183_x");
}

static void
test_mainstack(void)
{
	pthread_attr_t attr;
	struct rlimit rl;
	void *addr;
	size_t size;
	char local;

	subtest = 6;
	if (getrlimit(RLIMIT_STACK, &rl) != 0) e(60);
	if (pthread_getattr_np(pthread_self(), &attr) != 0) {
		e(61);
		return;
	}
	if (pthread_attr_getstack(&attr, &addr, &size) != 0) e(62);
	if (addr == NULL) e(63);
	if (size != (size_t)rl.rlim_cur) e(64);
	if ((char *)&local < (char *)addr ||
	    (char *)&local >= (char *)addr + size) e(65);
	(void)pthread_attr_destroy(&attr);
}

int
main(int argc, char **argv)
{

	start(183);
	test_confstr();
	test_aligned_alloc();
	test_scandir();
	test_getlocalename_l();
	test_xattr();
	test_mainstack();
	quit();
	return 0;
}
