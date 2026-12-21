/*
 * clock - determine the processor time used
 *
 * The user and system time of every thread of the process, in units of
 * CLOCKS_PER_SEC (one million, as XSI requires).  clock_t is 32 bits, so the
 * value wraps after about 71 minutes of processor time.
 */
#include <sys/cdefs.h>
#include "namespace.h"

#include <time.h>

clock_t clock(void)
{
	struct timespec ts;

	if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0)
		return (clock_t) -1;
	return (clock_t) ((unsigned long long) ts.tv_sec * CLOCKS_PER_SEC +
	    ts.tv_nsec / (1000000000L / CLOCKS_PER_SEC));
}
