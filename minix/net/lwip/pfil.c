/* LWIP service - pfil.c - packet filter (NPF) hooks */
/*
 * This module connects the NPF packet filter (libnpfkern, upstream rmind/npf
 * built in its standalone form) to lwIP.  NPF sees IPv4 and IPv6 packets
 * through four lwIP hooks:
 *
 * - incoming packets: LWIP_HOOK_IP4_INPUT and LWIP_HOOK_IP6_INPUT, which lwIP
 *   calls at the start of ip4_input() and ip6_input(), before it processes
 *   the packet in any other way (including reassembly);
 * - outgoing packets: LWIP_HOOK_IP4_OUTPUT and LWIP_HOOK_IP6_OUTPUT, a
 *   MINIX-local addition to lwIP (liblwip patch 0005), called for locally
 *   generated and forwarded packets once the outgoing interface is known and
 *   the IP header is complete, but before fragmentation.
 *
 * NPF works on "mbufs" through a table of operations; here an mbuf is an lwIP
 * pbuf chain, and an NPF "ifnet" is an ifdev.  Packets that are looped back
 * to a local address of a non-loopback interface are filtered on that
 * interface, not on lo0, in both directions.  Packets that BPF devices write
 * are not filtered, as on NetBSD.
 *
 * Like NPF on NetBSD, filtering is off until it is switched on ("npfctl
 * start"); when on and no ruleset has been loaded, NPF passes all packets.
 * A loaded ruleset blocks whatever it does not pass.
 *
 * NPF changes packets in place when it translates them (NAT) or normalizes
 * them.  lwIP's TCP keeps the segments it sends, to retransmit them, so when
 * the loaded configuration may change packets, NPF gets a copy of every
 * locally generated TCP segment, which lwIP then sends instead (see patch
 * 0005).  Other packets are not kept, and NPF changes them in place.
 *
 * The LWIP service is single-threaded: NPF runs on the service's only thread,
 * which is registered for NPF's epoch-based reclamation once.  NPF's garbage
 * collection of expired connections runs from a timer here, as NPF has no
 * worker threads in this setup.
 */

#include "lwip.h"
#include "ifaddr.h"

#include "lwip/inet_chksum.h"
#include "lwip/ip4_frag.h"
#include "lwip/prot/ip4.h"
#include "lwip/prot/ip6.h"
#include "lwip/prot/tcp.h"

#include <sys/sha2.h>

#include <npfkern_minix.h>

#define PFIL_GC_INTERVAL	1	/* seconds between NPF G/C runs */

static npf_t *pfil_npf;		/* the NPF instance */
static int pfil_active;		/* is packet filtering on? */
static int pfil_dir;		/* direction of the packet in NPF */
static int pfil_reassembled;	/* did NPF reassemble the packet? */
static int pfil_reinject;	/* is lwIP processing a reassembled packet? */
static minix_timer_t pfil_timer;	/* NPF garbage collection timer */
static int pfil_timer_set;	/* is the G/C timer running? */

#define PFIL_PBUF(m)	((struct pbuf *)(void *)(m))
#define PFIL_CPBUF(m)	((const struct pbuf *)(const void *)(m))
#define PFIL_MBUF(p)	((struct mbuf *)(void *)(p))

/*
 * NPF mbuf operations on lwIP pbuf chains.
 */

/*
 * Allocate a packet.  NPF uses this only to build TCP RST and ICMP replies
 * for "return" rules, which its standalone form cannot send anyway (it has no
 * ip_output()).  Fail the allocation, which makes NPF skip the reply.
 */
static struct mbuf *
pfil_m_alloc(npf_t * npf __unused, unsigned int type __unused,
	size_t len __unused)
{

	return NULL;
}

static void
pfil_m_free(struct mbuf * m)
{

	pbuf_free(PFIL_PBUF(m));
}

static void *
pfil_m_getdata(const struct mbuf * m)
{

	return PFIL_CPBUF(m)->payload;
}

static struct mbuf *
pfil_m_getnext(struct mbuf * m)
{

	return PFIL_MBUF(PFIL_PBUF(m)->next);
}

