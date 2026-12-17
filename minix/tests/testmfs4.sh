#!/bin/sh

# Tests of the MFS version 4 on-disk format: what mkfs.mfs makes and what
# MFS accepts at mount.  Runs as root, on a ramdisk of its own.

echo -n "mfs4 test "

ramdev=/dev/ram5
# Its own mount point: /mnt may hold the test suite itself.
mp=$(pwd)/mfs4mnt

bomb() {
	echo "$*"
	umount $ramdev >/dev/null 2>&1
	rmdir $mp 2>/dev/null
	exit 1
}

mkdir -p $mp || bomb "cannot make $mp"
ramdisk 8192 $ramdev >/dev/null || bomb "cannot set up $ramdev"

# 1. Block sizes.  MFS takes offsets within a block with %, and the cache
# reads a block as a run of pages: only powers of two from 4 KB to 32 KB.
for bs in 12288 20480 65536
do
	if mkfs.mfs -B $bs $ramdev >/dev/null 2>&1
	then bomb "mkfs.mfs accepted block size $bs"
	fi
done
for bs in 4096 8192 16384 32768
do
	mkfs.mfs -B $bs $ramdev >/dev/null 2>&1 ||
		bomb "mkfs.mfs refused block size $bs"
	mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount at block size $bs"
	echo "block size $bs" >$mp/f || bomb "cannot write at block size $bs"
	umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount at block size $bs"
	mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot remount at block size $bs"
	[ "`cat $mp/f`" = "block size $bs" ] || bomb "lost data at block size $bs"
	umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount at block size $bs"
done

# 2. A superblock that claims a block size that is not a power of two
# (12288, little endian 00 30 at byte 1024 + 28) must not mount.
mkfs.mfs -B 4096 $ramdev >/dev/null 2>&1 || bomb "mkfs.mfs failed"
printf '\000\060' | dd of=$ramdev bs=1 seek=1052 count=2 conv=notrunc \
	>/dev/null 2>&1 || bomb "cannot patch the superblock"
if mount $ramdev $mp >/dev/null 2>&1
then
	umount $ramdev >/dev/null 2>&1
	bomb "mounted a file system with 12288-byte blocks"
fi

rmdir $mp
echo ok
exit 0
