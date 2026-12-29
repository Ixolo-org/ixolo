/* Test 201 - AVX state of interrupted code survives a signal handler.
 *
 * A signal frame carries only the legacy FPU area, so a handled signal
 * destroyed the upper halves of the YMM registers of the code it interrupted.
 * If the kernel enables AVX (XCR0 bit 2, as XGETBV reports it), the YMM
 * registers must come back intact after 20 SIGALRMs; if it does not, there is
 * nothing to check (programs then use their SSE paths) and the test passes.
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

static int
avx_enabled(void)
{
	uint32_t eax, ebx, ecx, edx, lo, hi;

	__asm__ __volatile__("cpuid" : "=a" (eax), "=b" (ebx), "=c" (ecx),
	    "=d" (edx) : "a" (1), "c" (0));
	if ((ecx & ((1U << 27) | (1U << 28))) != ((1U << 27) | (1U << 28)))
		return 0;		/* OSXSAVE and AVX required */
	__asm__ __volatile__("xgetbv" : "=a" (lo), "=d" (hi) : "c" (0));
	return (lo & 0x6) == 0x6;	/* SSE and AVX state enabled */
}

/* Only this function may use AVX: it runs once XGETBV said AVX is on. */
__attribute__((noinline, target("avx"))) static void
ymm_run(int n, const unsigned char in[16][32], unsigned char out[16][32])
{
	__asm__ __volatile__(
	    "vmovdqu 0(%[in]), %%ymm0\n\t"    "vmovdqu 32(%[in]), %%ymm1\n\t"
	    "vmovdqu 64(%[in]), %%ymm2\n\t"   "vmovdqu 96(%[in]), %%ymm3\n\t"
	    "vmovdqu 128(%[in]), %%ymm4\n\t"  "vmovdqu 160(%[in]), %%ymm5\n\t"
	    "vmovdqu 192(%[in]), %%ymm6\n\t"  "vmovdqu 224(%[in]), %%ymm7\n\t"
	    "vmovdqu 256(%[in]), %%ymm8\n\t"  "vmovdqu 288(%[in]), %%ymm9\n\t"
	    "vmovdqu 320(%[in]), %%ymm10\n\t" "vmovdqu 352(%[in]), %%ymm11\n\t"
	    "vmovdqu 384(%[in]), %%ymm12\n\t" "vmovdqu 416(%[in]), %%ymm13\n\t"
	    "vmovdqu 448(%[in]), %%ymm14\n\t" "vmovdqu 480(%[in]), %%ymm15\n\t"
	    "1: cmpl %[n], %[cnt]\n\t"
	    "jl 1b\n\t"
	    "vmovdqu %%ymm0, 0(%[out])\n\t"    "vmovdqu %%ymm1, 32(%[out])\n\t"
	    "vmovdqu %%ymm2, 64(%[out])\n\t"   "vmovdqu %%ymm3, 96(%[out])\n\t"
	    "vmovdqu %%ymm4, 128(%[out])\n\t"  "vmovdqu %%ymm5, 160(%[out])\n\t"
	    "vmovdqu %%ymm6, 192(%[out])\n\t"  "vmovdqu %%ymm7, 224(%[out])\n\t"
	    "vmovdqu %%ymm8, 256(%[out])\n\t"  "vmovdqu %%ymm9, 288(%[out])\n\t"
	    "vmovdqu %%ymm10, 320(%[out])\n\t" "vmovdqu %%ymm11, 352(%[out])\n\t"
	    "vmovdqu %%ymm12, 384(%[out])\n\t" "vmovdqu %%ymm13, 416(%[out])\n\t"
	    "vmovdqu %%ymm14, 448(%[out])\n\t" "vmovdqu %%ymm15, 480(%[out])\n\t"
	    "vzeroupper\n\t"
	    :
	    : [in] "r" (in), [out] "r" (out), [n] "r" (n), [cnt] "m" (count)
	    : "memory", "cc", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5",
	      "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12",
	      "xmm13", "xmm14", "xmm15");
}

int
main(int argc, char **argv)
{
	static unsigned char in[16][32], out[16][32];
	struct itimerval it;
	struct sigaction sa;
	int i, j;

	start(201);
	subtest = 1;

	if (avx_enabled()) {
		for (i = 0; i < 16; i++)
			for (j = 0; j < 32; j++)
				in[i][j] = (unsigned char)(0x13 * i + j + 1);
		memset(&sa, 0, sizeof(sa));
		sa.sa_handler = handler;
		if (sigaction(SIGALRM, &sa, NULL) != 0) e(1);
		memset(&it, 0, sizeof(it));
		it.it_value.tv_usec = 1000;
		it.it_interval.tv_usec = 1000;
		if (setitimer(ITIMER_REAL, &it, NULL) != 0) e(2);
		ymm_run(NSIGS, in, out);
		memset(&it, 0, sizeof(it));
		(void)setitimer(ITIMER_REAL, &it, NULL);
		if (count < NSIGS) e(3);
		if (memcmp(in, out, sizeof(in)) != 0) e(4);
	}

	quit();
	return 0;
}
