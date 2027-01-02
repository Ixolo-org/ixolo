/*	$NetBSD: pthread_cond.c,v 1.78 2025/03/31 14:07:10 riastradh Exp $	*/

/*-
 * Copyright (c) 2001, 2006, 2007, 2008, 2020 The NetBSD Foundation, Inc.
 * All rights reserved.
 *
 * This code is derived from software contributed to The NetBSD Foundation
 * by Nathan J. Williams and Andrew Doran.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE NETBSD FOUNDATION, INC. AND CONTRIBUTORS
 * ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
 * TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE FOUNDATION OR CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

#include <sys/cdefs.h>
__RCSID("$NetBSD: pthread_cond.c,v 1.78 2025/03/31 14:07:10 riastradh Exp $");

/* Need to use libc-private names for atomic operations. */
#include "../../common/lib/libc/atomic/atomic_op_namespace.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <errno.h>
#include <sys/time.h>
#include <sys/types.h>

#include "pthread.h"
#include "pthread_int.h"
#include "reentrant.h"

#define	atomic_load_relaxed(p)						      \
	atomic_load_explicit(p, memory_order_relaxed)

int	_sys___nanosleep50(const struct timespec *, struct timespec *);

int	_pthread_cond_has_waiters_np(pthread_cond_t *);

__weak_alias(pthread_cond_has_waiters_np,_pthread_cond_has_waiters_np)

__strong_alias(__libc_cond_init,pthread_cond_init)
__strong_alias(__libc_cond_signal,pthread_cond_signal)
__strong_alias(__libc_cond_broadcast,pthread_cond_broadcast)
__strong_alias(__libc_cond_wait,pthread_cond_wait)
__strong_alias(__libc_cond_timedwait,pthread_cond_timedwait)
__strong_alias(__libc_cond_destroy,pthread_cond_destroy)

/*
 * A dummy waiter that's used to flag that pthread_cond_signal() is in
 * progress and nobody else should try to modify the waiter list until
 * it completes.
 */
static struct pthread__waiter pthread__cond_dummy;

#ifdef __minix
/*
 * A condition variable attribute keeps no memory of its own: its clock and
 * whether it is process-shared are in ptca_private, CLOCK_REALTIME when
 * nothing has been set.
 */
#define	CONDATTR_CLOCK_SET	0x100
#define	CONDATTR_PSHARED	0x200
#define	CONDATTR_BITS(attr)	((uintptr_t)(attr)->ptca_private)
#define	CONDATTR_CLOCK(attr)	((CONDATTR_BITS(attr) & CONDATTR_CLOCK_SET) ? \
    (clockid_t)(CONDATTR_BITS(attr) & 0xff) : CLOCK_REALTIME)

#define	COND_IS_PSHARED(cond)	\
    __predict_false((cond)->ptc_magic == _PT_COND_PSHARED_MAGIC)
#endif

static clockid_t
pthread_cond_getclock(const pthread_cond_t *cond)
{

	pthread__error(EINVAL, "Invalid condition variable",
	    cond->ptc_magic == _PT_COND_MAGIC);

	return cond->ptc_private ?
	    *(clockid_t *)cond->ptc_private : CLOCK_REALTIME;
}

int
pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr)
{
	if (__predict_false(__uselibcstub))
		return __libc_cond_init_stub(cond, attr);

	pthread__error(EINVAL, "Invalid condition variable attribute",
	    (attr == NULL) || (attr->ptca_magic == _PT_CONDATTR_MAGIC));

#ifdef __minix
	if (attr != NULL && (CONDATTR_BITS(attr) & CONDATTR_PSHARED))
		return pthread__pcond_init(cond, CONDATTR_CLOCK(attr));
#endif
	cond->ptc_magic = _PT_COND_MAGIC;
	cond->ptc_waiters = NULL;
	cond->ptc_mutex = NULL;
#ifdef __minix
	if (attr != NULL && (CONDATTR_BITS(attr) & CONDATTR_CLOCK_SET)) {
#else
	if (attr && attr->ptca_private) {
#endif
		cond->ptc_private = malloc(sizeof(clockid_t));
		if (cond->ptc_private == NULL)
			return errno;
#ifdef __minix
		*(clockid_t *)cond->ptc_private = CONDATTR_CLOCK(attr);
#else
		*(clockid_t *)cond->ptc_private =
		    *(clockid_t *)attr->ptca_private;
#endif
	} else
		cond->ptc_private = NULL;

	return 0;
}


int
pthread_cond_destroy(pthread_cond_t *cond)
{
	if (__predict_false(__uselibcstub))
		return __libc_cond_destroy_stub(cond);

#ifdef __minix
	if (COND_IS_PSHARED(cond))
		return pthread__pcond_destroy(cond);
	PTHREAD__LAZY_MAGIC(&cond->ptc_magic, _PT_COND_MAGIC);
#endif
	pthread__error(EINVAL, "Invalid condition variable",
	    cond->ptc_magic == _PT_COND_MAGIC);
	pthread__error(EBUSY, "Destroying condition variable in use",
	    cond->ptc_waiters == NULL);

	cond->ptc_magic = _PT_COND_DEAD;
	free(cond->ptc_private);

	return 0;
}

#ifdef __minix
static int cond_wait(pthread_cond_t *, pthread_mutex_t *,
    const struct timespec *, int);

int
pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
		       const struct timespec *abstime)
{

	if (__predict_false(__uselibcstub))
		return __libc_cond_timedwait_stub(cond, mutex, abstime);
	if (COND_IS_PSHARED(cond))
		return pthread__pcond_timedwait(cond, mutex, abstime);
	return cond_wait(cond, mutex, abstime, 0);
}

