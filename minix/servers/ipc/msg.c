/*
 * System V message queues (msgget, msgsnd, msgrcv, msgctl) for the IPC
 * server.
 *
 * A queue holds its messages in arrival order, each with its type and its
 * text.  A queue's msg_qbytes bounds the bytes of text in it and, as on
 * Linux, the number of messages in it, so that empty messages cannot fill
 * the server's memory either; there is also a system-wide bound on messages
 * (MSG_TQL).  Every queue's msg_qbytes is at most MSG_MNB, so the text in the
 * system is bounded by MSG_MNI times MSG_MNB.
 *
 * A send that does not fit, or a receive that finds no message of the type
 * it asks for, blocks the caller unless it passed IPC_NOWAIT.  Blocked
 * callers wait on one list in arrival order and are retried, in that order,
 * whenever a queue changes: the system-wide bound means that a receive on
 * one queue can let a send on another go on.  A blocked call ends with EIDRM
 * when its queue is removed, and with EINTR when the caller is signaled (PM
 * process events, as for semop): msgsnd and msgrcv are never restarted.
 */
#include "inc.h"

#include <sys/msg.h>
#include <limits.h>

#define MSG_MNI		64		/* queues in the system */
#define MSG_MAX		16384		/* bytes of text in a message */
#define MSG_MNB		16384		/* default and largest msg_qbytes */
#define MSG_TQL		4096		/* messages in the system */
#define MSG_SSZ		8		/* reported only: see msginfo */

struct msgent {
	TAILQ_ENTRY(msgent) next;
	long		type;
	size_t		len;
	char		data[];
};

struct msq {
	int		used;
	struct msqid_ds	ds;		/* the private fields stay zero */
	TAILQ_HEAD(, msgent) msgs;
	size_t		cbytes;		/* bytes of text queued */
};

/* A process blocked in msgsnd() or msgrcv(), by process slot. */
#define OP_NONE		0
#define OP_SEND		1
#define OP_RECEIVE	2
struct msgwait {
	int		op;
	endpoint_t	endpt;
	pid_t		pid;		/* its process's, for msg_lspid/lrpid */
	struct msq	*q;
	vir_bytes	buf;		/* the caller's struct msgbuf */
	size_t		len;		/* send: the text; receive: room for it */
	long		type;		/* send: mtype; receive: msgtyp */
	int		flag;
	TAILQ_ENTRY(msgwait) next;
};

static struct msq msq_list[MSG_MNI];
static unsigned int msq_count;		/* queues in use */
static unsigned int msg_total;		/* messages in all queues */
static struct msgwait msg_wait[NR_PROCS];
static TAILQ_HEAD(, msgwait) msg_waiters = TAILQ_HEAD_INITIALIZER(msg_waiters);

static struct msq *
msq_find_key(key_t key)
{
	int i;

	for (i = 0; i < MSG_MNI; i++)
		if (msq_list[i].used && msq_list[i].ds.msg_perm._key == key)
			return &msq_list[i];
	return NULL;
}

static struct msq *
msq_find_id(int id)
{
	struct msq *q;
	unsigned int i;

	i = IPCID_TO_IX(id);
	if (id < 0 || i >= MSG_MNI)
		return NULL;
	q = &msq_list[i];
	if (!q->used || q->ds.msg_perm._seq != IPCID_TO_SEQ(id))
		return NULL;
	return q;
}

/* Is 'uid' the queue's owner or creator, or root? */
static int
msq_owner(struct msq *q, uid_t uid)
{

	return uid == 0 || uid == q->ds.msg_perm.uid ||
	    uid == q->ds.msg_perm.cuid;
}

/* Wake a blocked caller with a reply. */
static void
msg_reply(struct msgwait *w, int r, size_t len)
{
	message m;

	TAILQ_REMOVE(&msg_waiters, w, next);
	w->op = OP_NONE;
	w->q = NULL;
	if (r == EDONTREPLY)
		return;
	memset(&m, 0, sizeof(m));
	m.m_type = r;
	m.m_lc_ipc_msgio.len = len;
	ipc_sendnb(w->endpt, &m);
}

