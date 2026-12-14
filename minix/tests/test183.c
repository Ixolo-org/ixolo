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
 *    XATTR_REPLACE, and names they refuse, where the file system has
 *    extended attributes, and ENOTSUP where it has not (/tmp, tmpfs, if it
 *    is mounted there);
 * 6. the main thread's stack as libpthread tells it (from AT_STACKBASE and
 *    RLIMIT_STACK): it holds a local variable of main(), and is as big as
 *    RLIMIT_STACK's soft limit.
 */
#include <sys/types.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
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
	/* 0 bytes: a pointer that may be freed, still aligned. */
	if ((p = aligned_alloc(4096, 0)) != NULL) {
		if (((uintptr_t)p & 4095) != 0) e(14);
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
		/* LC_ALL: one name for all of them, here all "C". */
		if ((name = getlocalename_l(LC_ALL, loc)) == NULL ||
		    strcmp(name, "C") != 0) e(34);
		if (getlocalename_l(-1, loc) != NULL) e(35);
		if (getlocalename_l(_LC_LAST, loc) != NULL) e(36);
		freelocale(loc);
	}
	/* Of LC_C_LOCALE too, which is read-only. */
	if ((name = getlocalename_l(LC_ALL, LC_C_LOCALE)) == NULL ||
	    strcmp(name, "C") != 0) e(37);
	/* A composite name needs one part for each category. */
	errno = 0;
	if (newlocale(LC_ALL_MASK, "C/C", (locale_t)0) != (locale_t)0 ||
	    errno != EINVAL) e(41);
	errno = 0;
	if (newlocale(LC_ALL_MASK, "C/C/C/C/C/C/C", (locale_t)0) !=
	    (locale_t)0 || errno != EINVAL) e(42);
	if ((loc = newlocale(LC_ALL_MASK, "C/C/C/C/C/C", (locale_t)0)) ==
	    (locale_t)0) e(43);
	else {
		if ((name = getlocalename_l(LC_ALL, loc)) == NULL ||
		    strcmp(name, "C") != 0) e(43);
		freelocale(loc);
	}
	/* One category changed: names for each, which setlocale() and
	 * newlocale() take back.  If there is a locale other than C. */
	if (setlocale(LC_CTYPE, "en_US.UTF-8") != NULL) {
		char saved[256];

		if ((name = getlocalename_l(LC_ALL, LC_GLOBAL_LOCALE)) ==
		    NULL || strchr(name, '/') == NULL ||
		    strlen(name) >= sizeof(saved)) e(38);
		else {
			strcpy(saved, name);
			if ((loc = newlocale(LC_ALL_MASK, saved,
			    (locale_t)0)) == (locale_t)0) e(39);
			else {
				name = getlocalename_l(LC_CTYPE, loc);
				if (name == NULL ||
				    strcmp(name, "en_US.UTF-8") != 0) e(39);
				freelocale(loc);
			}
			/* One category of it only: that one's own name. */
			if ((loc = newlocale(LC_CTYPE_MASK, saved,
			    LC_C_LOCALE)) == (locale_t)0) e(40);
			else {
				name = getlocalename_l(LC_CTYPE, loc);
				if (name == NULL ||
				    strcmp(name, "en_US.UTF-8") != 0) e(40);
				name = getlocalename_l(LC_NUMERIC, loc);
				if (name == NULL || strcmp(name, "C") != 0)
					e(40);
				freelocale(loc);
			}
		}
		(void)setlocale(LC_ALL, "C");
	}
}

static void
test_xattr(void)
{
	char buf[64], list[256];
	struct statvfs sv;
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
	/* Nor are system.security.* and system.trusted.*, the same as
	 * security.* and trusted.*; a namespace without a name is invalid. */
	errno = 0;
	if (setxattr("t183_x", "system.security.x", "x", 1, 0) != -1 ||
	    errno != ENOTSUP) e(56);
	errno = 0;
	if (setxattr("t183_x", "user.", "x", 1, 0) != -1 || errno != EINVAL)
		e(57);
	errno = 0;
	if (getxattr("t183_x", "security.", buf, sizeof(buf)) != -1 ||
	    errno != EINVAL) e(58);
	/* A size and no buffer. */
	errno = 0;
	if (listxattr("t183_x", NULL, 16) != -1 || errno != EFAULT) e(59);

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

	/* A file system without them says ENOTSUP (it used to be ENOSYS):
	 * tmpfs, where it is mounted on /tmp. */
	if (statvfs("/tmp", &sv) == 0 &&
	    strcmp(sv.f_fstypename, "tmpfs") == 0) {
		char path[64];

		snprintf(path, sizeof(path), "/tmp/t183_x.%d", (int)getpid());
		if ((fd = open(path, O_CREAT | O_RDWR, 0644)) < 0) {
			e(66);
			return;
		}
		errno = 0;
		if (setxattr(path, "user.t183", "v", 1, 0) != -1 ||
		    errno != ENOTSUP) e(67);
		errno = 0;
		if (getxattr(path, "user.t183", buf, sizeof(buf)) != -1 ||
		    errno != ENOTSUP) e(68);
		close(fd);
		(void)unlink(path);
	}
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
