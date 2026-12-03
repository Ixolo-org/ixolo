/*
 * MINIX: the NPF kernel interface (npfkern), for the LWIP service.
 *
 * NPF's own <npf.h> is meant for code built as part of NPF and pulls in the
 * standalone kernel compatibility layer, which does not mix with lwIP's
 * headers.  The LWIP service includes this header instead: it provides the
 * types that <npfkern.h> needs, as opaque types, and the MINIX-local glue.
 */
#ifndef _NPFKERN_MINIX_H_
#define _NPFKERN_MINIX_H_

#include <stddef.h>
#include <sys/ioccom.h>

#ifndef _NPF_STANDALONE		/* not when built as part of libnpfkern */
typedef struct npf npf_t;
typedef struct npf_minix_error npf_error_t;	/* opaque here; unused */
#endif

#include "npfkern.h"

/*
 * The NPF version and ioctl numbers that /dev/npf deals in, for code that
 * cannot include <npf.h>.  npf_minix_ctl.c checks that they match.  The
 * nvlist ioctl numbers serve as operation codes of /dev/npf write requests.
 */
struct npf_minix_nvref {		/* same layout as nvlist_ref_t */
	void *		buf;
	size_t		len;
	int		flags;
};

#define	NPF_MINIX_VERSION	22
#define	NPF_MINIX_IOC_VERSION	_IOR('N', 100, int)
#define	NPF_MINIX_IOC_SWITCH	_IOW('N', 101, int)
#define	NPF_MINIX_IOC_LOAD	_IOWR('N', 102, struct npf_minix_nvref)
#define	NPF_MINIX_IOC_STATS	_IOW('N', 104, void *)
#define	NPF_MINIX_IOC_SAVE	_IOR('N', 105, struct npf_minix_nvref)
#define	NPF_MINIX_IOC_RULE	_IOWR('N', 107, struct npf_minix_nvref)
#define	NPF_MINIX_IOC_CONN_LOOKUP _IOWR('N', 108, struct npf_minix_nvref)
#define	NPF_MINIX_IOC_TABLE_REPLACE _IOWR('N', 109, struct npf_minix_nvref)

/*
 * Provided by the host: IPv4 reassembly for NPF, see the MINIX-local part
 * of stand/npf_stand.h.
 */
int	npf_minix_ip_reass_packet(struct mbuf **);

/*
 * Provided by libnpfkern (npf_minix_ctl.c): run an NPF control operation, a
 * /dev/npf write request (see minix/net/lwip/npfdev.c).  *resp is set to the
 * malloc'ed response of *resplen bytes, if any, which the caller frees, even
 * if the operation fails.  Returns 0 or an error number.
 *
 * Error numbers in libnpfkern are positive, as in userland: unlike the rest
 * of the LWIP service, it is not built with _SYSTEM (<minix/drivers.h>),
 * which would make them negative.  The responses carry them to userland.
 */
int	npf_minix_ctl(npf_t *, unsigned long, const void *, size_t, void **,
	    size_t *);

/*
 * Provided by libnpfkern (npf_minix_ctl.c): whether the configuration loaded
 * last may make NPF change packets (NAT, normalize), rather than only pass or
 * block them.
 */
#include <stdbool.h>
bool	npf_minix_rewrites(void);

/*
 * Provided by the host: 32 bits from a cryptographically strong generator,
 * for NAT port selection, random IP IDs and random blocking.
 */
#include <stdint.h>
uint32_t npf_minix_rand32(void);

/*
 * Provided by libnpfkern (npf_ifaddr.c): bring NPF's interface address tables
 * ("ifaddrs(em0)") up to date with an interface's addresses, or all
 * interfaces', or empty an interface's table.
 */
void	npf_ifaddr_sync(npf_t *, struct ifnet *);
void	npf_ifaddr_syncall(npf_t *);
void	npf_ifaddr_flush(npf_t *, struct ifnet *);

/*
 * Provided by the host, for npf_ifaddr.c: call the function with each address
 * of an interface (as an address length and a pointer to the address), or
 * with each interface.
 */
void	npf_minix_ifaddrs(struct ifnet *, void (*)(void *, int, const void *),
	    void *);
void	npf_minix_ifnets(npf_t *, void (*)(npf_t *, struct ifnet *));

/*
 * Provided by the host: whether packet filtering is enabled ("npfctl start").
 * The standalone stub, which always returns true, is renamed away by the
 * libnpfkern Makefile.
 */
bool	npf_active_p(void);

#endif /* !_NPFKERN_MINIX_H_ */
