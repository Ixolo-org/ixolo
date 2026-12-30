/* This file handles the 6 system calls that get and set uids and gids.
 * It also handles getpid(), setsid(), and getpgrp().  The code for each
 * one is so tiny that it hardly seemed worthwhile to make each a separate
 * function.
 */

#include "pm.h"
#include <minix/callnr.h>
#include <minix/endpoint.h>
#include <limits.h>
#include <minix/com.h>
#include <signal.h>
#include "mproc.h"

/*===========================================================================*
 *				do_get					     *
 *===========================================================================*/
int
do_get(void)
{
/* Handle PM_GETUID, PM_GETGID, PM_GETGROUPS, PM_GETPID, PM_GETPGRP, PM_GETSID,
 * PM_ISSETUGID.
 */
  register struct mproc *rmp = mp;
  int r;
  int ngroups;

  switch(call_nr) {
	case PM_GETGROUPS:
		ngroups = m_in.m_lc_pm_groups.num;
		if (ngroups > NGROUPS_MAX || ngroups < 0)
			return(EINVAL);

		if (ngroups == 0) {
			r = rmp->mp_ngroups;
			break;
		}

		if (ngroups < rmp->mp_ngroups)
			/* Asking for less groups than available */
			return(EINVAL);

		r = sys_datacopy(SELF, (vir_bytes) rmp->mp_sgroups, who_e,
			m_in.m_lc_pm_groups.ptr, ngroups * sizeof(gid_t));

		if (r != OK)
			return(r);

		r = rmp->mp_ngroups;
		break;
	case PM_GETUID:
		r = rmp->mp_realuid;
		rmp->mp_reply.m_pm_lc_getuid.euid = rmp->mp_effuid;
		break;

	case PM_GETGID:
		r = rmp->mp_realgid;
		rmp->mp_reply.m_pm_lc_getgid.egid = rmp->mp_effgid;
		break;

	case PM_GETRESID:
		rmp->mp_reply.m_pm_lc_getresid.ruid = rmp->mp_realuid;
		rmp->mp_reply.m_pm_lc_getresid.euid = rmp->mp_effuid;
		rmp->mp_reply.m_pm_lc_getresid.suid = rmp->mp_svuid;
		rmp->mp_reply.m_pm_lc_getresid.rgid = rmp->mp_realgid;
		rmp->mp_reply.m_pm_lc_getresid.egid = rmp->mp_effgid;
		rmp->mp_reply.m_pm_lc_getresid.sgid = rmp->mp_svgid;
		r = OK;
		break;

	case PM_GETPID:
	{
		/* Threads created via _lwp_create() share the process identity of
		 * their group leader, so getpid()/getppid() must resolve through it. */
		struct mproc *idp = rmp;
		if (rmp->mp_lwp_group != NO_LWP_GROUP)
			idp = &mproc[rmp->mp_lwp_group];
		r = idp->mp_pid;
		rmp->mp_reply.m_pm_lc_getpid.parent_pid = mproc[idp->mp_parent].mp_pid;
		break;
	}

	case PM_GETPGRP:
		r = rmp->mp_procgrp;
		break;

	case PM_GETSID:
	case PM_GETPGID:
	{
		struct mproc *target;
		pid_t p = m_in.m_lc_pm_getsid.pid;
		if (p < 0) return(EINVAL);
		target = p ? find_proc(p) : &mproc[who_p];
		r = ESRCH;
		if(target)
			r = (call_nr == PM_GETSID) ? target->mp_session :
				target->mp_procgrp;
		break;
	}
	case PM_ISSETUGID:
		r = !!(rmp->mp_flags & TAINTED);
		break;

	default:
		r = EINVAL;
		break;
  }
  return(r);
}

/*===========================================================================*
 *				set_resid				     *
 *===========================================================================*/
