/* Test 207 - data store requests from a user process.
 *
 * DS_GETSYSINFO hands out the whole data store, every service's values, so
 * a user process must not get it.  Today the kernel refuses the IPC itself
 * (ECALLDENIED: user processes may not send to DS); DS also answers EPERM to
 * any caller that is not a service, should that change.
 */
#define _MINIX_SYSTEM 1		/* for the DS constants and types */
#include <sys/types.h>
#include <errno.h>
#include <lib.h>
#include <string.h>
#include <unistd.h>
#include <minix/com.h>
#include <minix/ds.h>
#include <minix/sysinfo.h>

#include "../servers/ds/store.h"
#include "common.h"

static struct data_store store[NR_DS_KEYS];

int
main(int argc, char **argv)
{
	message m;
	int r;

	start(207);
	subtest = 1;

	memset(&m, 0, sizeof(m));
	m.m_lsys_getsysinfo.what = SI_DATA_STORE;
	m.m_lsys_getsysinfo.where = (vir_bytes)store;
	m.m_lsys_getsysinfo.size = sizeof(store);
	r = _syscall(DS_PROC_NR, DS_GETSYSINFO, &m);
	if (r != -1) e(1);
	else if (errno != ECALLDENIED && errno != EPERM) e(2);

	quit();
	return 0;
}