/*
 * The first message on 'q' a receive for 'type' takes, or NULL: the first
 * of all for 0, the first of that type for a positive type, and the first of
 * the lowest type up to -type for a negative one.
 */
static struct msgent *
msg_match(struct msq *q, long type)
{
	struct msgent *e, *best;
	unsigned long lim;

	if (type == 0)
		return TAILQ_FIRST(&q->msgs);
	if (type > 0) {
		TAILQ_FOREACH(e, &q->msgs, next)
			if (e->type == type)
				return e;
		return NULL;
	}
	lim = -(unsigned long)type;		/* LONG_MIN too */
	best = NULL;
	TAILQ_FOREACH(e, &q->msgs, next)
		if ((unsigned long)e->type <= lim &&
		    (best == NULL || e->type < best->type))
			best = e;
	return best;
}

/*
 * Try to queue a message whose text is 'len' bytes at the caller's 'buf'
 * (after the mtype): OK, an error, or SUSPEND when it does not fit now.
 */
static int
msg_try_send(struct msq *q, endpoint_t endpt, pid_t pid, vir_bytes buf,
	size_t len, long type, int waiter)
{
	struct msgent *e;
	int r;

	/* IPC_SET may have shrunk the queue below a blocked sender's
	 * message, which could then never fit. */
	if (len > q->ds.msg_qbytes)
		return EINVAL;
	if (q->cbytes + len > q->ds.msg_qbytes ||
	    q->ds.msg_qnum >= q->ds.msg_qbytes || msg_total >= MSG_TQL)
		return SUSPEND;
	if (waiter && getnlivepid(endpt) < 0)
		return EDONTREPLY;		/* see msg_run() */
	if ((e = malloc(sizeof(*e) + len)) == NULL)
		return ENOMEM;
	if (len > 0 && (r = sys_datacopy(endpt, buf + sizeof(long), SELF,
	    (vir_bytes)e->data, len)) != OK) {
		free(e);
		return r;
	}
	e->type = type;
	e->len = len;
	TAILQ_INSERT_TAIL(&q->msgs, e, next);
	q->cbytes += len;
	q->ds.msg_qnum++;
	q->ds.msg_lspid = pid;
	q->ds.msg_stime = clock_time(NULL);
	msg_total++;
	return OK;
}

/*
 * Try to take a message of 'type' off 'q' for a receive with room for 'len'
 * bytes of text at the caller's 'buf': OK with the length in '*gotp', an
 * error, or SUSPEND when there is none.  A message too long for the room is
 * E2BIG and stays, unless MSG_NOERROR truncates it.
 */
static int
msg_try_receive(struct msq *q, endpoint_t endpt, pid_t pid, vir_bytes buf,
	size_t len, long type, int flag, int waiter, size_t *gotp)
{
	struct msgent *e;
	size_t n;
	int r;

	if ((e = msg_match(q, type)) == NULL)
		return SUSPEND;
	if (e->len > len && !(flag & MSG_NOERROR))
		return E2BIG;
	if (waiter && getnlivepid(endpt) < 0)
		return EDONTREPLY;		/* see msg_run() */
	n = MIN(e->len, len);
	if ((r = sys_datacopy(SELF, (vir_bytes)&e->type, endpt, buf,
	    sizeof(long))) != OK)
		return r;			/* the message stays */
	if (n > 0 && (r = sys_datacopy(SELF, (vir_bytes)e->data, endpt,
	    buf + sizeof(long), n)) != OK)
		return r;
	TAILQ_REMOVE(&q->msgs, e, next);
	q->cbytes -= e->len;
	q->ds.msg_qnum--;
	q->ds.msg_lrpid = pid;
	q->ds.msg_rtime = clock_time(NULL);
	msg_total--;
	free(e);
	*gotp = n;
	return OK;
}

/*
 * Something changed: let blocked callers go on while they can, oldest first.
 * Each completion can let others go on, so go round until none does.
 *
 * A blocked caller may be a process that is exiting: PM tells its parent
 * before it tells us (see exit_proc()), and the parent may then send to the
 * queue.  The process is still there, so a receive would take the message
 * into a process that is gone, and a send would add one from a process that
 * the parent saw die before it.  So before a blocked call completes, ask PM;
 * the exit event that is on its way then finds nothing left to do.
 */
