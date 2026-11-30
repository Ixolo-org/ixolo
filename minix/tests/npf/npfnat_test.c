/*
 * Test NAT in the NPF packet filter of the LWIP service, on lo0, with
 * npfctl.  Dynamic NAT rules rewrite the source of client packets to the
 * server ports below from 127.0.0.1 to 198.18.0.1 (and a port that NPF picks),
 * on the way out of lo0; NPF translates the replies back on the way in.  The
 * test routes 198.18.0.1 (a benchmarking address, RFC 2544) to lo0 while it
 * runs: the rest of 127.0.0.0/8 has a reject route.
 *
 * - UDP and TCP exchanges work, and the server sees the translated source.
 * - The translated packets leave with the checksums that lwIP leaves to lo0
 *   (IPv4 header, TCP, UDP) still zero: lo0 does not compute them, and NPF
 *   must not turn them into garbage.  A BPF device on lo0 shows the packets.
 * - A TCP segment that is lost (a dynamic rule blocks it) and retransmitted
 *   once the rule is gone still arrives: lwIP keeps its TCP segments to
 *   retransmit them, so NPF must not have rewritten them in place.
 *
 * The filter is flushed and switched off on exit.  Prints "ok" at the end;
 * exits nonzero on failure.
 */

#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <net/if.h>
#include <net/bpf.h>
#include <netinet/in.h>
#include <netinet/in_systm.h>
#include <netinet/ip.h>
#include <netinet/tcp.h>
#include <netinet/udp.h>
#include <arpa/inet.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define	CONF		"/tmp/npfnat_test.conf"
#define	PORT_TCP	40100
#define	PORT_UDP	40101
#define	ADDR_ORIG	"127.0.0.1"
#define	ADDR_NAT	"198.18.0.1"
#define	TIMEOUT		30		/* seconds to wait for anything */

static int bpf_fd = -1;
static char *bpf_buf;
static size_t bpf_len;

/* What the BPF device has shown of translated packets. */
static int seen_tcp, seen_udp;		/* translated packets seen */
static int bad_tcp, bad_udp;		/* ... with nonzero checksums */

static void
cleanup(void)
{

	(void)system("npfctl stop >/dev/null 2>&1");
	(void)system("npfctl flush >/dev/null 2>&1");
	(void)system("route -q delete -inet -host " ADDR_NAT " >/dev/null 2>&1");
	(void)unlink(CONF);
}

static void
npfctl(const char *args)
{
	char cmd[256];

	snprintf(cmd, sizeof(cmd), "npfctl %s >/dev/null", args);
	if (system(cmd) != 0)
		errx(1, "'npfctl %s' failed", args);
}

static struct sockaddr_in
sin_make(const char *addr, int port)
{
	struct sockaddr_in sin;

	memset(&sin, 0, sizeof(sin));
	sin.sin_len = sizeof(sin);
	sin.sin_family = AF_INET;
	sin.sin_port = htons(port);
	if (inet_pton(AF_INET, addr, &sin.sin_addr) != 1)
		errx(1, "inet_pton %s", addr);
	return sin;
}

/* Wait until 'fd' is readable, or fail after TIMEOUT seconds. */
static void
wait_readable(int fd, const char *what)
{
	struct timeval tv = { TIMEOUT, 0 };
	fd_set fds;
	int r;

	FD_ZERO(&fds);
	FD_SET(fd, &fds);
	if ((r = select(fd + 1, &fds, NULL, NULL, &tv)) < 0)
		err(1, "select (%s)", what);
	if (r == 0)
		errx(1, "timed out waiting for %s", what);
}

/* Receive exactly 'len' bytes on a TCP socket, and compare them. */
static void
tcp_expect(int fd, const char *data, const char *what)
{
	char buf[64];
	size_t len = strlen(data), off = 0;
	ssize_t r;

	while (off < len) {
		wait_readable(fd, what);
		if ((r = recv(fd, buf + off, len - off, 0)) < 0)
			err(1, "recv (%s)", what);
		if (r == 0)
			errx(1, "connection closed (%s)", what);
		off += r;
	}
	if (memcmp(buf, data, len) != 0)
		errx(1, "wrong data (%s)", what);
}

static void
tcp_send(int fd, const char *data, const char *what)
{

	if (send(fd, data, strlen(data), 0) != (ssize_t)strlen(data))
		err(1, "send (%s)", what);
}

/*
 * Open a BPF device on lo0.  lo0's BPF devices see the packets that leave
 * it, after NPF, without a link-layer header (DLT_RAW).
 */
