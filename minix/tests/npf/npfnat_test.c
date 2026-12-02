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
 * - NAT to lo0's own address table, "ifaddrs(lo0)", which has 127.0.0.1 as
 *   its only IPv4 address: the client binds a port below NPF's port range,
 *   so the server must see another port.
 * - An open translated TCP connection keeps working across "npfctl save",
 *   "npfctl flush", "npfctl load", and "npfctl start".
 * - A TCP connection that a "normalize" procedure applies to (random IP
 *   IDs) keeps that procedure after a reload of a configuration without
 *   procedures or NAT, which keeps the connections.  Its packets must still
 *   leave lo0 with zero checksums.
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

#define	NPF_DB		"/var/db/npf.db"
#define	PORT_TCP	40100
#define	PORT_UDP	40101
#define	PORT_IFA	40102		/* NAT to ifaddrs(lo0), UDP */
#define	PORT_NORM	40103		/* normalized TCP connection */
#define	PORT_CLI	999		/* below NPF's port range (1024-) */
#define	ADDR_ORIG	"127.0.0.1"
#define	ADDR_NAT	"198.18.0.1"
#define	TIMEOUT		30		/* seconds to wait for anything */

static void	write_conf(int);

static char conf_path[64];
static int had_npf_db;
static int bpf_fd = -1;
static char *bpf_buf;
static size_t bpf_len;

/* What the BPF device has shown of translated packets. */
static int seen_tcp, seen_udp;		/* translated packets seen */
static int bad_tcp, bad_udp;		/* ... with nonzero checksums */
static int seen_norm, bad_norm;		/* the same for PORT_NORM packets */

static void
cleanup(void)
{

	(void)system("npfctl stop >/dev/null 2>&1");
	(void)system("npfctl flush >/dev/null 2>&1");
	(void)system("route -q delete -inet -host " ADDR_NAT " >/dev/null 2>&1");
	if (conf_path[0] != '\0')
		(void)unlink(conf_path);
	if (!had_npf_db)
		(void)unlink(NPF_DB);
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
 * ADDR_NAT), or one of the normalized connection, record whether its
 * checksums are still zero.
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
	hlen = ip.ip_hl << 2;
	if (ip.ip_v != 4 || hlen < sizeof(ip))
		return;

	if (ip.ip_p == IPPROTO_TCP && len >= hlen + sizeof(th)) {
		memcpy(&th, pkt + hlen, sizeof(th));
		if (ntohs(th.th_sport) == PORT_NORM ||
		    ntohs(th.th_dport) == PORT_NORM) {
			seen_norm++;
			if (ip.ip_sum != 0 || th.th_sum != 0)
				bad_norm++;
			return;
		}
	}

	(void)inet_pton(AF_INET, ADDR_NAT, &nat);
	if (ip.ip_src.s_addr != nat.s_addr)
		return;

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
			if (bh.bh_hdrlen + bh.bh_caplen == 0 ||
			    off + bh.bh_hdrlen + bh.bh_caplen > (size_t)r)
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
	char cmd[128], out[64], *p;
	unsigned long long id;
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
	snprintf(cmd, sizeof(cmd), "npfctl rule dyn add block in final "
	    "proto tcp to " ADDR_ORIG " port %d", PORT_TCP);
	if ((fp = popen(cmd, "r")) == NULL)
		err(1, "popen");
	if (fgets(out, sizeof(out), fp) == NULL || strncmp(out, "OK ", 3) != 0)
		errx(1, "rule add: no rule ID");
	(void)pclose(fp);
	errno = 0;
	id = strtoull(out + 3, &p, 16);	/* NPF's rule IDs are 64-bit */
	if (p == out + 3 || errno != 0)
		errx(1, "rule add: bad rule ID: %s", out);

	tcp_send(c, "two", "retransmitted TCP data");
	sleep(3);
	snprintf(out, sizeof(out), "rule dyn rem-id %llx", id);
	npfctl(out);

	tcp_expect(s, "two", "retransmitted TCP data");
	tcp_send(s, "zwei", "TCP reply after retransmission");
	tcp_expect(c, "zwei", "TCP reply after retransmission");

	close(c);
	close(s);
	close(l);
}

/*
 * NAT to ifaddrs(lo0): the client's port, below NPF's port range, must be
 * translated to one in it, and the reply must come back to the client.
 */
