/* Test 199 - many mappings of one file page.
 *
 * Every mapping of a cached file page takes a reference on the page.  The
 * count was 8 bits, so after 255 mappings it wrapped and VM could free the
 * page while it was still mapped.  Map one page 300 times, touch every
 * mapping, unmap them in mixed order with some memory pressure in between,
 * and check that the contents stay right and the system keeps running.
 */
#include <sys/types.h>
#include <sys/mman.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

#define NMAPS	300
#define PRESSURE (32 * 1024 * 1024)

static char *maps[NMAPS];

static void
check(const char *p, unsigned char seed)
{
	size_t i;

	for (i = 0; i < 4096; i++)
		if ((unsigned char)p[i] != (unsigned char)(seed + i)) {
			e(1);
			return;
		}
}

static void
pressure(void)
{
	char *p;
	size_t i;

	if ((p = mmap(NULL, PRESSURE, PROT_READ | PROT_WRITE,
	    MAP_ANON | MAP_PRIVATE, -1, 0)) == MAP_FAILED)
		return;		/* not fatal: only adds pressure */
	for (i = 0; i < PRESSURE; i += 4096)
		p[i] = (char)i;
	munmap(p, PRESSURE);
}

int
main(int argc, char **argv)
{
	unsigned char buf[4096];
	int fd, i, pass;

	start(199);
	subtest = 1;

	for (i = 0; i < (int)sizeof(buf); i++)
		buf[i] = (unsigned char)(0x5a + i);
	if ((fd = open("t199", O_RDWR | O_CREAT | O_TRUNC, 0600)) < 0) e(2);
	if (write(fd, buf, sizeof(buf)) != sizeof(buf)) e(3);
	if (fsync(fd) != 0) e(4);

	for (i = 0; i < NMAPS; i++) {
		maps[i] = mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, fd, 0);
		if (maps[i] == MAP_FAILED) {
			e(5);
			maps[i] = NULL;
			continue;
		}
		check(maps[i], 0x5a);
	}

	/* Unmap in three interleaved passes, with pressure in between. */
	for (pass = 0; pass < 3; pass++) {
		for (i = pass; i < NMAPS; i += 3) {
			if (maps[i] == NULL)
				continue;
			check(maps[i], 0x5a);
			if (munmap(maps[i], 4096) != 0) e(6);
			maps[i] = NULL;
		}
		pressure();
		for (i = 0; i < NMAPS; i++)
			if (maps[i] != NULL)
				check(maps[i], 0x5a);
	}

	/* The file itself must still read back right. */
	memset(buf, 0, sizeof(buf));
	if (pread(fd, buf, sizeof(buf), 0) != sizeof(buf)) e(7);
	check((char *)buf, 0x5a);

	close(fd);
	unlink("t199");

	quit();
	return 0;
}
