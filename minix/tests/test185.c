/*
 * test185: reading a file larger than 4 GiB near "4 GiB before the end".
 *
 * MFS's fs_readwrite() cut the bytes left in the file to 32 bits when it
 * limited a chunk to them.  With between 4 GiB and 4 GiB plus a block left,
 * amd64 got a chunk of more than 4 GiB (and the count of bytes to go
 * underflowed), i386 a chunk of 0 (and looped for ever).
 *
 * The test makes a sparse file of 4 GiB + 1 MiB in the current directory
 * and reads from 4 GiB + 100 bytes before its end: the read must give the
 * whole buffer, all zeroes (it is in a hole), and the bytes written around it
 * must read back.  A file system that cannot hold such a file (EFBIG: a V3
 * or a plain V4 MFS, which keep a 32-bit size) is not tested.
 */
#include <sys/types.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

#define GIB4	((off_t) 1 << 32)
#define SIZE	(GIB4 + (1 << 20))	/* the file's size */
#define BUFSZ	8192

int
main(void)
{
	static char buf[BUFSZ];
	off_t off;
	ssize_t r;
	int fd, i;

	start(185);

	if ((fd = open("big", O_RDWR | O_CREAT | O_TRUNC, 0600)) < 0) e(1);

	/* The last byte, which makes the file 4 GiB + 1 MiB long. */
	if (pwrite(fd, "z", 1, SIZE - 1) != 1) {
		if (errno == EFBIG) {
			/* No file this large here: nothing to test. */
			close(fd);
			unlink("big");
			quit();
		}
		e(2);
	}

	/* A byte just before the range read below, and one just after. */
	off = SIZE - (GIB4 + 100);
	if (pwrite(fd, "a", 1, off - 1) != 1) e(3);
	if (pwrite(fd, "b", 1, off + BUFSZ) != 1) e(4);

	/* bytes left at off: 4 GiB + 100, which is 100 in 32 bits. */
	memset(buf, 'x', sizeof(buf));
	r = pread(fd, buf, sizeof(buf), off);
	if (r != BUFSZ) e(5);
	for (i = 0; i < BUFSZ; i++)
		if (buf[i] != 0) {
			e(6);
			break;
		}

	/* The same range, one byte wider on each side. */
	r = pread(fd, buf, sizeof(buf), off - 1);
	if (r != BUFSZ || buf[0] != 'a') e(7);
	r = pread(fd, buf, 2, off + BUFSZ - 1);
	if (r != 2 || buf[0] != 0 || buf[1] != 'b') e(8);

	/* And the end of the file. */
	r = pread(fd, buf, sizeof(buf), SIZE - 1);
	if (r != 1 || buf[0] != 'z') e(9);
	r = pread(fd, buf, sizeof(buf), SIZE);
	if (r != 0) e(10);

	close(fd);
	if (unlink("big") != 0) e(11);

	quit();
	return 0;
}