static void
msg_run(void)
{
	struct msgwait *w, *wnext;
	size_t got;
	int r, progress;

	do {
		progress = 0;
		TAILQ_FOREACH_SAFE(w, &msg_waiters, next, wnext) {
			got = 0;
			if (w->op == OP_SEND)
				r = msg_try_send(w->q, w->endpt, w->pid,
				    w->buf, w->len, w->type, TRUE);
			else
				r = msg_try_receive(w->q, w->endpt, w->pid,
				    w->buf, w->len, w->type, w->flag, TRUE, &got);
			if (r == SUSPEND)
				continue;
			msg_reply(w, r, got);
			if (r == OK)
				progress = 1;
		}
	} while (progress);
}

/* Block the caller of a send or receive that cannot go on now. */
static int
msg_block(message *m, struct msq *q, int op, pid_t pid, long type)
{
	struct msgwait *w;

	if ((unsigned int)_ENDPOINT_P(m->m_source) >= NR_PROCS)
		return EINVAL;			/* not a user process */
	w = &msg_wait[_ENDPOINT_P(m->m_source)];
	/* A call left by an earlier process in this slot: PM reports every
	 * exit before the slot is reused, so this should not happen. */
	if (w->op != OP_NONE)
		msg_reply(w, EDONTREPLY, 0);
	w->op = op;
	w->endpt = m->m_source;
	w->pid = pid;
	w->q = q;
	w->buf = m->m_lc_ipc_msgio.buf;
	w->len = m->m_lc_ipc_msgio.len;
	w->type = type;
	w->flag = m->m_lc_ipc_msgio.flag;
	TAILQ_INSERT_TAIL(&msg_waiters, w, next);
	return SUSPEND;
}

int
do_msgget(message *m)
{
	struct msq *q;
	unsigned int i;
	unsigned short seq;
	key_t key;
	uid_t uid;
	gid_t gid;
	int flag, r;

	key = m->m_lc_ipc_msgget.key;
	flag = m->m_lc_ipc_msgget.flag;

	if (key != IPC_PRIVATE && (q = msq_find_key(key)) != NULL) {
		if ((flag & IPC_CREAT) && (flag & IPC_EXCL))
			return EEXIST;
		if ((flag & 0700) &&
		    !check_perm(&q->ds.msg_perm, m->m_source, flag & 0700))
			return EACCES;
		i = q - msq_list;
	} else {
		if (key != IPC_PRIVATE && !(flag & IPC_CREAT))
			return ENOENT;
		for (i = 0; i < MSG_MNI && msq_list[i].used; i++)
			;
		if (i == MSG_MNI)
			return ENOSPC;

		if ((r = getepinfo(m->m_source, &uid, &gid)) < 0)
			return r;
		q = &msq_list[i];
		seq = q->ds.msg_perm._seq;
		memset(q, 0, sizeof(*q));
		TAILQ_INIT(&q->msgs);
		q->ds.msg_perm._key = key;
		q->ds.msg_perm.cuid = q->ds.msg_perm.uid = uid;
		q->ds.msg_perm.cgid = q->ds.msg_perm.gid = gid;
		q->ds.msg_perm.mode = flag & ACCESSPERMS;
		q->ds.msg_perm._seq = (seq + 1) & 0x7fff;
		q->ds.msg_qbytes = MSG_MNB;
		q->ds.msg_ctime = clock_time(NULL);
		q->used = 1;

		/* PM's process events, for blocked callers, from the first
		 * queue on: see update_sub() for why not only when blocking. */
		if (msq_count++ == 0)
			update_msg_sub(TRUE);
	}

	m->m_lc_ipc_msgget.retid = IXSEQ_TO_IPCID(i, q->ds.msg_perm);
	return OK;
}

