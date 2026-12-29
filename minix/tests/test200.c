/* Test 200 - the FPU state of interrupted code survives a signal handler.
 *
 * sigreturn copied the legacy FPU area back but left the XSAVE header as the
 * handler's state had it, so XRSTOR reset x87 (and, on SMP, SSE) instead of
 * loading the interrupted code's registers.
 * Subtest 1: x87 control word and stack across signals.
 * Subtest 2: XMM0-15 across signals.
 * Each check runs in one asm block, so the compiler cannot touch the
 * registers while the signals arrive.
 */
#include <sys/types.h>
#include <sys/time.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

#define NSIGS	20

static volatile int count;

static void
handler(int sig)
{
	count++;
}

static void
arm(void)
{
	struct itimerval it;
	struct sigaction sa;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = handler;
	if (sigaction(SIGALRM, &sa, NULL) != 0) e(90);
	memset(&it, 0, sizeof(it));
	it.it_value.tv_usec = 1000;
	it.it_interval.tv_usec = 1000;
	count = 0;
	if (setitimer(ITIMER_REAL, &it, NULL) != 0) e(91);
}

static void
disarm(void)
{
	struct itimerval it;

	memset(&it, 0, sizeof(it));
	(void)setitimer(ITIMER_REAL, &it, NULL);
}

/* Load CW, push pi and 1, wait for 'n' signals, pop both and read the CW. */
static void
x87_run(int n, uint16_t cw, unsigned char top[10], unsigned char next[10],
	uint16_t *cwout)
{
	__asm__ __volatile__(
	    "fldcw %[cw]\n\t"
	    "fldpi\n\t"
	    "fld1\n\t"
	    "1: cmpl %[n], %[cnt]\n\t"
	    "jl 1b\n\t"
	    "fstpt %[top]\n\t"
	    "fstpt %[next]\n\t"
	    "fnstcw %[cwout]\n\t"
	    "fninit\n\t"
	    : [top] "=m" (*(unsigned char (*)[10])top),
	      [next] "=m" (*(unsigned char (*)[10])next),
	      [cwout] "=m" (*cwout)
	    : [cw] "m" (cw), [n] "r" (n), [cnt] "m" (count)
	    : "memory", "st", "st(1)", "cc");
}

static void
test200a(void)
{
	unsigned char t0[10], n0[10], t1[10], n1[10];
	uint16_t cw0, cw1;
	const uint16_t cw = 0x027F;	/* double precision: not the default */

	subtest = 1;

	x87_run(0, cw, t0, n0, &cw0);		/* reference, no signals */
	arm();
	x87_run(NSIGS, cw, t1, n1, &cw1);
	disarm();
	if (count < NSIGS) e(1);
	if (cw0 != cw) e(2);
	if (cw1 != cw) e(3);
	if (memcmp(t0, t1, sizeof(t0)) != 0) e(4);
	if (memcmp(n0, n1, sizeof(n0)) != 0) e(5);
}

static void
xmm_run(int n, const unsigned char in[16][16], unsigned char out[16][16])
{
	__asm__ __volatile__(
	    "movdqu 0(%[in]), %%xmm0\n\t"   "movdqu 16(%[in]), %%xmm1\n\t"
	    "movdqu 32(%[in]), %%xmm2\n\t"  "movdqu 48(%[in]), %%xmm3\n\t"
	    "movdqu 64(%[in]), %%xmm4\n\t"  "movdqu 80(%[in]), %%xmm5\n\t"
	    "movdqu 96(%[in]), %%xmm6\n\t"  "movdqu 112(%[in]), %%xmm7\n\t"
	    "movdqu 128(%[in]), %%xmm8\n\t" "movdqu 144(%[in]), %%xmm9\n\t"
	    "movdqu 160(%[in]), %%xmm10\n\t" "movdqu 176(%[in]), %%xmm11\n\t"
	    "movdqu 192(%[in]), %%xmm12\n\t" "movdqu 208(%[in]), %%xmm13\n\t"
	    "movdqu 224(%[in]), %%xmm14\n\t" "movdqu 240(%[in]), %%xmm15\n\t"
	    "1: cmpl %[n], %[cnt]\n\t"
	    "jl 1b\n\t"
	    "movdqu %%xmm0, 0(%[out])\n\t"   "movdqu %%xmm1, 16(%[out])\n\t"
	    "movdqu %%xmm2, 32(%[out])\n\t"  "movdqu %%xmm3, 48(%[out])\n\t"
	    "movdqu %%xmm4, 64(%[out])\n\t"  "movdqu %%xmm5, 80(%[out])\n\t"
	    "movdqu %%xmm6, 96(%[out])\n\t"  "movdqu %%xmm7, 112(%[out])\n\t"
	    "movdqu %%xmm8, 128(%[out])\n\t" "movdqu %%xmm9, 144(%[out])\n\t"
	    "movdqu %%xmm10, 160(%[out])\n\t" "movdqu %%xmm11, 176(%[out])\n\t"
	    "movdqu %%xmm12, 192(%[out])\n\t" "movdqu %%xmm13, 208(%[out])\n\t"
	    "movdqu %%xmm14, 224(%[out])\n\t" "movdqu %%xmm15, 240(%[out])\n\t"
	    :
	    : [in] "r" (in), [out] "r" (out), [n] "r" (n), [cnt] "m" (count)
	    : "memory", "cc", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5",
	      "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12",
	      "xmm13", "xmm14", "xmm15");
}

static void
test200b(void)
{
	static unsigned char in[16][16], out[16][16];
	int i, j;

	subtest = 2;

	for (i = 0; i < 16; i++)
		for (j = 0; j < 16; j++)
			in[i][j] = (unsigned char)(0x11 * i + j + 1);
	memset(out, 0, sizeof(out));
	arm();
	xmm_run(NSIGS, in, out);
	disarm();
	if (count < NSIGS) e(1);
	if (memcmp(in, out, sizeof(in)) != 0) e(2);
}

int
main(int argc, char **argv)
{

	start(200);

	test200a();
	test200b();

	quit();
	return 0;
}