static int
set_resid(struct mproc *rmp, uint32_t *realp, uint32_t *effp, uint32_t *savp)
{
/* Perform setresuid() or setresgid(): set the real, effective and saved ids
 * at 'realp', 'effp' and 'savp' to those in the request; (uid_t)-1 keeps one.
 * The super-user may set any id; others only an id they already have, real,
 * effective or saved.  All three change, or none.
 *
 * With PM_SETRESID_RE this is setreuid() or setregid() instead, done here so
 * the check and the update see the same ids: others may set the real id only
 * to the real or effective one, and the saved id (the request's is ignored)
 * becomes the new effective id when the real id is set, or when the effective
 * id is set to other than the old real id.
 */
  uint32_t ids[3], cur[3], flags;
  int i, j;

  flags = m_in.m_lc_pm_setresid.flags;
  if (flags & ~PM_SETRESID_RE)
	return(EINVAL);

  ids[0] = m_in.m_lc_pm_setresid.rid;
  ids[1] = m_in.m_lc_pm_setresid.eid;
  ids[2] = m_in.m_lc_pm_setresid.sid;
  cur[0] = *realp;
  cur[1] = *effp;
  cur[2] = *savp;

  if (flags & PM_SETRESID_RE) {
	if (rmp->mp_effuid != SUPER_USER && ids[0] != (uint32_t)-1 &&
	    ids[0] != cur[0] && ids[0] != cur[1])
		return(EPERM);
	ids[2] = (uint32_t)-1;
	if (ids[0] != (uint32_t)-1 ||
	    (ids[1] != (uint32_t)-1 && ids[1] != cur[0]))
		ids[2] = (ids[1] != (uint32_t)-1) ? ids[1] : cur[1];
  }

  /* The effective id, and a derived saved id, follow the setresuid() rule. */
  if (rmp->mp_effuid != SUPER_USER) {
	for (i = 0; i < 3; i++) {
		if (ids[i] == (uint32_t)-1)
			continue;
		for (j = 0; j < 3; j++)
			if (ids[i] == cur[j])
				break;
		if (j == 3)
			return(EPERM);
	}
  }

  if (ids[0] != (uint32_t)-1) *realp = ids[0];
  if (ids[1] != (uint32_t)-1) *effp = ids[1];
  if (ids[2] != (uint32_t)-1) *savp = ids[2];
  return(OK);
}

/*===========================================================================*
 *				process_of				     *
 *===========================================================================*/
struct mproc *process_of(struct mproc *rmp)
{
/* The slot that stands for the process 'rmp' belongs to: its thread-group
 * leader, or itself.
 */
  return (rmp->mp_flags & MP_LWP) ? &mproc[rmp->mp_lwp_group] : rmp;
}

/*===========================================================================*
 *				set_process_ids				     *
 *===========================================================================*/
void set_process_ids(struct mproc *leader, pid_t pgrp, pid_t session)
{
/* Move the process 'leader' stands for, all its threads, to process group
 * 'pgrp' in session 'session': signals to a group look at every slot.
 */
  struct mproc *t;
  int slot = (int) (leader - mproc);

  for (t = &mproc[0]; t < &mproc[NR_PROCS]; t++) {
	if (!(t->mp_flags & IN_USE))
		continue;
	if (t == leader || ((t->mp_flags & MP_LWP) && t->mp_lwp_group == slot)) {
		t->mp_procgrp = pgrp;
		t->mp_session = session;
	}
  }
}

/*===========================================================================*
 *				do_setpgid				     *
 *===========================================================================*/
int do_setpgid(void)
{
/* Perform setpgid(2): move the caller, or a child of it that has not called
 * exec yet, to another process group of the same session.
 */
  struct mproc *caller, *target, *t;
  pid_t pid, pgid;

  caller = process_of(mp);
  pid = m_in.m_lc_pm_setpgid.pid;
  pgid = m_in.m_lc_pm_setpgid.pgid;

  if (pid < 0 || pgid < 0)
	return(EINVAL);

  if (pid == 0 || pid == caller->mp_pid)
	target = caller;
  else {
	target = find_proc(pid);
	if (target == NULL || (target->mp_flags & (ZOMBIE | TOLD_PARENT)) ||
	    process_of(&mproc[target->mp_parent]) != caller)
		return(ESRCH);			/* not a child of ours */
	target = process_of(target);
	if (target->mp_flags & MP_EXECED)
		return(EACCES);
	if (target->mp_session != caller->mp_session)
		return(EPERM);
  }

  if (target->mp_pid == target->mp_session)
	return(EPERM);				/* a session leader */

  if (pgid == 0)
	pgid = target->mp_pid;
  if (pgid != target->mp_pid) {
	/* Joining a group: it must exist in the caller's session.  A
	 * zombie is still in its group until it is waited for, as for
	 * tcsetpgrp() (do_ttyjc()): a pipeline's first command may have
	 * exited before the shell puts the next one in its group. */
	for (t = &mproc[0]; t < &mproc[NR_PROCS]; t++)
		if ((t->mp_flags & (IN_USE | TOLD_PARENT)) == IN_USE &&
		    t->mp_procgrp == pgid &&
		    t->mp_session == caller->mp_session)
			break;
	if (t == &mproc[NR_PROCS])
		return(EPERM);
  }

  set_process_ids(target, pgid, target->mp_session);
  return(OK);
}

