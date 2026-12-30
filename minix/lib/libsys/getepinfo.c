#include "syslib.h"
#include <string.h>
#include <unistd.h>

#include <sys/socket.h>

pid_t
getepinfo(endpoint_t proc_ep, uid_t *uid, gid_t *gid)
{
	message m;
	int r;

	memset(&m, 0, sizeof(m));
	m.m_lsys_pm_getepinfo.endpt = proc_ep;
	m.m_lsys_pm_getepinfo.groups = (vir_bytes)NULL;
	m.m_lsys_pm_getepinfo.ngroups = 0;

	if ((r = _taskcall(PM_PROC_NR, PM_GETEPINFO, &m)) < 0)
		return r;

	if (uid != NULL)
		*uid = m.m_pm_lsys_getepinfo.euid;
	if (gid != NULL)
		*gid = m.m_pm_lsys_getepinfo.egid;
	return (pid_t) r;
}

pid_t
getnpid(endpoint_t proc_ep)
{
	return getepinfo(proc_ep, NULL, NULL);
}

/*
 * The PID of the process that 'proc_ep' belongs to, and in 'leaderp' the
 * endpoint of its thread-group leader, which stands for the whole process:
 * per-process state is kept under it, and PM reports the process's exit for
 * it.  For a process without threads, that is 'proc_ep' itself.
 */
pid_t
getnpidleader(endpoint_t proc_ep, endpoint_t *leaderp)
{
	message m;
	int r;

	memset(&m, 0, sizeof(m));
	m.m_lsys_pm_getepinfo.endpt = proc_ep;
	m.m_lsys_pm_getepinfo.groups = (vir_bytes)NULL;
	m.m_lsys_pm_getepinfo.ngroups = 0;

	if ((r = _taskcall(PM_PROC_NR, PM_GETEPINFO, &m)) < 0)
		return r;

	*leaderp = m.m_pm_lsys_getepinfo.leader;
	return (pid_t) r;
}

/*
 * The PID of the process that 'proc_ep' belongs to, or ESRCH if it is
 * exiting.  PM tells the parent of a process that has exited before it tells
 * services, and until they hear of it the process is still there: a service
 * about to complete a blocked call by copying data to or from a process can
 * use this to make sure that the data does not go to (or come from) a
 * process that has been waited for already.
 */
pid_t
getnlivepid(endpoint_t proc_ep)
{
	message m;
	int r;

	memset(&m, 0, sizeof(m));
	m.m_lsys_pm_getepinfo.endpt = proc_ep;
	m.m_lsys_pm_getepinfo.groups = (vir_bytes)NULL;
	m.m_lsys_pm_getepinfo.ngroups = 0;

	if ((r = _taskcall(PM_PROC_NR, PM_GETEPINFO, &m)) < 0)
		return r;
	if (m.m_pm_lsys_getepinfo.exiting)
		return ESRCH;
	return (pid_t) r;
}

uid_t
getnuid(endpoint_t proc_ep)
{
	uid_t uid;
	int r;

	if ((r = getepinfo(proc_ep, &uid, NULL)) < 0)
		return (uid_t) r;

	return uid;
}

gid_t
getngid(endpoint_t proc_ep)
{
	gid_t gid;
	int r;

	if ((r = getepinfo(proc_ep, NULL, &gid)) < 0)
		return (gid_t) r;

	return gid;
}

int
getsockcred(endpoint_t proc_ep, struct sockcred * sockcred, gid_t * groups,
	int ngroups)
{
	message m;
	int r;

	memset(&m, 0, sizeof(m));
	m.m_lsys_pm_getepinfo.endpt = proc_ep;
	m.m_lsys_pm_getepinfo.groups = (vir_bytes)groups;
	m.m_lsys_pm_getepinfo.ngroups = ngroups;

	if ((r = _taskcall(PM_PROC_NR, PM_GETEPINFO, &m)) < 0)
		return r;

	sockcred->sc_pid = (pid_t)r;
	sockcred->sc_uid = m.m_pm_lsys_getepinfo.uid;
	sockcred->sc_euid = m.m_pm_lsys_getepinfo.euid;
	sockcred->sc_gid = m.m_pm_lsys_getepinfo.gid;
	sockcred->sc_egid = m.m_pm_lsys_getepinfo.egid;
	sockcred->sc_ngroups = m.m_pm_lsys_getepinfo.ngroups;

	return OK;
}