static size_t
pfil_m_getlen(const struct mbuf * m)
{

	return PFIL_CPBUF(m)->len;
}

static size_t
pfil_m_getchainlen(const struct mbuf * m)
{

	return PFIL_CPBUF(m)->tot_len;
}

/*
 * Make sure that the first 'len' bytes of the packet are contiguous in memory.
 * lwIP pbufs cannot be rearranged in place, so if the first pbuf is too short,
 * replace the chain with a copy whose first pbuf is as large as possible.  We
 * cannot allocate a single buffer of more than MEMPOOL_BUFSIZE bytes (see
 * mempool.c), so that is the most we can make contiguous.  The headers that
 * NPF looks at practically always fit in the first pbuf, so this should be
 * rare.  NPF requires that *mp remain valid on failure.
 */
static bool
pfil_m_ensure_contig(struct mbuf ** mp, size_t len)
{
	struct pbuf *p, *q;

	p = PFIL_PBUF(*mp);

	if (len <= p->len)
		return true;
	if (len > p->tot_len || len > MEMPOOL_BUFSIZE)
		return false;

	/* The first pbuf of the copy has MIN(tot_len, MEMPOOL_BUFSIZE) bytes. */
	if ((q = pchain_alloc(PBUF_RAW, p->tot_len)) == NULL)
		return false;

	if (pbuf_copy(q, p) != ERR_OK) {
		pbuf_free(q);

		return false;
	}

	pbuf_free(p);
	*mp = PFIL_MBUF(q);
	return true;
}

/*
 * Make sure that the first 'len' bytes of the packet can be written to.  The
 * standalone NPF never calls this, because it considers all mbufs writable.
 * All pbuf data that NPF gets to see is indeed writable.
 */
static bool
pfil_m_ensure_writable(struct mbuf ** mp __unused, size_t len __unused)
{

	return true;
}

/*
 * Packet tags are not supported.  Note that error numbers returned to NPF must
 * be positive: libnpfkern is not built with _SYSTEM, unlike this service.
 */
static int
pfil_m_get_tag(const struct mbuf * m __unused, uint32_t * tag __unused)
{

	return -ENOTSUP;
}

static int
pfil_m_set_tag(struct mbuf * m __unused, uint32_t tag __unused)
{

	return -ENOTSUP;
}

static const npf_mbufops_t pfil_mbufops = {
	.alloc			= pfil_m_alloc,
	.free			= pfil_m_free,
	.getdata		= pfil_m_getdata,
	.getnext		= pfil_m_getnext,
	.getlen			= pfil_m_getlen,
	.getchainlen		= pfil_m_getchainlen,
	.ensure_contig		= pfil_m_ensure_contig,
	.ensure_writable	= pfil_m_ensure_writable,
	.get_tag		= pfil_m_get_tag,
	.set_tag		= pfil_m_set_tag,
};

/*
 * NPF interface operations on ifdevs.  NPF keeps a small per-interface value
 * (an interface ID of its own) in the "meta" field.
 */

static const char *
pfil_if_getname(npf_t * npf __unused, struct ifnet * ifp)
{

	return ifdev_get_name((struct ifdev *)ifp);
}

static struct ifnet *
pfil_if_lookup(npf_t * npf __unused, const char * name)
{

	return (struct ifnet *)ifdev_find_by_name(name);
}

static void
pfil_if_flush(npf_t * npf __unused, void * arg)
{
	struct ifdev *ifdev;

	for (ifdev = NULL; (ifdev = ifdev_enum(ifdev)) != NULL; )
		ifdev->ifdev_npf = arg;
}

static void *
pfil_if_getmeta(npf_t * npf __unused, const struct ifnet * ifp)
{

	return ((const struct ifdev *)ifp)->ifdev_npf;
}

static void
pfil_if_setmeta(npf_t * npf __unused, struct ifnet * ifp, void * arg)
{

	((struct ifdev *)ifp)->ifdev_npf = arg;
}

