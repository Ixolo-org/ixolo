/* kcalltest - kernel calls with bad arguments must fail, not harm the kernel.
 *
 * Started by testkcall.sh.  The tests run in the init callback; its result is
 * what "minix-service up" returns, so the script sees any failure.
 *
 * - SYS_VSAFECOPY with more than SCPVEC_NR elements, or a negative count,
 *   returns EINVAL.  The elements are valid copies, so without the bound the
 *   call would copy them past the kernel's vector and succeed.
 * - SYS_VDEVIO with a port that is not aligned to the access size returns
 *   EINVAL (it used to panic the kernel), and does no I/O at all.
 * - SYS_KILL with signal 0 or _NSIG returns EINVAL.
 * - SYS_UMAP_REMOTE with a zero length, or on a kernel task, returns EINVAL
 *   (both used to fail a kernel assertion).
 */
#include <minix/drivers.h>
#include <minix/safecopies.h>

#define PORT	0x80	/* 0x80-0x87, see kcalltest.conf */

static struct vscp_vec vec[SCPVEC_NR + 1];
static char buf[16];
static int failures;

static void
fail(const char *what, int r)
{
	printf("kcalltest: %s: got %d\n", what, r);
	failures++;
}

static void
test_vsafecopy(void)
{
	cp_grant_id_t gid;
	int i, r;

	if ((gid = cpf_grant_direct(sef_self(), (vir_bytes)buf, sizeof(buf),
	    CPF_READ | CPF_WRITE)) == GRANT_INVALID) {
		fail("cpf_grant_direct", 0);
		return;
	}
	for (i = 0; i < SCPVEC_NR + 1; i++) {
		vec[i].v_from = SELF;
		vec[i].v_to = sef_self();
		vec[i].v_gid = gid;
		vec[i].v_offset = 0;
		vec[i].v_addr = (vir_bytes)&buf[8];
		vec[i].v_bytes = 1;
	}

	/* The copy itself works. */
	if ((r = sys_vsafecopy(vec, 1)) != OK)
		fail("vsafecopy of 1 element", r);
	if ((r = sys_vsafecopy(vec, SCPVEC_NR)) != OK)
		fail("vsafecopy of SCPVEC_NR elements", r);

	if ((r = sys_vsafecopy(vec, SCPVEC_NR + 1)) != EINVAL)
		fail("vsafecopy of SCPVEC_NR + 1 elements", r);
	if ((r = sys_vsafecopy(vec, -1)) != EINVAL)
		fail("vsafecopy of -1 elements", r);

	cpf_revoke(gid);
}

static void
test_vdevio(void)
{
	pvb_pair_t pvb[2];
	pvw_pair_t pvw[2];
	pvl_pair_t pvl[2];
	int r;

	pvb[0].port = PORT;
	pvb[1].port = PORT + 1;
	if ((r = sys_vinb(pvb, 2)) != OK)
		fail("vinb", r);

	pvw[0].port = PORT;
	pvw[1].port = PORT + 1;
	if ((r = sys_vinw(pvw, 2)) != EINVAL)
		fail("vinw, unaligned port", r);
	pvw[1].port = PORT + 2;
	if ((r = sys_vinw(pvw, 2)) != OK)
		fail("vinw", r);

	pvl[0].port = PORT + 2;
	if ((r = sys_vinl(pvl, 1)) != EINVAL)
		fail("vinl, unaligned port", r);
	pvl[0].port = PORT;
	if ((r = sys_vinl(pvl, 1)) != OK)
		fail("vinl", r);
}

static void
test_args(void)
{
	phys_bytes phys;
	int r;

	if ((r = sys_kill(sef_self(), 0)) != EINVAL)
		fail("kill, signal 0", r);
	if ((r = sys_kill(sef_self(), _NSIG)) != EINVAL)
		fail("kill, signal _NSIG", r);

	if ((r = sys_umap_remote(SELF, SELF, VM_D, (vir_bytes)buf, sizeof(buf),
	    &phys)) != OK)
		fail("umap_remote", r);
	if ((r = sys_umap_remote(SELF, SELF, VM_D, (vir_bytes)buf, 0,
	    &phys)) != EINVAL)
		fail("umap_remote, length 0", r);
	if ((r = sys_umap_remote(SYSTEM, SELF, VM_D, (vir_bytes)buf,
	    sizeof(buf), &phys)) != EINVAL)
		fail("umap_remote, kernel task", r);
}

static int
sef_cb_init_fresh(int UNUSED(type), sef_init_info_t *UNUSED(info))
{
	test_vsafecopy();
	test_vdevio();
	test_args();

	return failures ? EINVAL : OK;
}

static void
got_signal(int sig)
{

	if (sig == SIGTERM)
		exit(0);
}

int
main(int argc, char **argv)
{
	message m;
	int ipc_status;

	env_setargs(argc, argv);
	sef_setcb_init_fresh(sef_cb_init_fresh);
	sef_setcb_signal_handler(got_signal);
	sef_startup();

	/* Stay up until "minix-service down": RS expects a running service. */
	for (;;)
		if (sef_receive_status(ANY, &m, &ipc_status) != OK)
			break;
	return 0;
}
