/*	$NetBSD: getfsspecname.c,v 1.8 2018/12/27 21:35:48 alnsn Exp $	*/

/*-
 * Copyright (c) 2012 The NetBSD Foundation, Inc.
 * All rights reserved.
 *
 * This code is derived from software contributed to The NetBSD Foundation
 * by Christos Zoulas.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE NETBSD FOUNDATION, INC. AND CONTRIBUTORS
 * ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
 * TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE FOUNDATION OR CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */
#include <sys/cdefs.h>
__RCSID("$NetBSD: getfsspecname.c,v 1.8 2018/12/27 21:35:48 alnsn Exp $");

#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/sysctl.h>
#include <sys/disk.h>

#include <stdio.h>
#include <vis.h>
#include <string.h>
#include <fstab.h>
#include <fcntl.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#include <util.h>

#if !defined(__minix)
#define COMPAT_DKWEDGE	/* To be removed */
#endif /* !defined(__minix) */

#if defined(__minix)
#include <sys/stat.h>
#include <ctype.h>
#include <dirent.h>

/*
 * UUID=<uuid>: find the disk, partition or subpartition under /dev whose
 * file system has that UUID.  MINIX has no wedges or disk labels with names,
 * but MFS v4 (with the superblock extension) and ext2/3/4 keep a volume UUID
 * in their superblock, which both start at byte 1024.
 */
#define UUID_SB_OFFSET		1024
#define UUID_MFS_MAGIC_OFF	24	/* s_magic */
#define UUID_MFS_V4_MAGIC	0x4d5b	/* SUPER_V4 */
#define UUID_MFS_ROCOMPAT_OFF	44	/* s_feature_ro_compat */
#define UUID_MFS_RO_COMPAT_SBX	0x2	/* MFS_RO_COMPAT_SBX */
#define UUID_MFS_UUID_OFF	68	/* s_uuid */
#define UUID_EXT2_MAGIC_OFF	56	/* s_magic */
#define UUID_EXT2_MAGIC		0xef53
#define UUID_EXT2_UUID_OFF	104	/* s_uuid */