static const npf_ifops_t pfil_ifops = {
	.getname	= pfil_if_getname,
	.lookup		= pfil_if_lookup,
	.flush		= pfil_if_flush,
	.getmeta	= pfil_if_getmeta,
	.setmeta	= pfil_if_setmeta,
};

/*
 * IPv4 reassembly for NPF, with lwIP's reassembly code.  NPF calls this for an
 * incoming fragment when its "ip4.reassembly" parameter is set (the default).
 * On return, *mp is the full datagram, or NULL if the fragment was queued (or
 * dropped) by lwIP.  lwIP then never sees the fragments, only the result.
 *
 * NPF also reassembles outgoing fragments, which would turn them back into a
 * packet too large to send.  The output hook is called before fragmentation,
 * so these are packets that are fragments already when handed to lwIP, from
 * raw sockets with IP_HDRINCL.  Fail those: NPF drops them.
 */
int
npf_minix_ip_reass_packet(struct mbuf ** mp)
{
	struct pbuf *p;

	if (pfil_dir != PFIL_IN)
		return -EINVAL;		/* positive for NPF; see above */

	p = ip4_reass(PFIL_PBUF(*mp));

	*mp = PFIL_MBUF(p);

	if (p != NULL)
		pfil_reassembled = TRUE;

	return 0;
}

/*
 * A cryptographically strong random number generator for NPF: NAT port
 * selection, random IP IDs ("normalize") and random blocking ("rndblock").
 * The service has no other: lwIP's (see lwip_hook_rand()) is lrand48(), and
 * libc's arc4random() reads /dev/urandom, which a service cannot do.
 *
 * Output blocks are SHA256(key || counter).  After each refill of the output
 * buffer, the key is replaced by another such block, so that earlier output
 * cannot be recovered from the state.  Entropy from minix_rand32(), which is
 * RDRAND where the CPU has it, is hashed into the key on the first refill and
 * every PFIL_RAND_RESEED refills after that.  Without RDRAND, minix_rand32()
 * falls back to the time-stamp counter, which is much weaker, so the TCP ISN
 * secret is hashed into the key as well whenever userland sets it: the boot
 * scripts and etc/rs.lwip set it from /dev/random or a saved secret, after
 * every start of the service (see pfil_rand_mix()).
 */
#define PFIL_RAND_RESEED	256	/* refills between reseeds */

/*
 * memset() through a volatile pointer, which the compiler cannot elide as a
 * dead store: for wiping secrets from the stack.
 */
static void *(* const volatile pfil_wipe)(void *, int, size_t) = memset;

static uint8_t pfil_rand_key[SHA256_DIGEST_LENGTH];
static uint8_t pfil_rand_buf[SHA256_DIGEST_LENGTH];
static unsigned int pfil_rand_left;	/* unused bytes, at the buffer's end */
static unsigned int pfil_rand_refills;	/* refills since the last reseed */
static uint64_t pfil_rand_ctr;		/* block counter */

/*
 * Hash the key and a counter value into 'out', and advance the counter.
 */
static void
pfil_rand_block(uint8_t out[SHA256_DIGEST_LENGTH])
{
	SHA256_CTX ctx;

	SHA256_Init(&ctx);
	SHA256_Update(&ctx, pfil_rand_key, sizeof(pfil_rand_key));
	SHA256_Update(&ctx, (const uint8_t *)&pfil_rand_ctr,
	    sizeof(pfil_rand_ctr));
	SHA256_Final(out, &ctx);
	pfil_wipe(&ctx, 0, sizeof(ctx));

	pfil_rand_ctr++;
}

/*
 * Refill the output buffer, reseeding first if it is time.
 */
static void
pfil_rand_refill(void)
{
	SHA256_CTX ctx;
	uint32_t seed[8];
	unsigned int i;

	if (pfil_rand_refills == 0) {
		for (i = 0; i < __arraycount(seed); i++)
			seed[i] = minix_rand32();

		SHA256_Init(&ctx);
		SHA256_Update(&ctx, pfil_rand_key, sizeof(pfil_rand_key));
		SHA256_Update(&ctx, (const uint8_t *)seed, sizeof(seed));
		SHA256_Final(pfil_rand_key, &ctx);

		pfil_wipe(&ctx, 0, sizeof(ctx));
		pfil_wipe(seed, 0, sizeof(seed));
	}
	if (++pfil_rand_refills == PFIL_RAND_RESEED)
		pfil_rand_refills = 0;

	pfil_rand_block(pfil_rand_buf);
	pfil_rand_block(pfil_rand_key);		/* forget the old key */

	pfil_rand_left = sizeof(pfil_rand_buf);
}

