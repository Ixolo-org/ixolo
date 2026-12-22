/*
 * POSIX semaphores that more than one process uses, for the IPC server: named
 * ones (sem_open and co.) and unnamed ones in shared memory (sem_init with a
 * nonzero pshared).  A process-private unnamed semaphore never comes here;
 * libpthread keeps it on a mutex and a condition variable.
 *
 * As for message queues (mqueue.c), libpthread's sem_open() opens a token
 * file under /var/sem for the semaphore's name, its permissions and its
 * identity, and the token's (dev, ino) keys the semaphore held here.  The
 * token's descriptor is closed at once: a semaphore is known by its id, which
 * libpthread keeps in the sem_t, so that it works in any process that has the
 * sem_t, through fork() or shared memory.
 *
 * sem_wait() on a semaphore at zero blocks the caller until a sem_post() for
 * it (the longest waiting first), its timeout passes, or a signal interrupts
 * it (PM process events, as for semop: EINTR, or a restart under SA_RESTART).
 * Semaphores are not reference counted, as VFS does not tell us about exits
 * from shared memory, nor does libpthread about sem_close() in a process that
 * exits.  A named semaphore lives until sem_unlink(), then until its slot is
 * needed while nobody is blocked on it; an unnamed one until sem_destroy().
 *
 * The server keeps a descriptor for a named semaphore's token only while the
 * token has its name: once unlinked, the semaphore is known by its id alone,
 * and a new token may have the old one's inode number.  So the descriptors
 * the server may hold (OPEN_MAX, shared with the message queues) bound only
 * the named semaphores that still have a name, not those a program unlinks
 * as soon as it has them open (Python's multiprocessing does).
 *
 * As for psync.c, a semaphore has a random key besides its id (the slot),
 * which every call but open and unlink must give, and a user other than
 * root has at most PSEM_UID_MAX of them.
 */
#include "inc.h"

#include <limits.h>

/* Semaphores in the system: ids 1 to PSEM_MAX. */
#define PSEM_MAX	((1 << IPC_PSEM_ID_BITS) - 1)
#define PSEM_UID_MAX	IPC_PSEM_UID_MAX /* of one user but root */
/* Named ones with a name: a descriptor each, of the server's OPEN_MAX (255),
 * which the message queues (MQ_MAX: 64) share. */
#define PSEM_NAMED_MAX	176

struct psem {
	int		used;
	int		named;
	int		unlinked;
	uint64_t	dev;		/* named: the token file */
	uint64_t	ino;
	int		lfd;		/* named, not unlinked: ours for it, pins
					 * its inode; else -1 */
	uint64_t	key;		/* random, IPC_PSEM_KEY_BITS */
	uid_t		uid;		/* the creator's, for PSEM_UID_MAX */
	unsigned int	value;		/* at most INT_MAX: sem_getvalue() */
};

/* A process blocked in sem_wait(), by process slot. */
struct psemwait {
	struct psem	*ps;		/* NULL: none */
	endpoint_t	endpt;
	unsigned long	seq;		/* arrival order */
	int		timed;
	struct ipc_deadline dl;		/* timed: when it times out */
	minix_timer_t	tmr;
};

static struct psem psem_list[PSEM_MAX];
static struct psemwait psem_wait[NR_PROCS];
static unsigned long psem_seq;
static int psem_timers_ready;

static void
psem_init(void)
{
	int i;

	if (psem_timers_ready)
		return;
	for (i = 0; i < NR_PROCS; i++)
		init_timer(&psem_wait[i].tmr);
	psem_timers_ready = 1;
}

/*
 * Do we need PM's process events (any semaphore there)?  Never subscribe
 * from do_psem_wait() on: that would be too late for a signal or an exit
 * PM is already handling for the caller (see pm/event.c and update_sub()).
 */
static void
psem_update_sub(void)
{
	int i, want = 0;

	for (i = 0; i < PSEM_MAX && !want; i++)
		if (psem_list[i].used)
			want = 1;
	update_psem_sub(want);
}

/* The id of a semaphore, its slot (1 to PSEM_MAX), with its key in the reply:
 * a new key comes with each use of the slot. */
static int
psem_id(struct psem *ps, message *m)
{

	memset(&m->m_lc_ipc_psem, 0, sizeof(m->m_lc_ipc_psem));
	m->m_lc_ipc_psem.key = ps->key;
	return (int)(ps - psem_list + 1);
}

/* The semaphore named by a request, or NULL if the id or the key is wrong. */
static struct psem *
psem_lookup(const message *m)
{
	struct psem *ps;
	int id = m->m_lc_ipc_psem.id;

	if (id <= 0 || id > PSEM_MAX)
		return NULL;
	ps = &psem_list[id - 1];
	if (!ps->used || ps->key != m->m_lc_ipc_psem.key)
		return NULL;
	return ps;
}

static int
psem_has_waiters(struct psem *ps)
{
	int i;

	for (i = 0; i < NR_PROCS; i++)
		if (psem_wait[i].ps == ps)
			return 1;
	return 0;
}