static uint16_t
uuid_le16(const unsigned char *p)
{
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t
uuid_le32(const unsigned char *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	    ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int
uuid_parse(const char *s, unsigned char u[16])
{
	int i, n = 0, hi = -1, nonzero = 0;

	for (; *s != '\0'; s++) {
		if (*s == '-')
			continue;
		if (!isxdigit((unsigned char)*s) || n == 16)
			return -1;
		i = isdigit((unsigned char)*s) ? *s - '0' :
		    tolower((unsigned char)*s) - 'a' + 10;
		if (hi < 0)
			hi = i;
		else {
			u[n++] = (unsigned char)(hi << 4 | i);
			hi = -1;
		}
	}
	if (n != 16 || hi >= 0)
		return -1;
	for (i = 0; i < 16; i++)
		nonzero |= u[i];
	return nonzero ? 0 : -1;
}

/* Is `name' a block device name: cNdN[pN[sN]] or usb_diskN[pN[sN]]? */
static int
uuid_diskname(const char *name)
{
	const char *p = name;
	static const char parts[] = "cdps";
	int i;

	if (strncmp(p, "usb_disk", 8) == 0) {
		p += 8;
		if (!isdigit((unsigned char)*p))
			return 0;
		while (isdigit((unsigned char)*p))
			p++;
		i = 2; /* allow optional pN and sN suffixes below */
	} else {
		i = 0;
	}
	for (; parts[i] != '\0' && *p != '\0'; i++) {
		if (*p++ != parts[i] || !isdigit((unsigned char)*p))
			return 0;
		while (isdigit((unsigned char)*p))
			p++;
	}
	return i >= 2 && *p == '\0';
}

static const char *
uuid_lookup(char *buf, size_t bufsiz, const char *name)
{
	unsigned char want[16], sb[128];
	char path[MAXPATHLEN];
	struct dirent *de;
	struct stat st;
	uint16_t magic;
	uint32_t rocompat;
	DIR *d;
	int fd, n, savee = errno;

	if (uuid_parse(name, want) != 0) {
		snprintf(buf, bufsiz, "bad UUID `%s'", name);
		errno = EINVAL;
		return NULL;
	}
	if ((d = opendir("/dev")) == NULL) {
		savee = errno;
		strlcpy(buf, "cannot read /dev", bufsiz);
		errno = savee;
		return NULL;
	}
	while ((de = readdir(d)) != NULL) {
		if (!uuid_diskname(de->d_name))
			continue;
		n = snprintf(path, sizeof(path), "/dev/%s", de->d_name);
		if (n < 0 || (size_t)n >= sizeof(path))
			continue;
		if (stat(path, &st) == -1 || !S_ISBLK(st.st_mode))
			continue;
		if ((fd = open(path, O_RDONLY | O_CLOEXEC)) == -1)
			continue;
		if (pread(fd, sb, sizeof(sb), UUID_SB_OFFSET) != sizeof(sb)) {
			close(fd);
			continue;
		}
		close(fd);
		magic = uuid_le16(sb + UUID_MFS_MAGIC_OFF);
		rocompat = uuid_le32(sb + UUID_MFS_ROCOMPAT_OFF);
		if (magic == UUID_MFS_V4_MAGIC &&
		    (rocompat & UUID_MFS_RO_COMPAT_SBX) &&
		    memcmp(sb + UUID_MFS_UUID_OFF, want, 16) == 0)
			goto found;
		magic = uuid_le16(sb + UUID_EXT2_MAGIC_OFF);
		if (magic == UUID_EXT2_MAGIC &&
		    memcmp(sb + UUID_EXT2_UUID_OFF, want, 16) == 0)
			goto found;
	}
	closedir(d);
	snprintf(buf, bufsiz, "no file system with UUID `%s'", name);
	errno = ESRCH;
	return NULL;
found:
	closedir(d);
	if (strlcpy(buf, path, bufsiz) >= bufsiz) {
		if (bufsiz > 0)
			snprintf(buf, bufsiz, "device path too long: %s", path);
		errno = ENAMETOOLONG;
		return NULL;
	}
	errno = savee;
	return buf;
}
#endif /* defined(__minix) */

const char *
getfsspecname(char *buf, size_t bufsiz, const char *name)
{
	static const int mib[] = { CTL_HW, HW_DISKNAMES };
	static const unsigned int miblen = __arraycount(mib);
	char *drives, *dk, *p;
	size_t len;
	int fd, savee = errno;
	char *vname;

	p = drives = vname = NULL;
#if defined(__minix)
	if (strncasecmp(name, "UUID=", 5) == 0)
		return uuid_lookup(buf, bufsiz, name + 5);
#endif /* defined(__minix) */

	/*
	 * If the name starts with "ROOT.", replace it with "/dev/<root_device>",
	 * where <root_device> is the value of the kern.root_device sysctl. Any
	 * characters after the special "ROOT." token are appended to the end
	 * of this path.
	 */
	if (strncasecmp(name, "ROOT.", 5) == 0 && strchr(name, ':') == NULL) {
		static const int mib_root[] = { CTL_KERN, KERN_ROOT_DEVICE };
		static const unsigned int mib_rootlen = __arraycount(mib_root);

		strlcpy(buf, "/dev/", bufsiz);
		len = bufsiz - 5;
		if (sysctl(mib_root, mib_rootlen, buf + 5, &len, NULL, 0) == -1) {
			savee = errno;
			strlcpy(buf, "sysctl kern.root_device failed", bufsiz);
			goto out;
		}
		strlcat(buf, name + 5, bufsiz);
		return buf;
	}

	if (strncasecmp(name, "NAME=", 5) != 0) {
#ifdef COMPAT_DKWEDGE
		/*
		 * We try to open the disk name, and if we fail with EBUSY
		 * we use the name as the label to find the wedge.
		 */
		char rbuf[MAXPATHLEN];
		if (name[0] == '/') {
			if (getdiskrawname(rbuf, sizeof(rbuf), name) != NULL) {
				if ((fd = open(rbuf, O_RDONLY)) == -1) {
					if (errno == EBUSY) {
						name = strrchr(name, '/') + 1;
						goto search;
					}
				} else
					close(fd);
			}
		}
#endif
		strlcpy(buf, name, bufsiz);
		return buf;
	} else
		name += 5;

#ifdef COMPAT_DKWEDGE
search:
#endif
	vname = malloc(strlen(name) + 1);
	if (vname == NULL) {
		savee = errno;
		strlcpy(buf, "malloc failed", bufsiz);
		goto out;
	}

	strunvis(vname, name);

	if (sysctl(mib, miblen, NULL, &len, NULL, 0) == -1) {
		savee = errno;
		strlcpy(buf, "sysctl hw.disknames failed", bufsiz);
		goto out;
	}

	drives = malloc(len);
	if (drives == NULL) {
		savee = errno;
		strlcpy(buf, "malloc failed", bufsiz);
		goto out;
	}
	if (sysctl(mib, miblen, drives, &len, NULL, 0) == -1) {
		savee = errno;
		strlcpy(buf, "sysctl hw.disknames failed", bufsiz);
		goto out;
	}

	for (dk = strtok(drives, " "); dk != NULL; dk = strtok(NULL, " ")) {
		struct dkwedge_info dkw;
		if (strncmp(dk, "dk", 2) != 0)
			continue;
		fd = opendisk(dk, O_RDONLY, buf, bufsiz, 0);
		if (fd == -1)
			continue;
		if (ioctl(fd, DIOCGWEDGEINFO, &dkw) == -1) {
			savee = errno;
			snprintf(buf, bufsiz, "%s: getwedgeinfo", dk);
			(void)close(fd);
			goto out;
		}
		(void)close(fd);
		if (strcmp(vname, (char *)dkw.dkw_wname) == 0) {
			p = strstr(buf, "/rdk");
			goto good;
		}
	}
#ifdef COMPAT_DKWEDGE
	/* Last ditch effort assuming NAME=label, and label is a disk name */
	fd = opendisk(name, O_RDONLY, buf, bufsiz, 0);
	if (fd != -1) {
		close(fd);
		p = strstr(buf, "/r");
		goto good;
	}
#endif
	savee = ESRCH;
	snprintf(buf, bufsiz, "no match for `%s'", vname);
out:
	buf = NULL;
good:
	if (p++ != NULL) 
		strcpy(p, p + 1);
	free(drives);
	free(vname);
	errno = savee;
	return buf;
}