/*
 * Hash secret material from userland into the key, and drop the output that
 * the old key made.  The material stays secret: it cannot be recovered from
 * the key, nor the key from NPF's output.
 */
void
pfil_rand_mix(const void * data, size_t len)
{
	SHA256_CTX ctx;

	SHA256_Init(&ctx);
	SHA256_Update(&ctx, pfil_rand_key, sizeof(pfil_rand_key));
	SHA256_Update(&ctx, (const uint8_t *)data, len);
	SHA256_Final(pfil_rand_key, &ctx);
	pfil_wipe(&ctx, 0, sizeof(ctx));

	pfil_wipe(pfil_rand_buf, 0, sizeof(pfil_rand_buf));
	pfil_rand_left = 0;
}

/*
 * Return 32 random bits, for NPF.
 */
uint32_t
npf_minix_rand32(void)
{
	uint32_t v;

	if (pfil_rand_left < sizeof(v))
		pfil_rand_refill();

	pfil_rand_left -= sizeof(v);
	memcpy(&v, &pfil_rand_buf[pfil_rand_left], sizeof(v));
	memset(&pfil_rand_buf[pfil_rand_left], 0, sizeof(v));

	return v;
}

/*
 * NPF asks this to report whether packet filtering is on.
 */
bool
npf_active_p(void)
{

	return pfil_active;
}

/*
 * Run a packet through NPF.  The caller keeps its own reference to 'p'.  NPF
 * gets a reference of its own, which it frees if it drops the packet.  Return
 * NULL if NPF dropped (or kept) the packet, or the packet to continue with,
 * holding NPF's reference: this is 'p' itself, or a replacement for it if NPF
 * made a copy or reassembled the packet.  If 'reassembledp' is not NULL, set
 * it to whether NPF reassembled the packet from fragments.
 */
static struct pbuf *
pfil_run(struct pbuf * p, struct netif * netif, int dir, int * reassembledp)
{
	struct mbuf *m;
	int odir, oreassembled;

	pbuf_ref(p);

	/*
	 * NPF may cause another packet to be sent before it returns: lwIP's
	 * reassembly code may send an ICMP time-exceeded message for a timed
	 * out fragment queue.  Keep the state of this packet across that.
	 */
	odir = pfil_dir;
	oreassembled = pfil_reassembled;

	m = PFIL_MBUF(p);
	pfil_dir = dir;
	pfil_reassembled = FALSE;

	(void)npfk_packet_handler(pfil_npf, &m,
	    (struct ifnet *)netif_get_ifdev(netif), dir);

	if (reassembledp != NULL)
		*reassembledp = pfil_reassembled;

	pfil_dir = odir;
	pfil_reassembled = oreassembled;

	return PFIL_PBUF(m);
}

/*
 * Copy back the contents of 'q', a contiguous copy of 'p' that NPF may have
 * changed, into 'p', and free 'q'.  Return TRUE on success, or FALSE if 'q'
 * is not the same size as 'p' anymore.
 */
static int
pfil_copyback(struct pbuf * p, struct pbuf * q)
{
	int r;

	r = (q->tot_len == p->tot_len && pbuf_copy(p, q) == ERR_OK);

	pbuf_free(q);

	return r;
}

/*
 * Filter an incoming packet.  Return 1 if the packet has been dealt with
 * (dropped, or handed to lwIP in reassembled form), or 0 if lwIP should
 * continue processing it.
 */