static void
psem_free(struct psem *ps)
{

	assert(!psem_has_waiters(ps));
	if (ps->named && ps->lfd >= 0)
		(void)close(ps->lfd);
	memset(ps, 0, sizeof(*ps));
}

/* A named semaphore's token has lost its name: from now on the semaphore is
 * known by its id only, and its token's inode may go to a new file. */
static void
psem_forget_name(struct psem *ps)
{

	assert(ps->named);
	ps->unlinked = 1;
	if (ps->lfd >= 0)
		(void)close(ps->lfd);
	ps->lfd = -1;
	ps->dev = ps->ino = 0;
}

/* The named semaphores that still have a name, after letting go of those
 * whose token has lost it (removed by other means than sem_unlink()). */
static int
psem_named_count(void)
{
	int i, n;

	for (i = n = 0; i < PSEM_MAX; i++) {
		if (!psem_list[i].used || !psem_list[i].named ||
		    psem_list[i].unlinked)
			continue;
		if (ipc_token_unlinked(psem_list[i].lfd))
			psem_forget_name(&psem_list[i]);
		else
			n++;
	}
	return n;
}

/* A free slot, making room if need be: unlinked named semaphores that nobody
 * is blocked on go. */
static struct psem *
psem_alloc(unsigned int value, uid_t uid)
{
	struct psem *ps;
	int i, mine;

	if (uid != 0) {
		for (i = mine = 0; i < PSEM_MAX; i++)
			if (psem_list[i].used && !psem_list[i].unlinked &&
			    psem_list[i].uid == uid)
				mine++;
		if (mine >= PSEM_UID_MAX)
			return NULL;
	}
	for (i = 0; i < PSEM_MAX && psem_list[i].used; i++)
		;
	if (i == PSEM_MAX) {
		for (i = 0; i < PSEM_MAX; i++)
			if (psem_list[i].used && psem_list[i].named &&
			    (psem_list[i].unlinked ||
			    ipc_token_unlinked(psem_list[i].lfd)) &&
			    !psem_has_waiters(&psem_list[i]))
				psem_free(&psem_list[i]);
		for (i = 0; i < PSEM_MAX && psem_list[i].used; i++)
			;
		if (i == PSEM_MAX) {
			psem_update_sub();
			return NULL;
		}
	}
	ps = &psem_list[i];
	memset(ps, 0, sizeof(*ps));
	ps->lfd = -1;
	ps->used = 1;
	ps->uid = uid;
	do
		ps->key = ipc_key64() & IPC_PSEM_KEY_MASK;
	while (ps->key == 0);
	ps->value = value;
	psem_update_sub();
	return ps;
}

static void
psem_reply(struct psemwait *w, int r)
{
	message m;

	if (w->timed)
		cancel_timer(&w->tmr);
	memset(&m, 0, sizeof(m));
	m.m_type = r;
	ipc_sendnb(w->endpt, &m);
	w->ps = NULL;
}

static void
psem_timeout(int arg)
{
	struct psemwait *w;
	clock_t ticks;

	if (arg < 0 || arg >= NR_PROCS)
		return;
	w = &psem_wait[arg];
	if (w->ps == NULL)
		return;
	if ((ticks = ipc_deadline_ticks(&w->dl)) > 0) {	/* not yet */
		set_timer(&w->tmr, ticks, psem_timeout, arg);
		return;
	}
	w->timed = 0;				/* the timer is gone already */
	psem_reply(w, ETIMEDOUT);
}

/*
 * sem_open(): the semaphore of the token file the caller has open (for
 * reading and writing, as POSIX wants for a semaphore) as 'fd', made if need
 * be.  The token's inode is pinned while its semaphore lives (ps->lfd), so a
 * semaphore with its dev and ino is this file's, never an older one's.
 */
int
do_psem_open(message *m)
{
	struct psem *ps;
	uint64_t dev, ino;
	int i, named, acc, lfd, r;

	psem_init();
	if ((r = ipc_token(m->m_source, m->m_lc_ipc_psem.fd, &dev, &ino, &acc,
	    &lfd)) != OK)
		return r;
	if (acc != O_RDWR) {
		(void)close(lfd);
		return EACCES;
	}
	for (i = named = 0, ps = NULL; i < PSEM_MAX; i++) {
		if (!psem_list[i].used || !psem_list[i].named ||
		    psem_list[i].unlinked)
			continue;
		named++;
		if (psem_list[i].dev == dev && psem_list[i].ino == ino)
			ps = &psem_list[i];
	}
	if (ps != NULL) {
		(void)close(lfd);
		return psem_id(ps, m);
	}
	r = OK;
	if (!(m->m_lc_ipc_psem.flags & IPC_PSEM_CREAT))
		r = ENOENT;
	else if (m->m_lc_ipc_psem.value > INT_MAX)
		r = EINVAL;
	else if ((named >= PSEM_NAMED_MAX &&
	    psem_named_count() >= PSEM_NAMED_MAX) ||
	    (ps = psem_alloc(m->m_lc_ipc_psem.value,
	    getnuid(m->m_source))) == NULL)
		r = ENOSPC;
	if (r != OK) {
		(void)close(lfd);
		return r;
	}
	ps->named = 1;
	ps->dev = dev;
	ps->ino = ino;
	ps->lfd = lfd;
	return psem_id(ps, m);
}

