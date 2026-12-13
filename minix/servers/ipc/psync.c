/*
 * Wait queues for libpthread's process-shared objects: mutexes, condition
 * variables, rwlocks and barriers with PTHREAD_PROCESS_SHARED.  The object
 * itself, its lock word and counters, lives in memory the processes share;
 * only the threads blocked on it are kept here, as a futex does.
 *
 * An object gets an id here when it is initialized, which libpthread keeps
 * in it, so that it is the same object in every process that maps it,
 * wherever it is mapped, and also after its page has been swapped out and
 * back in.  A wait names the object, one of its queues ('chan') and a 32-bit
 * word in the caller's memory: it blocks only while the word still holds the
 * value the caller saw, so that a wake that came after the caller looked at
 * the word but before its wait got here is not lost.  It ends with a wake on
 * that queue (the longest waiting first), its timeout (ETIMEDOUT), or a
 * signal (PM process events, EINTR, as for semop); libpthread then looks at
 * the word again.
 *
 * As for semaphores (psem.c) nothing counts the users of an object: it lives
 * until its pthread_*_destroy().
 *
 * The id alone is easy to guess, so an object also gets a random 64-bit key,
 * which libpthread keeps next to the id and every call must give: having
 * the object's memory mapped is what lets a process use it.  The objects
 * of a user other than root are limited to PSYNC_UID_MAX, so that one user
 * cannot take all the slots.
 */
#include "inc.h"

#include <limits.h>

#define PSYNC_MAX	4096		/* objects in the system */
#define PSYNC_UID_MAX	(PSYNC_MAX / 4)	/* objects of one user but root */

struct psyncwait;

struct psync {
	TAILQ_HEAD(, psyncwait) waiters;	/* all channels, oldest first */
	int		used;
	unsigned int	gen;		/* bumped when the slot is reused */
	uint64_t	key;		/* random: the caller must know it */
	uid_t		uid;		/* the creator's, for PSYNC_UID_MAX */
};

/* A thread blocked in a wait, by process slot. */
struct psyncwait {
	struct psync	*ps;		/* NULL: none */
	TAILQ_ENTRY(psyncwait) link;	/* on ps->waiters */
	int		chan;
	endpoint_t	endpt;
	int		timed;
	struct ipc_deadline dl;		/* timed: when it times out */
	minix_timer_t	tmr;
};

static struct psync psync_list[PSYNC_MAX];
static struct psyncwait psync_wait[NR_PROCS];
static int psync_timers_ready;

static void
psync_init(void)
{
	int i;

	if (psync_timers_ready)
		return;
	for (i = 0; i < NR_PROCS; i++)
		init_timer(&psync_wait[i].tmr);
	psync_timers_ready = 1;
}

/*
 * Do we need PM's process events (any object there)?  Never subscribe from
 * do_psync_wait() on: that would be too late for a signal or an exit PM is
 * already handling for the caller (see pm/event.c and update_sub()).
 */
static void
psync_update_sub(void)
{
	int i, want = 0;

	for (i = 0; i < PSYNC_MAX && !want; i++)
		if (psync_list[i].used)
			want = 1;
	update_psync_sub(want);
}

/* The id of an object: positive, and not that of an earlier one in the same
 * slot. */
static int
psync_id(struct psync *ps)
{

	return (int)(((ps->gen & 0x7fff) << 16) | (ps - psync_list + 1));
}

/* The object named by a request, or NULL if the id or the key is wrong. */
static struct psync *
psync_lookup(const message *m)
{
	struct psync *ps;
	int id = m->m_lc_ipc_psync.id;
	int ix = (id & 0xffff) - 1;

	if (id <= 0 || ix < 0 || ix >= PSYNC_MAX)
		return NULL;
	ps = &psync_list[ix];
	if (!ps->used || psync_id(ps) != id ||
	    ps->key != m->m_lc_ipc_psync.key)
		return NULL;
	return ps;
}

static int
psync_has_waiters(struct psync *ps)
{

	return !TAILQ_EMPTY(&ps->waiters);
}

/* The wait is over: off the queue, without the timer. */
static void
psync_unwait(struct psyncwait *w)
{

	if (w->timed)
		cancel_timer(&w->tmr);
	TAILQ_REMOVE(&w->ps->waiters, w, link);
	w->ps = NULL;
}

static void
psync_reply(struct psyncwait *w, int r)
{
	message m;

	psync_unwait(w);
	memset(&m, 0, sizeof(m));
	m.m_type = r;
	ipc_sendnb(w->endpt, &m);
}

static void
psync_timeout(int arg)
{
	struct psyncwait *w;
	clock_t ticks;

	if (arg < 0 || arg >= NR_PROCS)
		return;
	w = &psync_wait[arg];
	if (w->ps == NULL)
		return;
	if ((ticks = ipc_deadline_ticks(&w->dl)) > 0) {	/* not yet */
		set_timer(&w->tmr, ticks, psync_timeout, arg);
		return;
	}
	w->timed = 0;				/* the timer is gone already */
	psync_reply(w, ETIMEDOUT);
}