static void
msq_remove(struct msq *q)
{
	struct msgwait *w, *wnext;
	struct msgent *e;

	TAILQ_FOREACH_SAFE(w, &msg_waiters, next, wnext)
		if (w->q == q)
			msg_reply(w, EIDRM, 0);
	while ((e = TAILQ_FIRST(&q->msgs)) != NULL) {
		TAILQ_REMOVE(&q->msgs, e, next);
		free(e);
	}
	msg_total -= q->ds.msg_qnum;
	q->used = 0;		/* the slot keeps its _seq for the next one */
	if (--msq_count == 0)
		update_msg_sub(FALSE);
}

int
do_msgctl(message *m)
{
	struct msqid_ds ds;
	struct msq *q;
	uid_t uid;
	int r, cmd;

	cmd = m->m_lc_ipc_msgctl.cmd;
	if ((q = msq_find_id(m->m_lc_ipc_msgctl.id)) == NULL)
		return EINVAL;

	switch (cmd) {
	case IPC_STAT:
		if (!check_perm(&q->ds.msg_perm, m->m_source, IPC_R))
			return EACCES;
		/* memcpy, not assignment, so that the padding in msg_perm is
		 * the zeroes of q->ds and no stack bytes leak out. */
		memcpy(&ds, &q->ds, sizeof(ds));
		ds._msg_cbytes = q->cbytes;
		return sys_datacopy(SELF, (vir_bytes)&ds, m->m_source,
		    m->m_lc_ipc_msgctl.buf, sizeof(ds));

	case IPC_SET:
		if ((r = getepinfo(m->m_source, &uid, NULL)) < 0)
			return r;
		if (!msq_owner(q, uid))
			return EPERM;
		if ((r = sys_datacopy(m->m_source, m->m_lc_ipc_msgctl.buf, SELF,
		    (vir_bytes)&ds, sizeof(ds))) != OK)
			return r;
		/* Only root may raise msg_qbytes; nobody past MSG_MNB, which
		 * NetBSD silently applies instead. */
		if (ds.msg_qbytes > q->ds.msg_qbytes && uid != 0)
			return EPERM;
		if (ds.msg_qbytes > MSG_MNB)
			ds.msg_qbytes = MSG_MNB;
		if (ds.msg_qbytes == 0)
			return EINVAL;
		q->ds.msg_perm.uid = ds.msg_perm.uid;
		q->ds.msg_perm.gid = ds.msg_perm.gid;
		q->ds.msg_perm.mode = ds.msg_perm.mode & ACCESSPERMS;
		q->ds.msg_qbytes = ds.msg_qbytes;
		q->ds.msg_ctime = clock_time(NULL);
		msg_run();			/* there may be more room */
		return OK;

	case IPC_RMID:
		if ((r = getepinfo(m->m_source, &uid, NULL)) < 0)
			return r;
		if (!msq_owner(q, uid))
			return EPERM;
		msq_remove(q);
		msg_run();			/* room in the system */
		return OK;

	default:
		return EINVAL;
	}
}

int
do_msgsnd(message *m)
{
	struct msq *q;
	pid_t pid;
	long type;
	size_t len;
	int r;

	if ((q = msq_find_id(m->m_lc_ipc_msgio.id)) == NULL)
		return EINVAL;
	if (!check_perm(&q->ds.msg_perm, m->m_source, IPC_W))
		return EACCES;
	len = m->m_lc_ipc_msgio.len;
	if (len > MSG_MAX || len > q->ds.msg_qbytes)
		return EINVAL;
	if ((r = sys_datacopy(m->m_source, m->m_lc_ipc_msgio.buf, SELF,
	    (vir_bytes)&type, sizeof(type))) != OK)
		return r;
	if (type < 1)
		return EINVAL;
	if ((pid = getnpid(m->m_source)) < 0)
		return pid;

	r = msg_try_send(q, m->m_source, pid, m->m_lc_ipc_msgio.buf, len,
	    type, FALSE);
	if (r == SUSPEND) {
		if (m->m_lc_ipc_msgio.flag & IPC_NOWAIT)
			return EAGAIN;
		return msg_block(m, q, OP_SEND, pid, type);
	}
	if (r == OK)
		msg_run();			/* a receiver may be waiting */
	return r;
}