int
do_psem_init(message *m)
{
	struct psem *ps;

	psem_init();
	if (m->m_lc_ipc_psem.value > INT_MAX)
		return EINVAL;
	if ((ps = psem_alloc(m->m_lc_ipc_psem.value,
	    getnuid(m->m_source))) == NULL)
		return ENOSPC;
	return psem_id(ps, m);
}

int
do_psem_destroy(message *m)
{
	struct psem *ps;

	psem_init();
	if ((ps = psem_lookup(m)) == NULL || ps->named)
		return EINVAL;
	if (psem_has_waiters(ps))
		return EBUSY;			/* as on NetBSD */
	psem_free(ps);
	psem_update_sub();
	return OK;
}

int
do_psem_unlink(message *m)
{
	int i;

	psem_init();
	/* Only if the token has really lost its name: anyone may send this. */
	for (i = 0; i < PSEM_MAX; i++)
		if (psem_list[i].used && psem_list[i].named &&
		    psem_list[i].dev == m->m_lc_ipc_psem.dev &&
		    psem_list[i].ino == m->m_lc_ipc_psem.ino &&
		    !psem_list[i].unlinked &&
		    ipc_token_unlinked(psem_list[i].lfd))
			psem_forget_name(&psem_list[i]); /* lives on while used */
	return OK;
}

/*
 * Take the semaphore, or block the caller until it can: fail with EAGAIN for
 * sem_trywait(), ETIMEDOUT when the timeout has passed, and EINVAL for an
 * invalid timeout (only when the call would block, as POSIX has it).
 */
int
do_psem_wait(message *m)
{
	struct psem *ps;
	struct psemwait *w;
	struct ipc_deadline dl;
	clock_t ticks;
	int r;

	psem_init();
	if ((ps = psem_lookup(m)) == NULL)
		return EINVAL;
	if (ps->value > 0) {
		ps->value--;
		return OK;
	}
	if (m->m_lc_ipc_psem.flags & IPC_PSEM_TRY)
		return EAGAIN;

	w = &psem_wait[_ENDPOINT_P(m->m_source)];
	ticks = 0;
	if (m->m_lc_ipc_psem.flags & IPC_PSEM_TIMED) {
		if ((r = ipc_deadline(1, m->m_lc_ipc_psem.tv_sec,
		    m->m_lc_ipc_psem.tv_nsec, &dl)) != OK)
			return r;
		if ((ticks = ipc_deadline_ticks(&dl)) == 0)
			return ETIMEDOUT;
	}

	w->ps = ps;
	w->endpt = m->m_source;
	w->seq = ++psem_seq;
	w->timed = (ticks > 0);
	if (w->timed)
		w->dl = dl;
	if (w->timed)
		set_timer(&w->tmr, ticks, psem_timeout,
		    (int)_ENDPOINT_P(m->m_source));
	return SUSPEND;
}

int
do_psem_post(message *m)
{
	struct psem *ps;
	struct psemwait *w, *best = NULL;
	int i;

	psem_init();
	if ((ps = psem_lookup(m)) == NULL)
		return EINVAL;

	/* A waiter is there only while the value is zero: it takes the post. */
	for (i = 0; i < NR_PROCS; i++) {
		w = &psem_wait[i];
		if (w->ps == ps && (best == NULL || w->seq < best->seq))
			best = w;
	}
	if (best != NULL) {
		psem_reply(best, OK);
		return OK;
	}
	if (ps->value >= INT_MAX)
		return EOVERFLOW;
	ps->value++;
	return OK;
}

int
do_psem_getvalue(message *m)
{
	struct psem *ps;

	psem_init();
	if ((ps = psem_lookup(m)) == NULL)
		return EINVAL;
	return (int)ps->value;
}

/*
 * PM told us about a process being signaled or exiting.  A blocked sem_wait()
 * is cancelled: with EINTR for a signal, or ERESTARTSYS if its handler has
 * SA_RESTART ('restart'), as for a private semaphore and as on Linux and
 * FreeBSD: libc makes the same call again once the handler has run, with the
 * same absolute time, and the caller waits on, behind those who came
 * meanwhile.  Without reply for an exit.
 */
void
psem_process_event(endpoint_t endpt, int has_exited, int restart)
{
	struct psemwait *w;
	unsigned int slot;

	slot = _ENDPOINT_P(endpt);
	if (slot >= NR_PROCS)
		return;
	w = &psem_wait[slot];
	if (w->ps != NULL && w->endpt == endpt) {
		if (has_exited) {
			if (w->timed)
				cancel_timer(&w->tmr);
			w->ps = NULL;
		} else
			psem_reply(w, restart ? ERESTARTSYS : EINTR);
	}
}