static int
pfil_input(struct pbuf * p, struct netif * inp)
{
	struct pbuf *q;
	int reassembled;

	if ((q = pfil_run(p, inp, PFIL_IN, &reassembled)) == p) {
		/* Pass, as is.  Drop NPF's reference. */
		pbuf_free(p);

		return 0;
	}

	if (q == NULL) {
		/* Blocked, or a fragment that lwIP queued for reassembly. */
		pbuf_free(p);

		return 1;
	}

	/* Pass, but NPF made a contiguous copy of the packet. */
	if (!reassembled) {
		if (pfil_copyback(p, q))
			return 0;

		pbuf_free(p);
		return 1;
	}

	/*
	 * Pass, but this is a packet that NPF has reassembled from fragments,
	 * the last of which was 'p'.  Hand the full packet to lwIP instead,
	 * without filtering it again.
	 */
	pbuf_free(p);

	pfil_reinject = TRUE;

	if (ip_input(q, inp) != ERR_OK)
		pbuf_free(q);

	pfil_reinject = FALSE;

	return 1;
}

/*
 * Return whether the given outgoing packet is a TCP segment.  lwIP's TCP does
 * not add IPv6 extension headers.
 */
static int
pfil_is_tcp(const struct pbuf * p)
{
	const struct ip_hdr *iphdr;

	if (p->len < IP_HLEN)
		return FALSE;

	iphdr = (const struct ip_hdr *)p->payload;

	switch (IPH_V(iphdr)) {
	case 4:
		return IPH_PROTO(iphdr) == IP_PROTO_TCP;
	case 6:
		return p->len >= IP6_HLEN && IP6H_NEXTH((const struct ip6_hdr *)
		    p->payload) == IP6_NEXTH_TCP;
	default:
		return FALSE;
	}
}

/*
 * Record whether an outgoing packet leaves the IPv4 header checksum or the
 * TCP checksum as zero for the outgoing interface to compute (loopback
 * interfaces skip them, and a driver may offload them), so that
 * pfil_fix_cksums() can put those zeros back after NPF modifies the packet.
 * Packets that already carry a non-zero checksum (such as forwarded packets
 * to non-offload interfaces, or raw IP_HDRINCL packets with user-computed
 * checksums) keep their checksums.
 */
static void
pfil_zero_cksums(const struct pbuf * p, struct netif * netif,
	int * zero_ipp, int * zero_tcpp)
{
	const struct ip_hdr *iphdr;
	const struct tcp_hdr *tcphdr;
	unsigned int hlen, proto;

	*zero_ipp = FALSE;
	*zero_tcpp = FALSE;

	if (p->len < IP_HLEN)
		return;

	iphdr = (const struct ip_hdr *)p->payload;

	switch (IPH_V(iphdr)) {
	case 4:
		if (!NETIF_CHECKSUM_ENABLED(netif, NETIF_CHECKSUM_GEN_IP) &&
		    IPH_CHKSUM(iphdr) == 0)
			*zero_ipp = TRUE;
		if ((IPH_OFFSET(iphdr) & PP_HTONS(IP_OFFMASK)) != 0)
			return;		/* not the first fragment */
		hlen = IPH_HL_BYTES(iphdr);
		if (hlen < IP_HLEN)
			return;
		proto = IPH_PROTO(iphdr);
		break;
	case 6:
		if (p->len < IP6_HLEN)
			return;
		hlen = IP6_HLEN;
		proto = IP6H_NEXTH((const struct ip6_hdr *)p->payload);
		break;
	default:
		return;
	}

	if (proto == IP_PROTO_TCP && p->len >= hlen + TCP_HLEN &&
	    !NETIF_CHECKSUM_ENABLED(netif, NETIF_CHECKSUM_GEN_TCP)) {
		tcphdr = (const struct tcp_hdr *)((const uint8_t *)p->payload +
		    hlen);
		if (tcphdr->chksum == 0)
			*zero_tcpp = TRUE;
	}
}

/*
 * Undo NPF's updates to checksums that were left zero for the outgoing
 * interface.  NPF leaves zero UDP checksums alone already ("no checksum").
 */
