/*	MINIX: aligned_alloc(3), C11.	*/

#include <sys/cdefs.h>

#include "namespace.h"

#include <errno.h>
#include <stdlib.h>

/*
 * 'size' bytes aligned to 'alignment', which must be a valid alignment: a
 * power of two (C17 no longer wants 'size' to be a multiple of it).  As
 * posix_memalign(), which also wants a multiple of sizeof(void *): a smaller
 * power of two is one of those too, once raised to it.
 */
void *
aligned_alloc(size_t alignment, size_t size)
{
	void *p;
	int error;

	if (alignment == 0 || (alignment & (alignment - 1)) != 0) {
		errno = EINVAL;
		return NULL;
	}
	if (alignment < sizeof(void *))
		alignment = sizeof(void *);
	if ((error = posix_memalign(&p, alignment, size)) != 0) {
		errno = error;
		return NULL;
	}
	return p;
}
