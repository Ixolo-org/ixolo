#include <sys/cdefs.h>
#include <namespace.h>
#include <lib.h>
#include <machine/stackframe.h>
#include <sys/cdefs.h>
#include <ucontext.h>
#include <signal.h>
#include <stdarg.h>
#include <stdlib.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>

/* MINIX's own uc_flags (see <sys/ucontext.h>) must not share a bit with
 * each other or with netbsd-11's. */
__CTASSERT((_UC_IGNSIGM & _UC_SWAPPED) == 0);
__CTASSERT(((_UC_IGNSIGM | _UC_SWAPPED) & _UC_IGNFPU) == 0);
__CTASSERT(((_UC_IGNSIGM | _UC_SWAPPED | _UC_IGNFPU) &
    (_UC_SIGMASK | _UC_STACK | _UC_CPU | _UC_FPU | _UC_SETSTACK |
    _UC_CLRSTACK | _UC_TLSBASE | _UC_XSAVE)) == 0);

void ctx_start(void (*)(void), int, ...);
int getuctx(ucontext_t *);
int setuctx(const ucontext_t *);
__dead void resumecontext(ucontext_t *);

/*===========================================================================*
 *				setuctx					     *
 *===========================================================================*/
int setuctx(const ucontext_t *ucp)
{
  int r;

  if (ucp == NULL) {
	errno = EFAULT;
	return(-1);
  }

  if (!(ucp->uc_flags & _UC_IGNSIGM)) {
	/* Set signal mask */
	if ((r = sigprocmask(SIG_SETMASK, &ucp->uc_sigmask, NULL)) == -1)
		return(r);
  }

  if (!(ucp->uc_flags & _UC_IGNFPU)) {
	if ((r = setmcontext(&(ucp->uc_mcontext))) == -1)
		return(r);
  }

  return(0);
}


/*===========================================================================*
 *				getuctx					     *
 *===========================================================================*/
int getuctx(ucontext_t *ucp) 
{
  int r;

  if (ucp == NULL) {
	errno = EFAULT;
	return(-1);
  }

  if (!(ucp->uc_flags & _UC_IGNSIGM)) {
	/* Get signal mask */
	if ((r = sigprocmask(0, NULL, &ucp->uc_sigmask)) == -1)
		return(r);
  }

  if (!(ucp->uc_flags & _UC_IGNFPU)) {
	if ((r = getmcontext(&(ucp->uc_mcontext))) != 0)
		return(r);
  }

  return(0);
}


/*===========================================================================*
 *				makecontext				     *
 *===========================================================================*/
void makecontext(ucontext_t *ucp, void (*func)(void), int argc, ...)
{
  /* There are a number of situations that are erroneous, but we can't actually
     tell the caller something is wrong, because this is a void function.
     Instead, mcontext_t contains a magic field that has to be set
     properly before it can be used. */
  if (ucp == NULL) {
	return;
  } else if ((ucp->uc_stack.ss_sp == NULL) || 
	     (ucp->uc_stack.ss_size < MINSIGSTKSZ)) {
	ucp->uc_mcontext.mc_magic = 0; 
	_UC_MACHINE_SET_STACK(ucp, 0);
	return;
  }

  if (ucp->uc_mcontext.mc_magic == MCF_MAGIC) {
#if   defined(__x86_64__) || defined(__amd64__)
	/* System V AMD64 ABI: first 6 integer args in rdi, rsi, rdx, rcx, r8, r9;
	 * additional args on the stack at [RSP+8], [RSP+16], ...
	 *
	 * We set RIP = func directly (not via ctx_start).
	 * The "return address" on the stack is ctx_start.
	 * ctx_start uses R12 (callee-saved, set here) to call resumecontext(ucp).
	 */
	{
	__greg_t *gr = ucp->uc_mcontext.__gregs;
	uintptr_t *sp;
	va_list vap;
	int stackargs = (argc > 6) ? argc - 6 : 0;
	/* nwords = return addr (1) + stack args; must be odd for RSP%16==8 */
	int nwords = 1 + stackargs;
	if (nwords % 2 == 0)
		nwords++;	/* padding to maintain 16-byte alignment at call entry */

	sp = (uintptr_t *)((uintptr_t)ucp->uc_stack.ss_sp +
	    ucp->uc_stack.ss_size);
	sp = (uintptr_t *)((uintptr_t)sp & ~0xf);
	sp -= nwords;

	gr[_REG_RSP] = (uintptr_t)sp;
	gr[_REG_RBP] = 0;
	gr[_REG_RIP] = (uintptr_t)func;
	gr[_REG_R12] = (uintptr_t)ucp;	/* callee-saved; ctx_start passes it to resumecontext */

	/* Place ctx_start as the return address (called when func returns). */
	*sp++ = (uintptr_t)ctx_start;

	/* Set up first 6 args in registers. */
	va_start(vap, argc);
	if (argc > 0) { argc--; gr[_REG_RDI] = va_arg(vap, uintptr_t); }
	if (argc > 0) { argc--; gr[_REG_RSI] = va_arg(vap, uintptr_t); }
	if (argc > 0) { argc--; gr[_REG_RDX] = va_arg(vap, uintptr_t); }
	if (argc > 0) { argc--; gr[_REG_RCX] = va_arg(vap, uintptr_t); }
	if (argc > 0) { argc--; gr[_REG_R8]  = va_arg(vap, uintptr_t); }
	if (argc > 0) { argc--; gr[_REG_R9]  = va_arg(vap, uintptr_t); }

	/* Remaining args go on the stack (arg7 at [RSP+8], arg8 at [RSP+16]...). */
	while (stackargs-- > 0)
		*sp++ = va_arg(vap, uintptr_t);
	va_end(vap);

	/* If we ran out of stack space, invalidate stack pointer. */
	if (gr[_REG_RSP] == 0 ||
	    (uintptr_t)sp > (uintptr_t)ucp->uc_stack.ss_sp + ucp->uc_stack.ss_size) {
		gr[_REG_RSP] = 0;
	}
	}
#else
# error "Unsupported platform"
#endif
  }
}


/*===========================================================================*
 *				swapcontext				     *
 *===========================================================================*/
int swapcontext(ucontext_t *oucp, const ucontext_t *ucp)
{
  int r;

  if ((oucp == NULL) || (ucp == NULL)) {
	errno = EFAULT;
	return(-1);
  }

  if (_UC_MACHINE_STACK(ucp) == 0) {
	/* No stack space. Bail out. */
	errno = ENOMEM;
	return(-1);
  } 

  oucp->uc_flags &= ~_UC_SWAPPED;
  r = getcontext(oucp);
  if ((r == 0) && !(oucp->uc_flags & _UC_SWAPPED)) {
	oucp->uc_flags |= _UC_SWAPPED;
	r = setcontext(ucp);
  }

  return(r);
}


/*===========================================================================*
 *				resumecontext				     *
 *===========================================================================*/
__dead
void resumecontext(ucontext_t *ucp)
{
  if (ucp->uc_link == NULL) exit(0);

  /* Error handling? Where should the error go to? */
  (void) setcontext((const ucontext_t *) ucp->uc_link);

  exit(1); /* Never reached */
}