static void
test_ifaddrs(void)
{
	struct sockaddr_in srv, cli, from;
	socklen_t len;
	char buf[16];
	int s, c;

	srv = sin_make(ADDR_ORIG, PORT_IFA);
	cli = sin_make(ADDR_ORIG, PORT_CLI);
	if ((s = socket(AF_INET, SOCK_DGRAM, 0)) < 0 ||
	    (c = socket(AF_INET, SOCK_DGRAM, 0)) < 0)
		err(1, "socket");
	if (bind(s, (struct sockaddr *)&srv, sizeof(srv)) < 0 ||
	    bind(c, (struct sockaddr *)&cli, sizeof(cli)) < 0)
		err(1, "bind");

	if (sendto(c, "ping", 4, 0, (struct sockaddr *)&srv,
	    sizeof(srv)) != 4)
		err(1, "sendto (ifaddrs request)");
	wait_readable(s, "ifaddrs request");
	len = sizeof(from);
	if (recvfrom(s, buf, sizeof(buf), 0, (struct sockaddr *)&from,
	    &len) != 4 || memcmp(buf, "ping", 4) != 0)
		errx(1, "bad ifaddrs request");
	if (from.sin_addr.s_addr != srv.sin_addr.s_addr ||
	    ntohs(from.sin_port) == PORT_CLI)
		errx(1, "ifaddrs request from %s port %d, expected %s and "
		    "another port than %d", inet_ntoa(from.sin_addr),
		    ntohs(from.sin_port), ADDR_ORIG, PORT_CLI);

	if (sendto(s, "pong", 4, 0, (struct sockaddr *)&from,
	    sizeof(from)) != 4)
		err(1, "sendto (ifaddrs reply)");
	wait_readable(c, "ifaddrs reply");
	len = sizeof(from);
	if (recvfrom(c, buf, sizeof(buf), 0, (struct sockaddr *)&from,
	    &len) != 4 || memcmp(buf, "pong", 4) != 0)
		errx(1, "bad ifaddrs reply");
	if (from.sin_port != srv.sin_port)
		errx(1, "ifaddrs reply from port %d, expected %d",
		    ntohs(from.sin_port), PORT_IFA);

	close(s);
	close(c);
}

/*
 * Save and load the active configuration with an open translated TCP
 * connection, and verify the restored NAT entry still translates traffic.
 */
static void
test_save_load(void)
{
	struct sockaddr_in srv, peer;
	socklen_t len;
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

	(void)fcntl(c, F_SETFL, fcntl(c, F_GETFL) | O_NONBLOCK);
	if (connect(c, (struct sockaddr *)&srv, sizeof(srv)) < 0 &&
	    errno != EINPROGRESS)
		err(1, "connect");
	wait_readable(l, "save/load TCP connection");
	len = sizeof(peer);
	if ((s = accept(l, (struct sockaddr *)&peer, &len)) < 0)
		err(1, "accept");
	close(l);
	(void)fcntl(c, F_SETFL, fcntl(c, F_GETFL) & ~O_NONBLOCK);
	(void)setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
	if (peer.sin_addr.s_addr != sin_make(ADDR_NAT, 0).sin_addr.s_addr)
		errx(1, "save/load TCP connection from %s, expected %s",
		    inet_ntoa(peer.sin_addr), ADDR_NAT);

	tcp_send(c, "save1", "TCP data before save");
	tcp_expect(s, "save1", "TCP data before save");
	tcp_send(s, "load1", "TCP reply before save");
	tcp_expect(c, "load1", "TCP reply before save");
	/* Drain lwIP's 250ms delayed-ACK timer before flushing NAT state. */
	usleep(300000);

	npfctl("save");
	npfctl("flush");
	npfctl("load");
	npfctl("start");

	if (system("npfctl list | grep -q " ADDR_NAT) != 0)
		errx(1, "npfctl list: no translated connection after load");

	tcp_send(c, "save2", "TCP data after load");
	tcp_expect(s, "save2", "TCP data after load");
	tcp_send(s, "load2", "TCP reply after load");
	tcp_expect(c, "load2", "TCP reply after load");

	close(c);
	close(s);
}

/*
 * Make a TCP connection that the "norm" procedure applies to, reload a
 * configuration without procedures or NAT, and use the connection again.
 */