/*===========================================================================*
 *				share_creds				     *
 *===========================================================================*/
static void
share_creds(struct mproc *rmp)
{
/* User and group ids belong to the process, not to one thread: copy the ones
 * 'rmp' now has to every other slot of its thread group.  VFS does the same
 * for its copies when PM tells it, and VM keeps the memlock right per group.
 */
  struct mproc *t;
  int slot = (int) (process_of(rmp) - mproc);

  for (t = &mproc[0]; t < &mproc[NR_PROCS]; t++) {
	if (t == rmp || !(t->mp_flags & IN_USE))
		continue;
	if (t != &mproc[slot] &&
	    !((t->mp_flags & MP_LWP) && t->mp_lwp_group == slot))
		continue;
	t->mp_realuid = rmp->mp_realuid;
	t->mp_effuid = rmp->mp_effuid;
	t->mp_svuid = rmp->mp_svuid;
	t->mp_realgid = rmp->mp_realgid;
	t->mp_effgid = rmp->mp_effgid;
	t->mp_svgid = rmp->mp_svgid;
	t->mp_ngroups = rmp->mp_ngroups;
	memcpy(t->mp_sgroups, rmp->mp_sgroups, sizeof(t->mp_sgroups));
	t->mp_flags |= (rmp->mp_flags & TAINTED);
  }
}

/*===========================================================================*
 *				do_set					     *
 *===========================================================================*/
