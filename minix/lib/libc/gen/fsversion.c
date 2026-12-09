/* This procedure examines a file system and figures out what it is: MFS
 * version 1 to 4, ext2, or ISO 9660.  It returns the result as one of the
 * FSVERSION_* values in <minix/minlib.h>, or -1 if it is none of them, or
 * cannot be read.  A typical call is:
 *
 *	n = fsversion("/dev/hd1", "df");
 *
 * The first argument is the special file for the file system.
 * The second is the program name, which is used in error messages.
 */

#include <sys/types.h>
#include <minix/config.h>
#include <minix/const.h>
#include <minix/minlib.h>
#include <minix/type.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>

#include "mfs/const.h"

#define MAGIC_OFFSET_MFS	0x18
#define MAGIC_OFFSET_EXT	0x38
#define MAGIC_OFFSET_ISO9660	0x8000
#define MAGIC_VALUE_EXT2	0xef53

static int check_super(const char *super, off_t offset, unsigned short magic)
{
	return (memcmp(super + offset, &magic, sizeof(magic)) == 0) ? 1 : 0;
}

int fsversion(char *dev, char *prog)
{
	char super[SUPER_BLOCK_BYTES];
	int result = -1, fd;

	if ((fd = open(dev, O_RDONLY)) < 0) {
		std_err(prog);
		std_err(" cannot open ");
		perror(dev);
		return(-1);
	}

	/* skip boot block */
	if (lseek(fd, (off_t) SUPER_BLOCK_BYTES, SEEK_SET) < 0 ||
	    read(fd, super, sizeof(super)) != sizeof(super)) {
		std_err(prog);
		std_err(" cannot read super block on ");
		perror(dev);
		close(fd);
		return(-1);
	}

	/* first check MFS, a valid MFS may look like EXT but not vice versa */
	if (check_super(super, MAGIC_OFFSET_MFS, SUPER_MAGIC)) {
		result = FSVERSION_MFS1;
		goto done;
	}
	else if (check_super(super, MAGIC_OFFSET_MFS, SUPER_V2)) {
		result = FSVERSION_MFS2;
		goto done;
	}
	else if (check_super(super, MAGIC_OFFSET_MFS, SUPER_V3)) {
		result = FSVERSION_MFS3;
		goto done;
	}
	else if (check_super(super, MAGIC_OFFSET_MFS, SUPER_V4)) {
		result = FSVERSION_MFS4;
		goto done;
	}

	/* check ext2 */
	if (check_super(super, MAGIC_OFFSET_EXT, MAGIC_VALUE_EXT2)) {
		result = FSVERSION_EXT2;
		goto done;
	}

	/* check ISO 9660 */
	if (lseek(fd, (off_t) MAGIC_OFFSET_ISO9660, SEEK_SET) >= 0 &&
	    read(fd, super, sizeof(super)) == sizeof(super)) {
		if (memcmp(super+1, "CD001", 5) == 0) {
			result = FSVERSION_ISO9660;
			goto done;
		}
	}

done:
	close(fd);
	return result;
}