/*
 * As pthread_cond_timedwait() for a private condition variable, but a signal
 * caught meanwhile ends the wait with EINTR, as sem_wait(3) must.
 */
int
pthread__cond_timedwait_intr(pthread_cond_t *cond, pthread_mutex_t *mutex,
    const struct timespec *abstime)
{

	return cond_wait(cond, mutex, abstime, 1);
}

static int
cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex,
    const struct timespec *abstime, int intr)
{
	struct pthread__waiter waiter, *next, *head;
	pthread_t self;
	int error, cancel;
	clockid_t clkid;
#else
int
pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
		       const struct timespec *abstime)
{
	struct pthread__waiter waiter, *next, *head;
	pthread_t self;
	int error, cancel;
	clockid_t clkid;

	if (__predict_false(__uselibcstub))
		return __libc_cond_timedwait_stub(cond, mutex, abstime);
#endif

#ifdef __minix
	PTHREAD__LAZY_MAGIC(&cond->ptc_magic, _PT_COND_MAGIC);
#endif
	clkid = pthread_cond_getclock(cond);
	pthread__error(EINVAL, "Invalid condition variable",
	    cond->ptc_magic == _PT_COND_MAGIC);
#ifdef __minix
	/* A private condition variable may go with a shared mutex, within
	 * one process. */
	if (mutex->ptm_magic == _PT_MUTEX_PSHARED_MAGIC) {
		pthread__error(EPERM, "Mutex not locked in condition wait",
		    pthread__pmutex_held(mutex));
	} else {
		PTHREAD__LAZY_MAGIC(&mutex->ptm_magic, _PT_MUTEX_MAGIC);
#endif
	pthread__error(EINVAL, "Invalid mutex",
	    mutex->ptm_magic == _PT_MUTEX_MAGIC);
	pthread__error(EPERM, "Mutex not locked in condition wait",
	    mutex->ptm_owner != NULL);
#ifdef __minix
	}
#endif

	self = pthread__self();
	pthread__assert(self->pt_lid != 0);

	if (__predict_false(atomic_load_relaxed(&self->pt_cancel) &
		PT_CANCEL_CANCELLED)) {
		membar_acquire();
		pthread__cancelled();
	}
#ifdef __minix
	if (abstime != NULL && (abstime->tv_nsec < 0 ||
	    abstime->tv_nsec >= 1000000000L))
		return EINVAL;
#endif

	/* Note this thread as waiting on the CV. */
	cond->ptc_mutex = mutex;
	for (head = cond->ptc_waiters;; head = next) {
		/* Wait while pthread_cond_signal() in progress. */
		if (__predict_false(head == &pthread__cond_dummy)) {
			sched_yield();
			next = cond->ptc_waiters;
			continue;
		}
		waiter.lid = self->pt_lid;
		waiter.next = head;
#ifndef PTHREAD__ATOMIC_IS_MEMBAR
		membar_producer();
#endif
		next = atomic_cas_ptr(&cond->ptc_waiters, head, &waiter);
		if (__predict_true(next == head)) {
			break;
		}
	}

	/* Drop the interlock and wait. */
	error = cancel = 0;
	pthread_mutex_unlock(mutex);
	while (waiter.lid &&
	    !(cancel = atomic_load_relaxed(&self->pt_cancel) &
		PT_CANCEL_CANCELLED)) {
#ifdef __minix
		/* SA_RESTART restarts sem_wait(3): the park is made again,
		 * with the same absolute time, once the handler has run. */
		int rv = _lwp_park(clkid,
		    TIMER_ABSTIME | (intr ? _LWP_PARK_RESTART : 0),
		    __UNCONST(abstime), 0, NULL, NULL);
#else
		int rv = _lwp_park(clkid, TIMER_ABSTIME, __UNCONST(abstime),
		    0, NULL, NULL);
#endif
		if (rv == 0) {
			continue;
		}
		if (errno != EINTR && errno != EALREADY) {
			error = errno;
			break;
		}
#ifdef __minix
		if (intr && errno == EINTR) {
			error = EINTR;
			break;
		}
#endif
	}
	pthread_mutex_lock(mutex);
#ifdef __minix
	/*
	 * A wakeup from pthread_cond_signal() clears waiter.lid, and the loop
	 * above then leaves without reading pt_cancel again.  If the thread
	 * was cancelled before the signaller let go of the mutex, but saw
	 * waiter.lid cleared first (on another CPU), it would take the wakeup
	 * and return normally.  And pthread_cancel()'s _lwp_wakeup() ends the
	 * park with EINTR, which the intr variant (sem_wait()) returns as is.
	 * Look once more now that the mutex is held, as the process-shared
	 * wait does: a cancel is acted on here, and the broadcast below hands
	 * any absorbed wakeup on to another waiter.
	 */
	if (!cancel)
		cancel = atomic_load_relaxed(&self->pt_cancel) &
		    PT_CANCEL_CANCELLED;
#endif

	/*
	 * If this thread absorbed a wakeup from pthread_cond_signal() and
	 * cannot take the wakeup, we should ensure that another thread does.
	 *
	 * And if awoken early, we may still be on the waiter list and must
	 * remove self.
	 */
	if (__predict_false(cancel | error)) {
		pthread_cond_broadcast(cond);

		/*
		 * Might have raced with another thread to do the wakeup.
		 * Wait until released, otherwise "waiter" is still globally
		 * visible.
		 */
		pthread_mutex_unlock(mutex);
		while (__predict_false(waiter.lid)) {
			(void)_lwp_park(CLOCK_MONOTONIC, 0, NULL, 0, NULL,
			    NULL);
		}
		pthread_mutex_lock(mutex);
	} else {
		pthread__assert(!waiter.lid);
	}

	/*
	 * If cancelled then exit.  POSIX dictates that the mutex must be
	 * held if this happens.
	 */
	if (cancel) {
		membar_acquire();
		pthread__cancelled();
	}

	return error;
}