static void
bpf_open(void)
{
	struct timeval tv = { 0, 100000 };
	struct ifreq ifr;
	u_int one = 1, blen;

	if ((bpf_fd = open("/dev/bpf", O_RDWR)) < 0)
		err(1, "open /dev/bpf");
	if (ioctl(bpf_fd, BIOCGBLEN, &blen) < 0)
		err(1, "BIOCGBLEN");
	memset(&ifr, 0, sizeof(ifr));
	strlcpy(ifr.ifr_name, "lo0", sizeof(ifr.ifr_name));
	if (ioctl(bpf_fd, BIOCSETIF, &ifr) < 0)
		err(1, "BIOCSETIF lo0");
	if (ioctl(bpf_fd, BIOCIMMEDIATE, &one) < 0)
		err(1, "BIOCIMMEDIATE");
	if (ioctl(bpf_fd, BIOCSRTIMEOUT, &tv) < 0)
		err(1, "BIOCSRTIMEOUT");
	bpf_len = blen;
	if ((bpf_buf = malloc(bpf_len)) == NULL)
		err(1, "malloc");
}

/*
 * Look at a packet that left lo0: if it is a translated one (from
 * ADDR_NAT), record whether its checksums are still zero.
 */
static void
bpf_packet(const uint8_t *pkt, size_t len)
{
	struct ip ip;
	struct tcphdr th;
	struct udphdr uh;
	struct in_addr nat;
	size_t hlen;

	if (len < sizeof(ip))
		return;
	memcpy(&ip, pkt, sizeof(ip));
	(void)inet_pton(AF_INET, ADDR_NAT, &nat);
	if (ip.ip_v != 4 || ip.ip_src.s_addr != nat.s_addr)
		return;
	hlen = ip.ip_hl << 2;

	if (ip.ip_p == IPPROTO_TCP && len >= hlen + sizeof(th)) {
		memcpy(&th, pkt + hlen, sizeof(th));
		if (ntohs(th.th_dport) != PORT_TCP)
			return;
		seen_tcp++;
		if (ip.ip_sum != 0 || th.th_sum != 0)
			bad_tcp++;
	} else if (ip.ip_p == IPPROTO_UDP && len >= hlen + sizeof(uh)) {
		memcpy(&uh, pkt + hlen, sizeof(uh));
		if (ntohs(uh.uh_dport) != PORT_UDP)
			return;
		seen_udp++;
		if (ip.ip_sum != 0 || uh.uh_sum != 0)
			bad_udp++;
	}
}

/* Read whatever the BPF device has, until it times out. */
static void
bpf_drain(void)
{
	struct bpf_hdr bh;
	ssize_t r;
	size_t off;

	while ((r = read(bpf_fd, bpf_buf, bpf_len)) > 0) {
		for (off = 0; off + sizeof(bh) <= (size_t)r;
		    off += BPF_WORDALIGN(bh.bh_hdrlen + bh.bh_caplen)) {
			memcpy(&bh, bpf_buf + off, sizeof(bh));
			if (off + bh.bh_hdrlen + bh.bh_caplen > (size_t)r)
				break;
			bpf_packet((uint8_t *)bpf_buf + off + bh.bh_hdrlen,
			    bh.bh_caplen);
		}
	}
	if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
		err(1, "read bpf");
}

static void
test_udp(void)
{
	struct sockaddr_in srv, cli, from;
	socklen_t len;
	char buf[16];
	int s, c;

	srv = sin_make(ADDR_ORIG, PORT_UDP);
	cli = sin_make(ADDR_ORIG, 0);
	if ((s = socket(AF_INET, SOCK_DGRAM, 0)) < 0 ||
	    (c = socket(AF_INET, SOCK_DGRAM, 0)) < 0)
		err(1, "socket");
	if (bind(s, (struct sockaddr *)&srv, sizeof(srv)) < 0 ||
	    bind(c, (struct sockaddr *)&cli, sizeof(cli)) < 0)
		err(1, "bind");

	if (sendto(c, "ping", 4, 0, (struct sockaddr *)&srv,
	    sizeof(srv)) != 4)
		err(1, "sendto (UDP request)");
	wait_readable(s, "UDP request");
	len = sizeof(from);
	if (recvfrom(s, buf, sizeof(buf), 0, (struct sockaddr *)&from,
	    &len) != 4 || memcmp(buf, "ping", 4) != 0)
		errx(1, "bad UDP request");
	if (from.sin_addr.s_addr != sin_make(ADDR_NAT, 0).sin_addr.s_addr)
		errx(1, "UDP request from %s, expected %s",
		    inet_ntoa(from.sin_addr), ADDR_NAT);

	/* The reply goes to the translated address and port. */
	if (sendto(s, "pong", 4, 0, (struct sockaddr *)&from,
	    sizeof(from)) != 4)
		err(1, "sendto (UDP reply)");
	wait_readable(c, "UDP reply");
	len = sizeof(from);
	if (recvfrom(c, buf, sizeof(buf), 0, (struct sockaddr *)&from,
	    &len) != 4 || memcmp(buf, "pong", 4) != 0)
		errx(1, "bad UDP reply");
	if (from.sin_addr.s_addr != srv.sin_addr.s_addr ||
	    from.sin_port != srv.sin_port)
		errx(1, "UDP reply from %s port %d, expected the server",
		    inet_ntoa(from.sin_addr), ntohs(from.sin_port));

	close(s);
	close(c);
}