static void
test_norm_reload(void)
{
	struct sockaddr_in srv, peer;
	socklen_t len;
	char cmd[128];
	int l, s, c, one = 1, seen;

	srv = sin_make(ADDR_ORIG, PORT_NORM);
	if ((l = socket(AF_INET, SOCK_STREAM, 0)) < 0 ||
	    (c = socket(AF_INET, SOCK_STREAM, 0)) < 0)
		err(1, "socket");
	(void)setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (bind(l, (struct sockaddr *)&srv, sizeof(srv)) < 0 ||
	    listen(l, 1) < 0)
		err(1, "bind/listen");
	(void)setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

	(void)fcntl(c, F_SETFL, fcntl(c, F_GETFL) | O_NONBLOCK);
	if (connect(c, (struct sockaddr *)&srv, sizeof(srv)) < 0 &&
	    errno != EINPROGRESS)
		err(1, "connect");
	wait_readable(l, "normalized TCP connection");
	len = sizeof(peer);
	if ((s = accept(l, (struct sockaddr *)&peer, &len)) < 0)
		err(1, "accept");
	(void)fcntl(c, F_SETFL, fcntl(c, F_GETFL) & ~O_NONBLOCK);

	tcp_send(c, "drei", "normalized TCP data");
	tcp_expect(s, "drei", "normalized TCP data");

	/* Count only what leaves after the reload from here on. */
	bpf_drain();
	seen = seen_norm;

	write_conf(0);
	snprintf(cmd, sizeof(cmd), "reload %s", conf_path);
	npfctl(cmd);

	tcp_send(c, "vier", "normalized TCP data after reload");
	tcp_expect(s, "vier", "normalized TCP data after reload");
	tcp_send(s, "fuenf", "normalized TCP reply after reload");
	tcp_expect(c, "fuenf", "normalized TCP reply after reload");

	bpf_drain();
	if (seen_norm == seen)
		errx(1, "BPF saw no normalized packets after the reload");
	if (bad_norm != 0)
		errx(1, "normalized packets with nonzero checksums: %d of %d",
		    bad_norm, seen_norm);

	close(c);
	close(s);
	close(l);
}

/*
 * Write the configuration: the full one, with NAT and the normalize
 * procedure, or one without either.
 */
static void
write_conf(int full)
{
	FILE *fp;

	if ((fp = fopen(conf_path, "w")) == NULL)
		err(1, "fopen %s", conf_path);
	if (full)
		fprintf(fp,
		    "procedure \"norm\" {\n"
		    "\tnormalize: \"random-id\"\n"
		    "}\n"
		    "map lo0 dynamic " ADDR_ORIG " -> " ADDR_NAT
		    " pass proto tcp to " ADDR_ORIG " port %d\n"
		    "map lo0 dynamic " ADDR_ORIG " -> " ADDR_NAT
		    " pass proto udp to " ADDR_ORIG " port %d\n"
		    "map lo0 dynamic " ADDR_ORIG " -> ifaddrs(lo0)"
		    " pass proto udp to " ADDR_ORIG " port %d\n"
		    "group default {\n"
		    "\truleset \"dyn\"\n"
		    "\tpass stateful out final proto tcp to " ADDR_ORIG
		    " port %d apply \"norm\"\n"
		    "\tpass all\n"
		    "}\n", PORT_TCP, PORT_UDP, PORT_IFA, PORT_NORM);
	else
		fprintf(fp,
		    "group default {\n"
		    "\truleset \"dyn\"\n"
		    "\tpass all\n"
		    "}\n");
	if (fclose(fp) != 0)
		err(1, "fclose %s", conf_path);
}

int
main(void)
{
	char cmd[128];

	had_npf_db = (access(NPF_DB, F_OK) == 0);
	snprintf(conf_path, sizeof(conf_path), "/tmp/npfnat_test.%d.conf",
	    (int)getpid());
	atexit(cleanup);

	write_conf(1);

	if (system("route -q add -inet -host " ADDR_NAT " " ADDR_ORIG) != 0)
		errx(1, "cannot route " ADDR_NAT " to lo0");

	bpf_open();

	snprintf(cmd, sizeof(cmd), "reload %s", conf_path);
	npfctl(cmd);
	npfctl("start");

	test_udp();
	test_tcp();
	test_ifaddrs();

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

	test_save_load();

	/* Last: it reloads a configuration without NAT. */
	test_norm_reload();

	printf("ok\n");
	return 0;
}