static void
pfil_fix_cksums(struct pbuf * p, int zero_ip, int zero_tcp)
{
	struct ip_hdr *iphdr;
	struct tcp_hdr *tcphdr;
	unsigned int hlen;

	if (!zero_ip && !zero_tcp)
		return;
	if (p->len < IP_HLEN)
		return;

	iphdr = (struct ip_hdr *)p->payload;

	if (IPH_V(iphdr) == 4) {
		if (zero_ip)
			IPH_CHKSUM_SET(iphdr, 0);
		if (!zero_tcp)
			return;
		hlen = IPH_HL_BYTES(iphdr);
		if (hlen < IP_HLEN)
			return;
	} else if (IPH_V(iphdr) == 6) {
		if (p->len < IP6_HLEN)
			return;
		hlen = IP6_HLEN;
	} else
		return;

	if (zero_tcp && p->len >= hlen + TCP_HLEN) {
		tcphdr = (struct tcp_hdr *)((uint8_t *)p->payload + hlen);
		tcphdr->chksum = 0;
	}
}

/*
 * Filter an outgoing packet.  Return ERR_OK if the packet should be sent, or
 * an error if it is to be dropped.  The caller remains responsible for the
 * packet either way.  For locally generated packets, 'copyp' is not NULL, and
 * on success, *copyp may be set to a copy of the packet to send instead,
 * which lwIP frees once it has sent it.
 */
static err_t
pfil_output(struct pbuf * p, struct netif * netif, struct pbuf ** copyp)
{
	struct pbuf *c, *q;
	int rewrites, zero_ip, zero_tcp;

	/* Can NPF change the packet (NAT or rule procedure)? */
	rewrites = npf_minix_rewrites();
	zero_ip = zero_tcp = FALSE;
	if (rewrites)
		pfil_zero_cksums(p, netif, &zero_ip, &zero_tcp);

	/*
	 * For locally generated TCP segments (which lwIP keeps to retransmit
	 * them), give NPF a copy if it may change the packet.  Leave room for
	 * a link-layer header, as lwIP does, and keep the flags that lwIP
	 * looks at on output (multicast loop).  If NPF replaces the copy with
	 * a contiguous one, which has no such room (see pfil_m_ensure_contig()),
	 * copy the result back into it.
	 */
	if (copyp != NULL && rewrites && pfil_is_tcp(p)) {
		if ((c = pchain_alloc(PBUF_LINK, p->tot_len)) == NULL)
			return ERR_MEM;

		if (pbuf_copy(c, p) != ERR_OK) {
			pbuf_free(c);

			return ERR_MEM;
		}
		c->flags |= p->flags & (PBUF_FLAG_MCASTLOOP |
		    PBUF_FLAG_LLBCAST | PBUF_FLAG_LLMCAST);

		if ((q = pfil_run(c, netif, PFIL_OUT, NULL)) == c) {
			/* Drop NPF's reference. */
			pbuf_free(c);
		} else if (q == NULL) {
			pbuf_free(c);

			return ERR_RTE;
		} else if (!pfil_copyback(c, q)) {
			pbuf_free(c);

			return ERR_BUF;
		}

		pfil_fix_cksums(c, zero_ip, zero_tcp);

		/* lwIP sends the copy and frees it. */
		*copyp = c;
		return ERR_OK;
	}

	if ((q = pfil_run(p, netif, PFIL_OUT, NULL)) == p) {
		pbuf_free(p);
	} else if (q == NULL) {
		return ERR_RTE;
	} else if (!pfil_copyback(p, q))
		return ERR_BUF;

	pfil_fix_cksums(p, zero_ip, zero_tcp);

	return ERR_OK;
}

/*
 * lwIP hook for every incoming IPv4 packet, before lwIP processes it.  Return
 * 1 if the packet has been consumed, or 0 if lwIP should process it.
 */
