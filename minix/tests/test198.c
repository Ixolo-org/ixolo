/* Test 198 - routing socket and interface information (netbsd-11 layouts).
 *
 * Subtest 1: getifaddrs() finds lo0 with a link-layer, an IPv4 (127.0.0.1)
 * and an IPv6 (::1) address.
 * Subtest 2: sysctl NET_RT_IFLIST returns RTM_NEWADDR messages in the
 * netbsd-11 layout (struct ifa_msghdr with ifam_addrflags), and
 * NET_RT_OIFLIST the same addresses in the layout before (RTM_ONEWADDR).
 * Subtest 3: RTM_GET on a routing socket finds the route to 127.0.0.1.
 * Subtest 4: SIOCGIFINFO_IN6 answers on both its netbsd-11 number and the old
 * one (108); SIOCGNBRINFO for an address with no ARP entry fails with ESRCH.
 * Subtest 5: SIOCGIFMEDIA reaches lwIP (through libc's translation), and
 * SIOCSIFMEDIA is recognised on its netbsd-11 number (55) and the old one
 * (53): as a non-root user both are refused with EPERM, not ENOTTY.
 */
#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <net/if_media.h>
#include <net/route.h>
#include <netinet/in.h>
#include <netinet/in_var.h>
#include <netinet6/in6_var.h>
#include <netinet6/nd6.h>
#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

/* The layout before netbsd-11 (NetBSD's ifa_msghdr70 and in6_ndireq90). */
struct ifa_msghdr70 {
	u_short	ifam_msglen __aligned(sizeof(uint64_t));
	u_char	ifam_version;
	u_char	ifam_type;
	int	ifam_addrs;
	int	ifam_flags;
	int	ifam_metric;
	u_short	ifam_index;
};
struct nd_ifinfo90 {
	uint32_t linkmtu, maxmtu, basereachable, reachable, retrans, flags;
	int recalctm;
	uint8_t chlim, initialized;
	uint8_t randomseed0[8], randomseed1[8], randomid[8];
};
__CTASSERT(sizeof(struct ifa_msghdr70) == 24);
struct in6_ndireq90 {
	char ifname[IFNAMSIZ];
	struct nd_ifinfo90 ndi;
};
#define OSIOCGIFINFO_IN6_90	_IOWR('i', 108, struct in6_ndireq90)
#define OSIOCSIFMEDIA		_IOWR('i', 53, struct ifreq)

static void
test198a(void)
{
	struct ifaddrs *ifa, *ifap;
	int link = 0, v4 = 0, v6 = 0;

	subtest = 1;

	if (getifaddrs(&ifap) != 0) e(1);
	for (ifa = ifap; ifa != NULL; ifa = ifa->ifa_next) {
		if (strcmp(ifa->ifa_name, "lo0") != 0 || ifa->ifa_addr == NULL)
			continue;
		switch (ifa->ifa_addr->sa_family) {
		case AF_LINK:
			link++;
			break;
		case AF_INET:
			if (((struct sockaddr_in *)ifa->ifa_addr)->sin_addr.s_addr
			    == htonl(INADDR_LOOPBACK))
				v4++;
			break;
		case AF_INET6:
			if (IN6_IS_ADDR_LOOPBACK(
			    &((struct sockaddr_in6 *)ifa->ifa_addr)->sin6_addr))
				v6++;
			break;
		}
	}
	freeifaddrs(ifap);
	if (link != 1) e(2);
	if (v4 != 1) e(3);
	if (v6 != 1) e(4);
}

/* Count the address messages of 'type' and header size 'hdrlen'. */
static int
count_addrs(int which, int type, size_t hdrlen)
{
	int mib[6] = { CTL_NET, PF_ROUTE, 0, AF_UNSPEC, which, 0 };
	struct rt_msghdr *rtm;
	char *buf, *p;
	size_t len;
	int n = 0;

	if (sysctl(mib, 6, NULL, &len, NULL, 0) != 0) e(10);
	if ((buf = malloc(len)) == NULL) e(11);
	if (sysctl(mib, 6, buf, &len, NULL, 0) != 0) {
		e(12);
		len = 0;
	}
	for (p = buf; p < buf + len; p += rtm->rtm_msglen) {
		rtm = (struct rt_msghdr *)p;
		if (rtm->rtm_msglen == 0) {
			e(13);
			break;
		}
		if (rtm->rtm_version != RTM_VERSION) e(14);
		if (rtm->rtm_type == RTM_IFINFO)
			continue;
		if (rtm->rtm_type != type) e(15);
		/* The first sockaddr follows the header, aligned. */
		if (rtm->rtm_msglen < hdrlen) e(16);
		n++;
	}
	free(buf);
	return n;
}