int
do_msgrcv(message *m)
{
	struct msq *q;
	pid_t pid;
	size_t got;
	int r;

	if ((q = msq_find_id(m->m_lc_ipc_msgio.id)) == NULL)
		return EINVAL;
	if (!check_perm(&q->ds.msg_perm, m->m_source, IPC_R))
		return EACCES;
	if (m->m_lc_ipc_msgio.len > SSIZE_MAX)
		return EINVAL;
	if ((pid = getnpid(m->m_source)) < 0)
		return pid;

	r = msg_try_receive(q, m->m_source, pid, m->m_lc_ipc_msgio.buf,
	    m->m_lc_ipc_msgio.len, (long)m->m_lc_ipc_msgio.type,
	    m->m_lc_ipc_msgio.flag, FALSE, &got);
	if (r == SUSPEND) {
		if (m->m_lc_ipc_msgio.flag & IPC_NOWAIT)
			return ENOMSG;
		return msg_block(m, q, OP_RECEIVE, pid,
		    (long)m->m_lc_ipc_msgio.type);
	}
	if (r != OK)
		return r;
	m->m_lc_ipc_msgio.len = got;
	msg_run();				/* a sender may be waiting */
	return OK;
}

/*
 * Return message queue information for a remote MIB call on the sysvipc_info
 * node in the kern.ipc subtree, in the form ipcs(1) expects: the msginfo
 * structure, and then one entry for each of msgmni slots, with a msg_qbytes
 * of zero for a slot not in use.
 */
ssize_t
get_msg_mib_info(struct rmib_oldp *oldp)
{
	struct msg_sysctl_info msgsi;
	struct msgid_ds_sysctl *e;
	struct msq *q;
	unsigned int i;
	ssize_t r, off;

	memset(&msgsi, 0, sizeof(msgsi));
	msgsi.msginfo.msgmax = MSG_MAX;
	msgsi.msginfo.msgmni = MSG_MNI;
	msgsi.msginfo.msgmnb = MSG_MNB;
	msgsi.msginfo.msgtql = MSG_TQL;
	msgsi.msginfo.msgssz = MSG_SSZ;
	msgsi.msginfo.msgseg = MSG_MNI * MSG_MNB / MSG_SSZ;

	/* Just the general information, if that is all there is room for. */
	if (rmib_getoldlen(oldp) == sizeof(msgsi.msginfo))
		return rmib_copyout(oldp, 0, &msgsi.msginfo,
		    sizeof(msgsi.msginfo));

	if (oldp == NULL)
		return sizeof(msgsi) + sizeof(msgsi.msgids[0]) * (MSG_MNI - 1);

	off = 0;
	for (i = 0; i < MSG_MNI; i++) {
		q = &msq_list[i];
		e = &msgsi.msgids[0];
		memset(e, 0, sizeof(*e));
		if (q->used) {
			prepare_mib_perm(&e->msg_perm, &q->ds.msg_perm);
			e->msg_qnum = q->ds.msg_qnum;
			e->msg_qbytes = q->ds.msg_qbytes;
			e->_msg_cbytes = q->cbytes;
			e->msg_lspid = q->ds.msg_lspid;
			e->msg_lrpid = q->ds.msg_lrpid;
			e->msg_stime = q->ds.msg_stime;
			e->msg_rtime = q->ds.msg_rtime;
			e->msg_ctime = q->ds.msg_ctime;
		}
		if (off == 0)
			r = rmib_copyout(oldp, off, &msgsi, sizeof(msgsi));
		else
			r = rmib_copyout(oldp, off, e, sizeof(*e));
		if (r < 0)
			return r;
		off += r;
	}
	return off;
}

int
is_msg_nil(void)
{

	return msq_count == 0;
}

/*
 * PM told us about a process being signaled or exiting.  A blocked send or
 * receive is cancelled: with EINTR for a signal, without a reply for an exit.
 */
void
msg_process_event(endpoint_t endpt, int has_exited)
{
	struct msgwait *w;
	unsigned int slot;

	slot = _ENDPOINT_P(endpt);
	if (slot >= NR_PROCS)
		return;
	w = &msg_wait[slot];
	if (w->op == OP_NONE)
		return;
	if (w->endpt != endpt || has_exited)
		msg_reply(w, EDONTREPLY, 0);
	else
		msg_reply(w, EINTR, 0);
}