int
do_psync_init(message *m)
{
	struct psync *ps;
	unsigned int gen;
	uid_t uid;
	int i, free_ix, mine;

	psync_init();
	uid = getnuid(m->m_source);
	free_ix = -1;
	mine = 0;
	for (i = 0; i < PSYNC_MAX; i++) {
		if (!psync_list[i].used) {
			if (free_ix < 0)
				free_ix = i;
		} else if (psync_list[i].uid == uid)
			mine++;
	}
	/* pthread_mutex_init() and co. say EAGAIN for both. */
	if (free_ix < 0 || (uid != 0 && mine >= PSYNC_UID_MAX))
		return EAGAIN;
	ps = &psync_list[free_ix];
	gen = ps->gen;
	memset(ps, 0, sizeof(*ps));
	ps->gen = gen;
	TAILQ_INIT(&ps->waiters);
	ps->used = 1;
	ps->uid = uid;
	ps->key = ipc_key64();
	psync_update_sub();
	memset(&m->m_lc_ipc_psync, 0, sizeof(m->m_lc_ipc_psync));
	m->m_lc_ipc_psync.key = ps->key;		/* in the reply */
	return psync_id(ps);
}

int
do_psync_destroy(message *m)
{
	struct psync *ps;

	psync_init();
	if ((ps = psync_lookup(m)) == NULL)
		return EINVAL;
	if (psync_has_waiters(ps))
		return EBUSY;
	ps->used = 0;
	ps->gen++;
	psync_update_sub();
	return OK;
}

/*
 * Block the caller while the word at 'addr' holds 'expected': EAGAIN at once
 * if it does not, ETIMEDOUT when the timeout has passed, and EINVAL for an
 * invalid timeout (only when the call would block, as POSIX has it for the
 * calls that come here).
 */
int
do_psync_wait(message *m)
{
	struct psync *ps;
	struct psyncwait *w;
	struct ipc_deadline dl;
	clock_t ticks;
	uint32_t word;
	int r;

	psync_init();
	if ((ps = psync_lookup(m)) == NULL)
		return EINVAL;

	/* Nothing can change the word between this look and the wait: a wake
	 * comes here after the word has changed, so after this call. */
	if (sys_datacopy(m->m_source, (vir_bytes)m->m_lc_ipc_psync.addr, SELF,
	    (vir_bytes)&word, sizeof(word)) != OK)
		return EFAULT;
	if (word != m->m_lc_ipc_psync.expected)
		return EAGAIN;

	ticks = 0;
	if (m->m_lc_ipc_psync.flags & IPC_PSYNC_TIMED) {
		if ((r = ipc_deadline(
		    !(m->m_lc_ipc_psync.flags & IPC_PSYNC_MONO),
		    m->m_lc_ipc_psync.tv_sec, m->m_lc_ipc_psync.tv_nsec,
		    &dl)) != OK)
			return r;
		if ((ticks = ipc_deadline_ticks(&dl)) == 0)
			return ETIMEDOUT;
	}

	w = &psync_wait[_ENDPOINT_P(m->m_source)];
	w->ps = ps;
	w->chan = m->m_lc_ipc_psync.chan;
	w->endpt = m->m_source;
	w->timed = (ticks > 0);
	TAILQ_INSERT_TAIL(&ps->waiters, w, link);
	if (w->timed) {
		w->dl = dl;
		set_timer(&w->tmr, ticks, psync_timeout,
		    (int)_ENDPOINT_P(m->m_source));
	}
	return SUSPEND;
}

/* Wake up to 'count' of the threads on a queue, the longest waiting first;
 * the result is how many. */
int
do_psync_wake(message *m)
{
	struct psync *ps;
	struct psyncwait *w, *next;
	int n, count, chan;

	psync_init();
	if ((ps = psync_lookup(m)) == NULL)
		return EINVAL;
	count = m->m_lc_ipc_psync.count;
	chan = m->m_lc_ipc_psync.chan;

	n = 0;
	for (w = TAILQ_FIRST(&ps->waiters); w != NULL && n < count; w = next) {
		next = TAILQ_NEXT(w, link);
		if (w->chan == chan) {
			psync_reply(w, OK);
			n++;
		}
	}
	return n;
}

/*
 * PM told us about a process being signaled or exiting.  A blocked wait is
 * cancelled: with EINTR for a signal, without reply for an exit.
 */
void
psync_process_event(endpoint_t endpt, int has_exited)
{
	struct psyncwait *w;
	unsigned int slot;

	slot = _ENDPOINT_P(endpt);
	if (slot >= NR_PROCS)
		return;
	w = &psync_wait[slot];
	if (w->ps != NULL && w->endpt == endpt) {
		if (has_exited)
			psync_unwait(w);
		else
			psync_reply(w, EINTR);
	}
}
