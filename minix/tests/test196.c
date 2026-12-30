/* Test 196 - a thread with a TLS base outside user space is refused.
 *
 * _lwp_create() hands PM the TLS base from the context; the kernel loads it
 * into %fs base when the thread first runs.  A non-canonical or kernel-half
 * value must be refused with EINVAL, and the system must keep running.
 * Subtest 2 checks that a valid TLS base still works.
 */
#include <sys/types.h>
#include <errno.h>
#include <lwp.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>

#include "common.h"

#define STACKSZ	(64 * 1024)

static volatile int ran;

static void
thread_main(void)
{

	ran = 1;
	_lwp_exit();
}

static int
create(uint64_t tlsbase, lwpid_t *lid)
{
	static char *stack;
	ucontext_t uc;

	if (stack == NULL && (stack = malloc(STACKSZ)) == NULL) e(90);
	memset(&uc, 0, sizeof(uc));
	_lwp_makecontext(&uc, (void (*)(void *))thread_main, NULL, NULL,
	    stack, STACKSZ);
	uc.uc_mcontext._mc_tlsbase = tlsbase;
	uc.uc_flags |= _UC_TLSBASE;
	return _lwp_create(&uc, 0, lid);
}

static void
test196a(void)
{
	static const uint64_t bad[] = {
		0x0000800000000000ULL,	/* first non-canonical address */
		0x8000000000000000ULL,
		0xffff800000000000ULL,	/* canonical, but kernel half */
	};
	lwpid_t lid;
	unsigned int i;

	subtest = 1;

	for (i = 0; i < __arraycount(bad); i++) {
		errno = 0;
		if (create(bad[i], &lid) != -1) e(1);
		if (errno != EINVAL) e(2);
		if (getpid() <= 0) e(3);	/* still alive */
	}
}

static void
test196b(void)
{
	static char tls[64];
	lwpid_t lid;
	int i;

	subtest = 2;

	ran = 0;
	if (create((uint64_t)(uintptr_t)tls, &lid) != 0) e(1);
	for (i = 0; i < 1000 && !ran; i++)
		usleep(1000);
	if (!ran) e(2);
}

int
main(int argc, char **argv)
{

	start(196);

	test196a();
	test196b();

	quit();
	return 0;
}