int
lwip_hook_ip4_input(struct pbuf * p, struct netif * inp)
{
	struct ip_hdr *iphdr;
	unsigned int hlen, len;

	if (pfil_active && !pfil_reinject) {
		/*
		 * lwIP validates the IP header only after calling this hook.
		 * Leave packets with a bad header to lwIP, which drops them,
		 * so that NPF and lwIP's reassembly code get only valid ones.
		 * Remove link-layer padding just like lwIP does next.
		 */
		if (p->len < IP_HLEN)
			return 0;
		iphdr = (struct ip_hdr *)p->payload;
		hlen = IPH_HL_BYTES(iphdr);
		len = lwip_ntohs(IPH_LEN(iphdr));
		if (IPH_V(iphdr) != 4 || hlen < IP_HLEN || hlen > p->len ||
		    len < hlen || len > p->tot_len)
			return 0;
		/*
		 * Check the header checksum only where lwIP does: loopback
		 * interfaces may skip checksums altogether (see loopif.c).
		 */
		IF__NETIF_CHECKSUM_ENABLED(inp, NETIF_CHECKSUM_CHECK_IP) {
			if (inet_chksum(iphdr, hlen) != 0)
				return 0;
		}
		if (len < p->tot_len)
			pbuf_realloc(p, len);

		if (pfil_input(p, inp))
			return 1;
	}

	udpsock_ip4_input(p);

	return 0;
}

/*
 * lwIP hook for every incoming IPv6 packet, before lwIP processes it.
 */
int
lwip_hook_ip6_input(struct pbuf * p, struct netif * inp)
{
	struct ip6_hdr *ip6hdr;
	unsigned int len;

	if (pfil_active && !pfil_reinject) {
		/* As for IPv4.  lwIP does not reassemble before this hook. */
		if (p->len < IP6_HLEN)
			return 0;
		ip6hdr = (struct ip6_hdr *)p->payload;
		len = IP6_HLEN + IP6H_PLEN(ip6hdr);
		if (IP6H_V(ip6hdr) != 6 || len > p->tot_len)
			return 0;
		if (len < p->tot_len)
			pbuf_realloc(p, len);

		if (pfil_input(p, inp))
			return 1;
	}

	udpsock_ip6_input(p);

	return 0;
}

/*
 * lwIP hook for every outgoing IPv4 packet: see the top of this file.
 */
err_t
lwip_hook_ip4_output(struct pbuf * p, struct netif * netif,
	struct pbuf ** copyp)
{

	if (!pfil_active)
		return ERR_OK;

	return pfil_output(p, netif, copyp);
}

/*
 * lwIP hook for every outgoing IPv6 packet: see the top of this file.
 */
err_t
lwip_hook_ip6_output(struct pbuf * p, struct netif * netif,
	struct pbuf ** copyp)
{

	if (!pfil_active)
		return ERR_OK;

	return pfil_output(p, netif, copyp);
}

/*
 * Garbage-collect expired NPF connections, periodically.
 */
static void
pfil_gc(int arg __unused)
{

	npfk_gc(pfil_npf);

	/* Stop collecting while filtering is off: nothing gets added then. */
	if (pfil_active)
		set_timer(&pfil_timer, PFIL_GC_INTERVAL * sys_hz(), pfil_gc, 0);
	else
		pfil_timer_set = FALSE;
}

/*
 * A new interface has been added.
 */
void
pfil_ifattach(struct ifdev * ifdev)
{

	npfk_ifmap_attach(pfil_npf, (struct ifnet *)ifdev);

	/* Fill its address table, if NPF has one ("ifaddrs(em0)"). */
	npf_ifaddr_sync(pfil_npf, (struct ifnet *)ifdev);
}

/*
 * An interface is about to be removed.
 */
void
pfil_ifdetach(struct ifdev * ifdev)
{

	npfk_ifmap_detach(pfil_npf, (struct ifnet *)ifdev);

	/* Empty its address table, if NPF has one ("ifaddrs(em0)"). */
	npf_ifaddr_flush(pfil_npf, (struct ifnet *)ifdev);
}

/*
 * NPF's interface address tables: for "ifaddrs(em0)" in a configuration, NPF
 * keeps a table of em0's addresses, which follows them as they change.  NPF
 * fills the tables through the two functions below.  As on NetBSD, it does so
 * when it loads a configuration, when an interface comes or goes, and when an
 * address is added or deleted (see pfil_ifaddr_changed()).
 */

