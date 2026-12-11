#include <sys/cdefs.h>
#include <lib.h>
#include "namespace.h"

#include <errno.h>
#include <stddef.h>

#ifdef __weak_alias
__weak_alias(syscall, _syscall)
#endif

#if defined(__x86_64__)
/*
 * Cancellation points (libpthread's pthread_cancelstub.c).  For the call of
 * one (not for one a signal handler makes meanwhile, nor sigreturn()'s), with
 * cancellation enabled, libpthread gives us its pending-cancellation flag
 * (__libc_thr_cancelp()), and the call goes through _ipc_sendrec_cp(), which
 * looks at the flag right before the trap.  A call that was not made
 * (ECANCELED), or that a signal cut short (EINTR, or ERESTARTSYS, which then
 * is not restarted), with a cancellation pending, is a cancellation acted
 * upon: libpthread hears of it (__libc_thr_cancelhit()), and acts once the
 * call has returned.  A call that has done its work returns as it is, and the
 * cancellation waits for the next cancellation point, as POSIX wants; it is
 * never acted upon from the signal handler in the middle of libc.
 */
int _ipc_sendrec_cp(endpoint_t, message *, volatile int *);
__CTASSERT(ECANCELED == 87);		/* _ipc_sendrec_cp()'s -87 */
volatile int *__libc_thr_cancelp(void *);
void __libc_thr_cancelhit(void);

volatile int *__libc_thr_cancelp_stub(void *);
void __libc_thr_cancelhit_stub(void);
__weak_alias(__libc_thr_cancelp, __libc_thr_cancelp_stub)
__weak_alias(__libc_thr_cancelhit, __libc_thr_cancelhit_stub)

volatile int *
__libc_thr_cancelp_stub(void *frame)
{
  return NULL;			/* no libpthread: no cancellation */
}

void
__libc_thr_cancelhit_stub(void)
{
}
#endif

#if defined(__x86_64__)
static int
syscall_common(endpoint_t who, int syscallnr, message *msgptr,
	volatile int *cancelp)
#else
static int
syscall_common(endpoint_t who, int syscallnr, message *msgptr)
#endif
{
  message request;
  int status;

  msgptr->m_type = syscallnr;
  request = *msgptr;
  for (;;) {
#if defined(__x86_64__)
	if (cancelp != NULL) {
		status = _ipc_sendrec_cp(who, msgptr, cancelp);
		if (*cancelp && (status == -ECANCELED || (status == 0 &&
		    (msgptr->m_type == -EINTR ||
		    msgptr->m_type == ERESTARTSYS)))) {
			__libc_thr_cancelhit();
			if (status == 0)
				msgptr->m_type = -EINTR;
			break;
		}
		if (status == -ECANCELED) {
			/* Not made for a cancellation that a signal handler
			 * then disabled (pthread_setcancelstate()): make it
			 * after all, for good. */
			*msgptr = request;
			cancelp = NULL;
			continue;
		}
	} else
#endif
	status = ipc_sendrec(who, msgptr);
	/* Interrupted by a signal whose handler has SA_RESTART, which has
	 * run by now: make the same call again.  The reply overwrote the
	 * request, hence the copy. */
	if (status != 0 || msgptr->m_type != ERESTARTSYS)
		break;
	*msgptr = request;
  }
  if (status != 0) {
	/* 'ipc_sendrec' itself failed. */
	/* XXX - strerror doesn't know all the codes */
	msgptr->m_type = status;
  }
  if (msgptr->m_type < 0) {
	errno = -msgptr->m_type;
	return(-1);
  }
  return(msgptr->m_type);
}

int _syscall(endpoint_t who, int syscallnr, message *msgptr)
{
#if defined(__x86_64__)
  volatile int *cancelp = NULL;

  /* VM's calls (mmap(2), munmap(2): malloc(3) and free(3) in the middle of
   * a cancellation point) do not block, and are never cancelled. */
  if (who != VM_PROC_NR)
	cancelp = __libc_thr_cancelp(__builtin_frame_address(0));
  return syscall_common(who, syscallnr, msgptr, cancelp);
#else
  return syscall_common(who, syscallnr, msgptr);
#endif
}

/*
 * A call that is never cancelled, even in the middle of a cancellation point:
 * for what a cancellation point does after its call has done its work, such
 * as pselect(2) putting the signal mask back, which a cancellation then
 * would skip.  It is the calls that are never cancellation points that use
 * it (sigprocmask(2), _lwp_unpark(2), getpeername(2), ...).
 */
int _syscall_nocancel(endpoint_t who, int syscallnr, message *msgptr)
{
#if defined(__x86_64__)
  return syscall_common(who, syscallnr, msgptr, NULL);
#else
  return syscall_common(who, syscallnr, msgptr);
#endif
}