int
pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex)
{
	if (__predict_false(__uselibcstub))
		return __libc_cond_wait_stub(cond, mutex);

	return pthread_cond_timedwait(cond, mutex, NULL);
}

int
pthread_cond_signal(pthread_cond_t *cond)
{
	struct pthread__waiter *head, *next;
	pthread_mutex_t *mutex;
	pthread_t self;

	if (__predict_false(__uselibcstub))
		return __libc_cond_signal_stub(cond);

#ifdef __minix
	if (COND_IS_PSHARED(cond))
		return pthread__pcond_signal(cond, 0);
	PTHREAD__LAZY_MAGIC(&cond->ptc_magic, _PT_COND_MAGIC);
#endif
	pthread__error(EINVAL, "Invalid condition variable",
	    cond->ptc_magic == _PT_COND_MAGIC);

	/* Take ownership of one waiter. */
	self = pthread_self();
	mutex = cond->ptc_mutex;
	for (head = cond->ptc_waiters;; head = next) {
		/* Wait while pthread_cond_signal() in progress. */
		if (__predict_false(head == &pthread__cond_dummy)) {
			sched_yield();
			next = cond->ptc_waiters;
			continue;
		}
		if (head == NULL) {
			return 0;
		}
		/* Block concurrent access to the waiter list. */
		next = atomic_cas_ptr(&cond->ptc_waiters, head,
		    &pthread__cond_dummy);
		if (__predict_true(next == head)) {
			break;
		}
	}

	/* Now that list is locked, read pointer to next and then unlock. */
	membar_enter();
	cond->ptc_waiters = head->next;
	membar_producer();
	head->next = NULL;

	/* Now transfer waiter to the mutex. */
	pthread__mutex_deferwake(self, mutex, head);
	return 0;
}

