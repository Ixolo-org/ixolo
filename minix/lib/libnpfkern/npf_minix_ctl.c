/*
 * MINIX: NPF control operations for the LWIP service's /dev/npf device.
 *
 * On NetBSD, npfctl(8) passes configurations to the kernel as packed
 * nvlists, through ioctls whose argument (nvlist_ref_t) points to the
 * buffers.  MINIX ioctls cannot carry pointers to further data, so /dev/npf
 * takes the request as a write and returns the response through reads
 * instead (see minix/net/lwip/npfdev.c).  This file does the NPF side of
 * it: it unpacks the request, runs the operation as npf_os.c's ioctl
 * handler does, and packs the response.  IOC_NPF_STATS and IOC_NPF_TABLE,
 * which take no nvlist, have plain structures as requests and responses.
 */

#include <sys/types.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#include "npf_impl.h"
#include "npfkern_minix.h"

/* As NetBSD's npf_os.c: the largest request accepted. */
#define	NPF_MINIX_DATA_LIMIT	(4 * 1024 * 1024)

__CTASSERT(NPF_MINIX_VERSION == NPF_VERSION);
__CTASSERT(NPF_MINIX_IOC_VERSION == IOC_NPF_VERSION);
__CTASSERT(NPF_MINIX_IOC_SWITCH == IOC_NPF_SWITCH);
__CTASSERT(NPF_MINIX_IOC_LOAD == IOC_NPF_LOAD);
__CTASSERT(NPF_MINIX_IOC_STATS == IOC_NPF_STATS);
__CTASSERT(NPF_MINIX_IOC_SAVE == IOC_NPF_SAVE);
__CTASSERT(NPF_MINIX_IOC_RULE == IOC_NPF_RULE);
__CTASSERT(NPF_MINIX_IOC_CONN_LOOKUP == IOC_NPF_CONN_LOOKUP);
__CTASSERT(NPF_MINIX_IOC_TABLE_REPLACE == IOC_NPF_TABLE_REPLACE);

/* Can the active configuration change packets?  See npf_minix_rewrites(). */
static bool npf_minix_rewriting = false;

/*
 * Return whether NPF may change packets: whether the active configuration has
 * NAT policies or rule procedures (normalize), or whether connections that an
 * earlier configuration made may still apply such a procedure.  Dynamic rules
 * can only apply procedures that the configuration has.
 */
bool
npf_minix_rewrites(void)
{

	return npf_minix_rewriting;
}

/*
 * Return whether the nvlist has a non-empty array of nvlists by this name.
 */
static bool
npf_minix_has_items(const nvlist_t *nvl, const char *name)
{
	size_t nitems = 0;

	if (nvlist_exists_nvlist_array(nvl, name))
		(void)nvlist_get_nvlist_array(nvl, name, &nitems);
	return nitems > 0;
}

/*
 * IOC_NPF_TABLE: the request is an npf_minix_table_t (see <npf.h>), which
 * becomes the npf_ioctl_table_t that npfctl_table() takes.  For a list, the
 * response is the entries listed.
 */
static int
npf_minix_table(npf_t *npf, const void *req, size_t reqlen, void **respp,
    size_t *resplenp)
{
	npf_minix_table_t mt;
	npf_ioctl_table_t nct;
	npf_ioctl_ent_t *ents = NULL;
	size_t max = 0, n;
	int error;

	if (reqlen != sizeof(mt))
		return EINVAL;
	memcpy(&mt, req, sizeof(mt));
	if (memchr(mt.nct_name, '\0', sizeof(mt.nct_name)) == NULL)
		return EINVAL;

	memset(&nct, 0, sizeof(nct));
	nct.nct_cmd = mt.nct_cmd;
	nct.nct_name = mt.nct_name;
	if (mt.nct_cmd == NPF_CMD_TABLE_LIST) {
		if (mt.nct_listlen > NPF_MINIX_DATA_LIMIT)
			return E2BIG;
		max = mt.nct_listlen / sizeof(npf_ioctl_ent_t);
		if (max > 0 && (ents = calloc(max, sizeof(*ents))) == NULL)
			return ENOMEM;
		nct.nct_data.buf.buf = ents;
		nct.nct_data.buf.len = max * sizeof(*ents);
	} else
		nct.nct_data.ent = mt.nct_ent;

	if ((error = npfctl_table(npf, &nct)) != 0 || ents == NULL) {
		free(ents);
		return error;
	}

	/* No entry has a zero address length: the first one ends the list. */
	for (n = 0; n < max && ents[n].alen != 0; n++)
		continue;
	if (n == 0) {
		free(ents);
		return 0;
	}
	*respp = ents;
	*resplenp = n * sizeof(*ents);
	return 0;
}

int
npf_minix_ctl(npf_t *npf, unsigned long op, const void *req, size_t reqlen,
    void **respp, size_t *resplenp)
{
	nvlist_t *reqnv, *respnv;
	void *resp;
	size_t resplen;
	int error;

	*respp = NULL;
	*resplenp = 0;

	switch (op) {
	case IOC_NPF_STATS:
		/* No request; the response is the raw statistics array. */
		if (reqlen != 0)
			return EINVAL;
		if ((resp = malloc(NPF_STATS_SIZE)) == NULL)
			return ENOMEM;
		npfk_stats(npf, resp);
		*respp = resp;
		*resplenp = NPF_STATS_SIZE;
		return 0;

	case IOC_NPF_TABLE:
		return npf_minix_table(npf, req, reqlen, respp, resplenp);

	case IOC_NPF_LOAD:
	case IOC_NPF_SAVE:
	case IOC_NPF_RULE:
	case IOC_NPF_CONN_LOOKUP:
	case IOC_NPF_TABLE_REPLACE:
		break;

	default:
		return ENOTTY;
	}

	if (reqlen > NPF_MINIX_DATA_LIMIT)
		return E2BIG;

	/* Every request is an nvlist, with at least the NPF version. */
	if ((reqnv = nvlist_unpack(req, reqlen, 0)) == NULL)
		return EINVAL;

	if ((respnv = nvlist_create(0)) == NULL) {
		nvlist_destroy(reqnv);
		return ENOMEM;
	}

	error = npfctl_run_op(npf, op, reqnv, respnv);

	/*
	 * A failed load leaves the previous configuration active.  A load
	 * that neither flushes the connections nor replaces them with its own
	 * keeps them, and each keeps the rule procedure that it applies
	 * (con->c_rproc) after the procedure is gone from the configuration;
	 * a NAT connection whose policy is gone is expired, though.  So only
	 * stop counting on rewrites when the old connections go.
	 */
	if (op == IOC_NPF_LOAD && error == 0) {
		bool rewrites, keep_conns;

		rewrites = npf_minix_has_items(reqnv, "nat") ||
		    npf_minix_has_items(reqnv, "rprocs");
		keep_conns = !dnvlist_get_bool(reqnv, "flush", false) &&
		    !nvlist_exists_nvlist_array(reqnv, "conn-list");

		npf_minix_rewriting = rewrites ||
		    (keep_conns && npf_minix_rewriting);
	}
	if (op == IOC_NPF_RULE && error == 0 &&
	    dnvlist_get_bool(reqnv, "nat-ruleset", false) &&
	    dnvlist_get_number(reqnv, "command", 0) == NPF_CMD_RULE_ADD)
		npf_minix_rewriting = true;

	resp = nvlist_pack(respnv, &resplen);
	nvlist_destroy(respnv);
	nvlist_destroy(reqnv);

	if (resp == NULL)
		return error ? error : ENOMEM;

	*respp = resp;
	*resplenp = resplen;
	return error;
}