static void
test_tcp(void)
{
	struct sockaddr_in srv, peer;
	socklen_t len;
	char out[64], *p;
	unsigned long id;
	FILE *fp;
	int l, s, c, one = 1;

	srv = sin_make(ADDR_ORIG, PORT_TCP);
	if ((l = socket(AF_INET, SOCK_STREAM, 0)) < 0 ||
	    (c = socket(AF_INET, SOCK_STREAM, 0)) < 0)
		err(1, "socket");
	(void)setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (bind(l, (struct sockaddr *)&srv, sizeof(srv)) < 0 ||
	    listen(l, 1) < 0)
		err(1, "bind/listen");
	(void)setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

	/* Non-blocking, so that connect() cannot hang the test. */
	(void)fcntl(c, F_SETFL, fcntl(c, F_GETFL) | O_NONBLOCK);
	if (connect(c, (struct sockaddr *)&srv, sizeof(srv)) < 0 &&
	    errno != EINPROGRESS)
		err(1, "connect");
	wait_readable(l, "TCP connection");
	len = sizeof(peer);
	if ((s = accept(l, (struct sockaddr *)&peer, &len)) < 0)
		err(1, "accept");
	(void)fcntl(c, F_SETFL, fcntl(c, F_GETFL) & ~O_NONBLOCK);
	if (peer.sin_addr.s_addr != sin_make(ADDR_NAT, 0).sin_addr.s_addr)
		errx(1, "TCP connection from %s, expected %s",
		    inet_ntoa(peer.sin_addr), ADDR_NAT);

	tcp_send(c, "one", "TCP data");
	tcp_expect(s, "one", "TCP data");
	tcp_send(s, "eins", "TCP reply");
	tcp_expect(c, "eins", "TCP reply");

	/*
	 * Lose a segment: block what reaches the server, send, wait for a
	 * retransmission or two to be blocked too, and unblock.  lwIP then
	 * retransmits the segment that it kept.
	 */
	if ((fp = popen("npfctl rule dyn add block in final proto tcp "
	    "to " ADDR_ORIG " port 40100", "r")) == NULL)
		err(1, "popen");
	if (fgets(out, sizeof(out), fp) == NULL || strncmp(out, "OK ", 3) != 0)
		errx(1, "rule add: no rule ID");
	(void)pclose(fp);
	id = strtoul(out + 3, &p, 16);

	tcp_send(c, "two", "retransmitted TCP data");
	sleep(3);
	snprintf(out, sizeof(out), "rule dyn rem-id %lx", id);
	npfctl(out);

	tcp_expect(s, "two", "retransmitted TCP data");
	tcp_send(s, "zwei", "TCP reply after retransmission");
	tcp_expect(c, "zwei", "TCP reply after retransmission");

	close(c);
	close(s);
	close(l);
}

int
main(void)
{
	FILE *fp;

	atexit(cleanup);

	if ((fp = fopen(CONF, "w")) == NULL)
		err(1, "fopen " CONF);
	fprintf(fp,
	    "map lo0 dynamic " ADDR_ORIG " -> " ADDR_NAT
	    " pass proto tcp to " ADDR_ORIG " port %d\n"
	    "map lo0 dynamic " ADDR_ORIG " -> " ADDR_NAT
	    " pass proto udp to " ADDR_ORIG " port %d\n"
	    "group default {\n"
	    "\truleset \"dyn\"\n"
	    "\tpass all\n"
	    "}\n", PORT_TCP, PORT_UDP);
	if (fclose(fp) != 0)
		err(1, "fclose " CONF);

	if (system("route -q add -inet -host " ADDR_NAT " " ADDR_ORIG) != 0)
		errx(1, "cannot route " ADDR_NAT " to lo0");

	bpf_open();

	npfctl("reload " CONF);
	npfctl("start");

	test_udp();
	test_tcp();

	/* NPF shows the translated connections. */
	if (system("npfctl list | grep -q " ADDR_NAT) != 0)
		errx(1, "npfctl list: no translated connection");

	bpf_drain();
	if (seen_udp == 0 || seen_tcp == 0)
		errx(1, "BPF saw no translated packets (UDP %d, TCP %d)",
		    seen_udp, seen_tcp);
	if (bad_udp != 0 || bad_tcp != 0)
		errx(1, "translated packets with nonzero checksums: "
		    "UDP %d of %d, TCP %d of %d", bad_udp, seen_udp, bad_tcp,
		    seen_tcp);

	printf("ok\n");
	return 0;
}