int
do_set(void)
{
/* Handle PM_SETUID, PM_SETEUID, PM_SETGID, PM_SETGROUPS, PM_SETEGID,
 * PM_SETRESUID, PM_SETRESGID and SETSID. These calls have in common that, if
 * successful, they will be forwarded to VFS as well.
 */
  register struct mproc *rmp = mp;
  message m;
  int r, i;
  int ngroups;
  uid_t uid;
  gid_t gid;
  gid_t groups[NGROUPS_MAX];
  uid_t old_uid[3];
  gid_t old_gid[3];

  memset(&m, 0, sizeof(m));

  old_uid[0] = rmp->mp_realuid; old_uid[1] = rmp->mp_effuid;
  old_uid[2] = rmp->mp_svuid;
  old_gid[0] = rmp->mp_realgid; old_gid[1] = rmp->mp_effgid;
  old_gid[2] = rmp->mp_svgid;

  switch(call_nr) {
	case PM_SETUID:
		uid = m_in.m_lc_pm_setuid.uid;
		/* NetBSD specific semantics: setuid(geteuid()) may fail. */
		if (rmp->mp_realuid != uid && rmp->mp_effuid != SUPER_USER)
			return(EPERM);
		/* BSD semantics: always update all three fields. */
		rmp->mp_realuid = uid;
		rmp->mp_effuid = uid;
		rmp->mp_svuid = uid;

		m.m_type = VFS_PM_SETUID;
		m.VFS_PM_ENDPT = rmp->mp_endpoint;
		m.VFS_PM_EID = rmp->mp_effuid;
		m.VFS_PM_RID = rmp->mp_realuid;

		break;

	case PM_SETEUID:
		uid = m_in.m_lc_pm_setuid.uid;
		/* BSD semantics: seteuid(geteuid()) may fail. */
		if (rmp->mp_realuid != uid && rmp->mp_svuid != uid &&
		    rmp->mp_effuid != SUPER_USER)
			return(EPERM);
		rmp->mp_effuid = uid;

		m.m_type = VFS_PM_SETUID;
		m.VFS_PM_ENDPT = rmp->mp_endpoint;
		m.VFS_PM_EID = rmp->mp_effuid;
		m.VFS_PM_RID = rmp->mp_realuid;

		break;

	case PM_SETGID:
		gid = m_in.m_lc_pm_setgid.gid;
		if (rmp->mp_realgid != gid && rmp->mp_effuid != SUPER_USER)
			return(EPERM);
		rmp->mp_realgid = gid;
		rmp->mp_effgid = gid;
		rmp->mp_svgid = gid;

		m.m_type = VFS_PM_SETGID;
		m.VFS_PM_ENDPT = rmp->mp_endpoint;
		m.VFS_PM_EID = rmp->mp_effgid;
		m.VFS_PM_RID = rmp->mp_realgid;

		break;

	case PM_SETEGID:
		gid = m_in.m_lc_pm_setgid.gid;
		if (rmp->mp_realgid != gid && rmp->mp_svgid != gid &&
		    rmp->mp_effuid != SUPER_USER)
			return(EPERM);
		rmp->mp_effgid = gid;

		m.m_type = VFS_PM_SETGID;
		m.VFS_PM_ENDPT = rmp->mp_endpoint;
		m.VFS_PM_EID = rmp->mp_effgid;
		m.VFS_PM_RID = rmp->mp_realgid;

		break;

	case PM_SETRESUID:
		r = set_resid(rmp, &rmp->mp_realuid, &rmp->mp_effuid,
		    &rmp->mp_svuid);
		if (r != OK)
			return(r);

		m.m_type = VFS_PM_SETUID;
		m.VFS_PM_ENDPT = rmp->mp_endpoint;
		m.VFS_PM_EID = rmp->mp_effuid;
		m.VFS_PM_RID = rmp->mp_realuid;

		break;

	case PM_SETRESGID:
		r = set_resid(rmp, &rmp->mp_realgid, &rmp->mp_effgid,
		    &rmp->mp_svgid);
		if (r != OK)
			return(r);

		m.m_type = VFS_PM_SETGID;
		m.VFS_PM_ENDPT = rmp->mp_endpoint;
		m.VFS_PM_EID = rmp->mp_effgid;
		m.VFS_PM_RID = rmp->mp_realgid;

		break;

	case PM_SETGROUPS:
		if (rmp->mp_effuid != SUPER_USER)
			return(EPERM);

		ngroups = m_in.m_lc_pm_groups.num;

		if (ngroups > NGROUPS_MAX || ngroups < 0)
			return(EINVAL);

		if (ngroups > 0 && m_in.m_lc_pm_groups.ptr == 0)
			return(EFAULT);

		/* Check the whole list before changing any of it: a failed
		 * call must leave the groups as they were.
		 */
		r = sys_datacopy(who_e, m_in.m_lc_pm_groups.ptr, SELF,
			     (vir_bytes) groups, ngroups * sizeof(gid_t));
		if (r != OK)
			return(r);

		for (i = 0; i < ngroups; i++) {
			if (groups[i] > GID_MAX)
				return(EINVAL);
		}
		memcpy(rmp->mp_sgroups, groups, ngroups * sizeof(gid_t));
		for (i = ngroups; i < NGROUPS_MAX; i++) {
			rmp->mp_sgroups[i] = 0;
		}
		rmp->mp_ngroups = ngroups;
		rmp->mp_flags |= TAINTED;	/* as NetBSD's P_SUGID */

		m.m_type = VFS_PM_SETGROUPS;
		m.VFS_PM_ENDPT = rmp->mp_endpoint;
		m.VFS_PM_GROUP_NO = rmp->mp_ngroups;
		m.VFS_PM_GROUP_ADDR = (char *) rmp->mp_sgroups;

		break;
	case PM_SETSID:
	{
		/* POSIX: not for a process group leader, nor if the caller's pid
		 * names a process group already (a zombie's too, not one
		 * already waited for).
		 */
		struct mproc *leader = process_of(rmp), *t;

		for (t = &mproc[0]; t < &mproc[NR_PROCS]; t++)
			if ((t->mp_flags & (IN_USE | TOLD_PARENT)) == IN_USE &&
			    t->mp_procgrp == leader->mp_pid)
				return(EPERM);
		set_process_ids(leader, leader->mp_pid, leader->mp_pid);
	}

		m.m_type = VFS_PM_SETSID;
		m.VFS_PM_ENDPT = rmp->mp_endpoint;

		break;

	default:
		return(EINVAL);
  }

  /* A process whose ids changed is tainted, as one started set-id is: it
   * may hold what its old ids gave it, so issetugid() says so, it is not
   * traced by an unprivileged user, and it does not dump core. */
  if (old_uid[0] != rmp->mp_realuid || old_uid[1] != rmp->mp_effuid ||
      old_uid[2] != rmp->mp_svuid || old_gid[0] != rmp->mp_realgid ||
      old_gid[1] != rmp->mp_effgid || old_gid[2] != rmp->mp_svgid)
	rmp->mp_flags |= TAINTED;

  /* Every thread of the process has the new ids. */
  if (m.m_type != VFS_PM_SETSID)
	share_creds(rmp);

  /* VM lets root lock memory past RLIMIT_MEMLOCK. */
  if (m.m_type == VFS_PM_SETUID)
	tell_vm_memlock(rmp);

  /* Send the request to VFS */
  tell_vfs(rmp, &m);

  /* Do not reply until VFS has processed the request */
  return(SUSPEND);
}
