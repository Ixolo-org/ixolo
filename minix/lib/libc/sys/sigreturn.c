#include "namespace.h"

#include <sys/cdefs.h>
#include <lib.h>

#include <string.h>
#include <assert.h>
#include <signal.h>
#include <string.h>
#include <sys/signal.h>
#include <machine/signal.h>

int sigreturn(struct sigcontext *scp)
{
  sigset_t set;
  /* PM does not send a reply on a successful PM_SIGRETURN, so the stack-local
   * message buffer is never written after the context is restored (only on
   * failure, when this frame is still live).
   */
  message m;

  /* Protect against race conditions by blocking all interrupts. */
  sigfillset(&set);		/* splhi */
  sigprocmask(SIG_SETMASK, &set, NULL);

  memset(&m, 0, sizeof(m));
  m.m_lc_pm_sigset.set = scp->sc_mask;
  m.m_lc_pm_sigset.ctx = (vir_bytes)scp;
  return(_syscall(PM_PROC_NR, PM_SIGRETURN, &m)); /* normally doesn't return */
}