int
pthread_cond_broadcast(pthread_cond_t *cond)
{
	struct pthread__waiter *head, *next;
	pthread_mutex_t *mutex;
	pthread_t self;

	if (__predict_false(__uselibcstub))
		return __libc_cond_broadcast_stub(cond);

#ifdef __minix
	if (COND_IS_PSHARED(cond))
		return pthread__pcond_signal(cond, 1);
	PTHREAD__LAZY_MAGIC(&cond->ptc_magic, _PT_COND_MAGIC);
#endif
	pthread__error(EINVAL, "Invalid condition variable",
	    cond->ptc_magic == _PT_COND_MAGIC);

	if (cond->ptc_waiters == NULL)
		return 0;

	/* Take ownership of current set of waiters. */
	self = pthread_self();
	mutex = cond->ptc_mutex;
	for (head = cond->ptc_waiters;; head = next) {
		/* Wait while pthread_cond_signal() in progress. */
		if (__predict_false(head == &pthread__cond_dummy)) {
			sched_yield();
			next = cond->ptc_waiters;
			continue;
		}
		if (head == NULL) {
			return 0;
		}
		next = atomic_cas_ptr(&cond->ptc_waiters, head, NULL);
		if (__predict_true(next == head)) {
			break;
		}
	}
	membar_enter();

	/* Now transfer waiters to the mutex. */
	pthread__mutex_deferwake(self, mutex, head);
	return 0;
}

int
_pthread_cond_has_waiters_np(pthread_cond_t *cond)
{

#ifdef __minix
	if (COND_IS_PSHARED(cond))
		return ((struct pthread__pcond *)(void *)cond)->pc_waiters != 0;
#endif
	return cond->ptc_waiters != NULL;
}

int
pthread_condattr_init(pthread_condattr_t *attr)
{

	attr->ptca_magic = _PT_CONDATTR_MAGIC;
	attr->ptca_private = NULL;

	return 0;
}

int
pthread_condattr_setclock(pthread_condattr_t *attr, clockid_t clck)
{

	pthread__error(EINVAL, "Invalid condition variable attribute",
	    attr->ptca_magic == _PT_CONDATTR_MAGIC);

	switch (clck) {
	case CLOCK_MONOTONIC:
	case CLOCK_REALTIME:
#ifdef __minix
		attr->ptca_private = (void *)((CONDATTR_BITS(attr) &
		    CONDATTR_PSHARED) | CONDATTR_CLOCK_SET |
		    ((uintptr_t)clck & 0xff));
#else
		if (attr->ptca_private == NULL)
			attr->ptca_private = malloc(sizeof(clockid_t));
		if (attr->ptca_private == NULL)
			return errno;
		*(clockid_t *)attr->ptca_private = clck;
#endif
		return 0;
	default:
		return EINVAL;
	}
}

int
pthread_condattr_getclock(const pthread_condattr_t *__restrict attr,
    clockid_t *__restrict clock_id)
{

	pthread__error(EINVAL, "Invalid condition variable attribute",
	    attr->ptca_magic == _PT_CONDATTR_MAGIC);

#ifdef __minix
	*clock_id = CONDATTR_CLOCK(attr);
#else
	if (attr == NULL || attr->ptca_private == NULL)
		return EINVAL;
	*clock_id = *(clockid_t *)attr->ptca_private;
#endif
	return 0;
}

int
pthread_condattr_destroy(pthread_condattr_t *attr)
{

	pthread__error(EINVAL, "Invalid condition variable attribute",
	    attr->ptca_magic == _PT_CONDATTR_MAGIC);

	attr->ptca_magic = _PT_CONDATTR_DEAD;
#ifndef __minix
	free(attr->ptca_private);
#endif

	return 0;
}

#ifdef _PTHREAD_PSHARED
int
pthread_condattr_getpshared(const pthread_condattr_t * __restrict attr,
    int * __restrict pshared)
{

	pthread__error(EINVAL, "Invalid condition variable attribute",
	    attr->ptca_magic == _PT_CONDATTR_MAGIC);

#ifdef __minix
	*pshared = (CONDATTR_BITS(attr) & CONDATTR_PSHARED) ?
	    PTHREAD_PROCESS_SHARED : PTHREAD_PROCESS_PRIVATE;
#else
	*pshared = PTHREAD_PROCESS_PRIVATE;
#endif
	return 0;
}

int
pthread_condattr_setpshared(pthread_condattr_t *attr, int pshared)
{

	pthread__error(EINVAL, "Invalid condition variable attribute",
	    attr->ptca_magic == _PT_CONDATTR_MAGIC);

	switch(pshared) {
	case PTHREAD_PROCESS_PRIVATE:
#ifdef __minix
		attr->ptca_private = (void *)(CONDATTR_BITS(attr) &
		    ~(uintptr_t)CONDATTR_PSHARED);
#endif
		return 0;
	case PTHREAD_PROCESS_SHARED:
#ifdef __minix
		attr->ptca_private = (void *)(CONDATTR_BITS(attr) |
		    CONDATTR_PSHARED);
		return 0;
#else
		return ENOSYS;
#endif
	}
	return EINVAL;
}
#endif
