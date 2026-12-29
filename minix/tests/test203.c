/* Test 203 - kevent in netbsd-11's layout (with ext[4]) and the one before.
 *
 * Subtest 1: through libc, an EVFILT_READ event on a pipe comes back with
 * ext[2] and ext[3] as given and ext[0], ext[1] zero; EVFILT_FS, which MINIX
 * does not implement, is refused.
 * Subtest 2: a request without an element size (what the libc of binaries
 * built before sends) uses the old 40-byte struct kevent.
 * Subtest 3: a request with an element size VFS does not know is refused.
 */
#include <sys/types.h>
#include <sys/event.h>
#include <sys/time.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <lib.h>

#include "common.h"

struct kevent50 {
	uintptr_t	ident;
	uint32_t	filter, flags, fflags;
	int64_t		data;
	void		*udata;
};

static int
raw_kevent(int kq, const void *ch, int nch, void *ev, int nev, int esize)
{
	struct timespec ts = { 0, 0 };
	message m;

	memset(&m, 0, sizeof(m));
	m.m_lc_vfs_kevent.fd = kq;
	m.m_lc_vfs_kevent.changelist = (vir_bytes)ch;
	m.m_lc_vfs_kevent.nchanges = nch;
	m.m_lc_vfs_kevent.eventlist = (vir_bytes)ev;
	m.m_lc_vfs_kevent.nevents = nev;
	m.m_lc_vfs_kevent.timeout = (vir_bytes)&ts;
	m.m_lc_vfs_kevent.esize = esize;
	return _syscall(VFS_PROC_NR, VFS_KEVENT, &m);
}

static void
test203a(void)
{
	struct kevent kev, out;
	struct timespec ts = { 0, 0 };
	int kq, p[2];

	subtest = 1;

	if (sizeof(struct kevent) != 72) e(1);
	if ((kq = kqueue()) < 0) e(2);
	if (pipe(p) != 0) e(3);
	EV_SET(&kev, p[0], EVFILT_READ, EV_ADD, 0, 0, (void *)0x1234);
	kev.ext[0] = 11; kev.ext[1] = 22; kev.ext[2] = 33; kev.ext[3] = 44;
	if (kevent(kq, &kev, 1, NULL, 0, NULL) != 0) e(4);
	if (write(p[1], "x", 1) != 1) e(5);
	memset(&out, 0, sizeof(out));
	if (kevent(kq, NULL, 0, &out, 1, &ts) != 1) e(6);
	if (out.ident != (uintptr_t)p[0] || out.filter != EVFILT_READ) e(7);
	if (out.udata != (void *)0x1234 || out.data != 1) e(8);
	if (out.ext[0] != 0 || out.ext[1] != 0) e(9);
	if (out.ext[2] != 33 || out.ext[3] != 44) e(10);

	EV_SET(&kev, p[0], EVFILT_FS, EV_ADD, 0, 0, NULL);
	if (kevent(kq, &kev, 1, NULL, 0, NULL) != -1 || errno != EINVAL) e(11);

	close(p[0]);
	close(p[1]);
	close(kq);
}

static void
test203b(void)
{
	struct kevent50 kev, out[2];
	int kq, p[2];

	subtest = 2;

	if (sizeof(struct kevent50) != 40) e(1);
	if ((kq = kqueue()) < 0) e(2);
	if (pipe(p) != 0) e(3);
	memset(&kev, 0, sizeof(kev));
	kev.ident = p[0];
	kev.filter = EVFILT_READ;
	kev.flags = EV_ADD;
	kev.udata = (void *)0x5678;
	if (raw_kevent(kq, &kev, 1, NULL, 0, 0) != 0) e(4);
	if (write(p[1], "yz", 2) != 2) e(5);
	memset(out, 0xa5, sizeof(out));
	if (raw_kevent(kq, NULL, 0, out, 2, 0) != 1) e(6);
	if (out[0].ident != (uintptr_t)p[0] || out[0].filter != EVFILT_READ)
		e(7);
	if (out[0].udata != (void *)0x5678 || out[0].data != 2) e(8);
	/* The second slot is past the one event: untouched. */
	if (out[1].filter != 0xa5a5a5a5) e(9);
	close(p[0]);
	close(p[1]);
	close(kq);
}

static void
test203c(void)
{
	char buf[256];
	int kq;

	subtest = 3;

	if ((kq = kqueue()) < 0) e(1);
	errno = 0;
	if (raw_kevent(kq, NULL, 0, buf, 1, 56) != -1 || errno != EINVAL)
		e(2);
	close(kq);
}

int
main(int argc, char **argv)
{

	start(203);

	test203a();
	test203b();
	test203c();

	quit();
	return 0;
}