static void
test198b(void)
{
	int new, old;

	subtest = 2;

	new = count_addrs(NET_RT_IFLIST, RTM_NEWADDR,
	    sizeof(struct ifa_msghdr));
	old = count_addrs(NET_RT_OIFLIST, RTM_ONEWADDR,
	    sizeof(struct ifa_msghdr70));
	if (new < 3) e(1);		/* lo0: link, IPv4, IPv6 at least */
	if (new != old) e(2);
}

static void
test198c(void)
{
	struct {
		struct rt_msghdr rtm;
		char space[512];
	} m;
	struct sockaddr_in *sin;
	int s, n;
	pid_t pid = getpid();

	subtest = 3;

	if ((s = socket(PF_ROUTE, SOCK_RAW, AF_INET)) < 0) e(1);
	memset(&m, 0, sizeof(m));
	m.rtm.rtm_version = RTM_VERSION;
	m.rtm.rtm_type = RTM_GET;
	m.rtm.rtm_addrs = RTA_DST;
	m.rtm.rtm_flags = RTF_UP | RTF_HOST;	/* no netmask: a host lookup */
	m.rtm.rtm_seq = 1;
	m.rtm.rtm_pid = pid;
	sin = (struct sockaddr_in *)(void *)m.space;
	sin->sin_len = sizeof(*sin);
	sin->sin_family = AF_INET;
	sin->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	m.rtm.rtm_msglen = sizeof(m.rtm) + RT_ROUNDUP(sizeof(*sin));
	if (write(s, &m, m.rtm.rtm_msglen) != m.rtm.rtm_msglen) e(2);
	do {
		if ((n = read(s, &m, sizeof(m))) <= 0) {
			e(3);
			break;
		}
	} while (m.rtm.rtm_pid != pid || m.rtm.rtm_seq != 1);
	if (m.rtm.rtm_type != RTM_GET) e(4);
	if (m.rtm.rtm_errno != 0) e(5);
	if (!(m.rtm.rtm_flags & RTF_UP)) e(6);
	close(s);
}

static void
test198d(void)
{
	struct in6_ndireq ndi;
	struct in6_ndireq90 ondi;
	struct in_nbrinfo nbi;
	int s;

	subtest = 4;

	if ((s = socket(AF_INET6, SOCK_DGRAM, 0)) < 0) e(1);
	memset(&ndi, 0, sizeof(ndi));
	strlcpy(ndi.ifname, "lo0", sizeof(ndi.ifname));
	if (ioctl(s, SIOCGIFINFO_IN6, &ndi) != 0) e(2);
	memset(&ondi, 0, sizeof(ondi));
	strlcpy(ondi.ifname, "lo0", sizeof(ondi.ifname));
	if (ioctl(s, OSIOCGIFINFO_IN6_90, &ondi) != 0) e(3);
	close(s);

	if ((s = socket(AF_INET, SOCK_DGRAM, 0)) < 0) e(4);
	memset(&nbi, 0, sizeof(nbi));
	strlcpy(nbi.ifname, "lo0", sizeof(nbi.ifname));
	nbi.addr.s_addr = htonl(0x7f0000fe);	/* 127.0.0.254: no entry */
	errno = 0;
	if (ioctl(s, SIOCGNBRINFO, &nbi) != -1 || errno != ESRCH) e(5);
	close(s);
}

static void
test198e(void)
{
	struct ifmediareq ifm;
	struct ifreq ifr;
	int s, r1, e1, r2, e2;

	subtest = 5;

	if ((s = socket(AF_INET, SOCK_DGRAM, 0)) < 0) e(1);
	/*
	 * lo0 has no media (ENOTTY), so ask about an interface that does not
	 * exist: lwIP answers ENXIO only if the request reached it as a known
	 * media request.
	 */
	memset(&ifm, 0, sizeof(ifm));
	strlcpy(ifm.ifm_name, "t198none0", sizeof(ifm.ifm_name));
	errno = 0;
	if (ioctl(s, SIOCGIFMEDIA, &ifm) != -1 || errno != ENXIO) e(2);

	memset(&ifr, 0, sizeof(ifr));
	strlcpy(ifr.ifr_name, "lo0", sizeof(ifr.ifr_name));
	errno = 0;
	r1 = ioctl(s, SIOCSIFMEDIA, &ifr);
	e1 = errno;
	errno = 0;
	r2 = ioctl(s, OSIOCSIFMEDIA, &ifr);
	e2 = errno;
	if (geteuid() != 0) {
		if (r1 != -1 || e1 != EPERM) e(3);
		if (r2 != -1 || e2 != EPERM) e(4);
	} else if (r1 != r2 || e1 != e2)
		e(5);
	close(s);
}

int
main(int argc, char **argv)
{

	start(198);

	test198a();
	test198b();
	test198c();
	test198d();
	test198e();

	quit();
	return 0;
}
