/*	System V message queues - msgget(2) and co.			*/
/*
 * The IPC server keeps the queues (minix/servers/ipc/msg.c).  msgsnd() and
 * msgrcv() are cancellation points: libpthread wraps _sys_msgsnd() and
 * _sys_msgrcv(), as it does the POSIX queue calls.
 */

#include <sys/cdefs.h>
#include <lib.h>
#include "namespace.h"

#include <minix/rs.h>

#include <sys/types.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <errno.h>
#include <string.h>

ssize_t _sys_msgrcv(int, void *, size_t, long, int);
int _sys_msgsnd(int, const void *, size_t, int);

static int
get_ipc_endpt(endpoint_t *pt)
{

	if (minix_rs_lookup("ipc", pt) != 0) {
		errno = ENOSYS;
		return -1;
	}
	return 0;
}

int
msgget(key_t key, int msgflg)
{
	message m;
	endpoint_t ipc_pt;
	int r;

	if (get_ipc_endpt(&ipc_pt) != 0)
		return -1;

	memset(&m, 0, sizeof(m));
	m.m_lc_ipc_msgget.key = key;
	m.m_lc_ipc_msgget.flag = msgflg;

	if ((r = _syscall(ipc_pt, IPC_MSGGET, &m)) != 0)
		return r;
	return m.m_lc_ipc_msgget.retid;
}

/* <sys/msg.h> renames msgctl() to __msgctl50 (the 64-bit time_t ABI). */
int
msgctl(int msqid, int cmd, struct msqid_ds *buf)
{
	message m;
	endpoint_t ipc_pt;

	if (get_ipc_endpt(&ipc_pt) != 0)
		return -1;

	memset(&m, 0, sizeof(m));
	m.m_lc_ipc_msgctl.id = msqid;
	m.m_lc_ipc_msgctl.cmd = cmd;
	m.m_lc_ipc_msgctl.buf = (vir_bytes)buf;

	return _syscall(ipc_pt, IPC_MSGCTL, &m);
}

int
_sys_msgsnd(int msqid, const void *msgp, size_t msgsz, int msgflg)
{
	message m;
	endpoint_t ipc_pt;

	if (get_ipc_endpt(&ipc_pt) != 0)
		return -1;

	memset(&m, 0, sizeof(m));
	m.m_lc_ipc_msgio.id = msqid;
	m.m_lc_ipc_msgio.buf = (vir_bytes)msgp;
	m.m_lc_ipc_msgio.len = msgsz;
	m.m_lc_ipc_msgio.flag = msgflg;

	return _syscall(ipc_pt, IPC_MSGSND, &m);
}

ssize_t
_sys_msgrcv(int msqid, void *msgp, size_t msgsz, long msgtyp, int msgflg)
{
	message m;
	endpoint_t ipc_pt;
	int r;

	if (get_ipc_endpt(&ipc_pt) != 0)
		return -1;

	memset(&m, 0, sizeof(m));
	m.m_lc_ipc_msgio.id = msqid;
	m.m_lc_ipc_msgio.buf = (vir_bytes)msgp;
	m.m_lc_ipc_msgio.len = msgsz;
	m.m_lc_ipc_msgio.type = msgtyp;
	m.m_lc_ipc_msgio.flag = msgflg;

	if ((r = _syscall(ipc_pt, IPC_MSGRCV, &m)) != 0)
		return r;
	return (ssize_t)m.m_lc_ipc_msgio.len;
}

#ifdef __weak_alias
__weak_alias(msgsnd, _sys_msgsnd)
__weak_alias(_msgsnd, _sys_msgsnd)
__weak_alias(msgrcv, _sys_msgrcv)
__weak_alias(_msgrcv, _sys_msgrcv)
#endif