/*
 * Call 'func' with each IPv4 and IPv6 address of the given interface, as it
 * appears in packets (without a zone).  Leave out IPv4 0.0.0.0 (used while
 * DHCP is waiting for a lease) and IPv6 addresses that are not valid
 * (tentative or duplicated), which cannot be used as a source: those are also
 * the ones whose coming and going pfil_ifaddr_changed() hears about.
 */
void
npf_minix_ifaddrs(struct ifnet * ifp, void (*func)(void *, int, const void *),
	void * arg)
{
	struct ifdev *ifdev = (struct ifdev *)ifp;
	struct netif *netif = ifdev_get_netif(ifdev);
	ifaddr_v4_num_t num4;
	ifaddr_v6_num_t num6;

	for (num4 = 0; ifaddr_v4_enum(ifdev, &num4); num4++) {
		if (ip4_addr_isany(netif_ip4_addr(netif)))
			continue;
		func(arg, sizeof(netif_ip4_addr(netif)->addr),
		    &netif_ip4_addr(netif)->addr);
	}

	for (num6 = 0; ifaddr_v6_enum(ifdev, &num6); num6++) {
		if (ifaddr_v6_get_flags(ifdev, num6) &
		    (IN6_IFF_TENTATIVE | IN6_IFF_DUPLICATED))
			continue;
		func(arg, sizeof(netif_ip6_addr(netif, num6)->addr),
		    netif_ip6_addr(netif, num6)->addr);
	}
}

/*
 * Call 'func' with each interface.
 */
void
npf_minix_ifnets(npf_t * npf, void (*func)(npf_t *, struct ifnet *))
{
	struct ifdev *ifdev;

	for (ifdev = NULL; (ifdev = ifdev_enum(ifdev)) != NULL; )
		func(npf, (struct ifnet *)ifdev);
}

/*
 * The valid addresses of an interface have changed: an address has been
 * added or deleted, or an IPv6 address has become valid or stopped being
 * valid.  Update the interface's NPF address table now, as NetBSD's
 * npf_ifaddrhook() does, so that the table is current by the time the
 * request that changed the address returns.  NPF is never running here:
 * lwIP changes addresses only outside packet filtering.
 */
void
pfil_ifaddr_changed(struct ifdev * ifdev)
{

	if (pfil_npf != NULL)
		npf_ifaddr_sync(pfil_npf, (struct ifnet *)ifdev);
}

/*
 * Switch packet filtering on or off.
 */
void
pfil_set_active(int active)
{

	pfil_active = active;

	/*
	 * Start garbage collection once filtering is on, rather than at boot,
	 * so that a system that does not use NPF does not wake up for it.
	 */
	if (pfil_active && !pfil_timer_set) {
		set_timer(&pfil_timer, PFIL_GC_INTERVAL * sys_hz(), pfil_gc, 0);
		pfil_timer_set = TRUE;
	}
}

/*
 * Return the NPF instance, for the /dev/npf device.
 */
npf_t *
pfil_get_npf(void)
{

	return pfil_npf;
}

/*
 * Initialize the packet filter module.  This must be done before any
 * interfaces are added.
 */
void
pfil_init(void)
{

	if (npfk_sysinit(0 /*nworkers*/) != 0)
		panic("unable to initialize NPF");

	if ((pfil_npf = npfk_create(NPF_NO_GC, &pfil_mbufops, &pfil_ifops,
	    NULL)) == NULL)
		panic("unable to create NPF instance");

	/* This is the only thread that ever enters NPF. */
	npfk_thread_register(pfil_npf);

	/* The extensions and ALGs, as NetBSD's npf_init() sets them up. */
	(void)npf_ext_normalize_init(pfil_npf);
	(void)npf_ext_rndblock_init(pfil_npf);
	(void)npf_ext_ratelimit_init(pfil_npf);
	(void)npf_alg_icmp_init(pfil_npf);

	pfil_active = FALSE;
	pfil_reinject = FALSE;

	init_timer(&pfil_timer);
	pfil_timer_set = FALSE;
}
