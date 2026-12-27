#include <sys/cdefs.h>
#include "namespace.h"
#include <lib.h>
#include <errno.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>

int _sys_close(int);
int _sys_fcntl(int, int, ...);

/* Close every descriptor from fd up.  It cannot fail, as NetBSD's (and
 * POSIX.1-2024's, which returns nothing) cannot: there being none open is
 * not an error, nor is errno touched.
 */
int closefrom(int fd)
{
	int f, max, saved_errno = errno;

	if (fd < 0) {
		errno = EBADF;
		return -1;
	}
	/* Up to the highest open descriptor; all of them on a VFS without
	 * F_MAXFD.  (_sys_fcntl/_sys_close: closefrom() is no cancellation
	 * point, and libpthread makes fcntl()/close() ones.) */
	if ((max = _sys_fcntl(0, F_MAXFD)) < 0)
		max = (errno == EBADF) ? -1 : OPEN_MAX - 1;
	for (f = fd; f <= max; f++)
		(void)_sys_close(f);
	errno = saved_errno;
	return 0;
}
