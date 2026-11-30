/*
 * MINIX: npfctl(8)'s ioctls whose arguments point to further data.
 *
 * On NetBSD, IOC_NPF_STATS passes a pointer to the statistics buffer, and
 * IOC_NPF_TABLE an npf_ioctl_table_t, which points to the table name and,
 * for a list, to the entry buffer.  A MINIX ioctl argument cannot point to
 * further data, so /dev/npf takes these as other operations: a write of the
 * operation code (a uint64_t) and the request, then reads of the response
 * (see minix/net/lwip/npfdev.c).  npfctl.c and npf_cmd.c call this function
 * instead of ioctl(); it passes the other ioctls on.
 */

#include <sys/types.h>
#include <sys/ioctl.h>
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include <net/npf.h>

int	npf_minix_ioctl(int, unsigned long, void *);

/*
 * Perform an operation: write the operation code and the request, then read
 * up to 'resplen' bytes of the response into 'resp'.  Return the number of
 * bytes read, or -1 with errno set.
 */
static ssize_t
npf_minix_xfer(int fd, unsigned long cmd, const void *req, size_t reqlen,
    void *resp, size_t resplen)
{
	char buf[sizeof(uint64_t) + sizeof(npf_minix_table_t)];
	uint64_t cmd64 = cmd;
	size_t off;
	ssize_t r;

	assert(reqlen <= sizeof(npf_minix_table_t));
	memcpy(buf, &cmd64, sizeof(cmd64));
	if (reqlen > 0)
		memcpy(buf + sizeof(cmd64), req, reqlen);

	if ((r = write(fd, buf, sizeof(cmd64) + reqlen)) < 0)
		return -1;
	if ((size_t)r != sizeof(cmd64) + reqlen) {
		errno = EIO;
		return -1;
	}

	for (off = 0; off < resplen; off += (size_t)r) {
		if ((r = read(fd, (char *)resp + off, resplen - off)) < 0)
			return -1;
		if (r == 0)
			break;
	}
	return (ssize_t)off;
}

int
npf_minix_ioctl(int fd, unsigned long cmd, void *data)
{
	npf_ioctl_table_t *nct;
	npf_minix_table_t mt;
	void *statsbuf;
	ssize_t r;

	switch (cmd) {
	case IOC_NPF_STATS:
		/* The argument points to the pointer to the buffer. */
		memcpy(&statsbuf, data, sizeof(statsbuf));
		r = npf_minix_xfer(fd, cmd, NULL, 0, statsbuf,
		    NPF_STATS_SIZE);
		if (r < 0)
			return -1;
		if (r != NPF_STATS_SIZE) {
			errno = EIO;
			return -1;
		}
		return 0;

	case IOC_NPF_TABLE:
		nct = data;
		memset(&mt, 0, sizeof(mt));
		mt.nct_cmd = nct->nct_cmd;
		if (nct->nct_name == NULL) {
			errno = EFAULT;		/* as copyinstr() */
			return -1;
		}
		if (strlcpy(mt.nct_name, nct->nct_name, sizeof(mt.nct_name)) >=
		    sizeof(mt.nct_name)) {
			errno = ENAMETOOLONG;	/* as copyinstr() */
			return -1;
		}
		if (nct->nct_cmd != NPF_CMD_TABLE_LIST) {
			mt.nct_ent = nct->nct_data.ent;
			return (npf_minix_xfer(fd, cmd, &mt, sizeof(mt), NULL,
			    0) < 0) ? -1 : 0;
		}
		mt.nct_listlen = nct->nct_data.buf.len;
		r = npf_minix_xfer(fd, cmd, &mt, sizeof(mt),
		    nct->nct_data.buf.buf, nct->nct_data.buf.len);
		if (r < 0)
			return -1;
		if ((size_t)r % sizeof(npf_ioctl_ent_t) != 0) {
			errno = EIO;
			return -1;
		}
		/*
		 * npf_cmd.c prints entries while it counts buf.len down, one
		 * per entry, up to an entry with a zero address length.  Its
		 * buffer is zeroed, but a full one has no such entry, and
		 * buf.len is a size in bytes: leave the number of entries.
		 */
		nct->nct_data.buf.len = (size_t)r / sizeof(npf_ioctl_ent_t);
		return 0;

	default:
		return ioctl(fd, cmd, data);
	}
}
