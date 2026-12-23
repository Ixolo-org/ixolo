#!/bin/sh

# Tests of the ext2 file system server on file systems newfs_ext2fs makes:
# files large enough to go through single and double indirect blocks are
# written, read back after a remount (a cold cache) and removed, and
# fsck_ext2fs must find nothing wrong.  Runs as root, on a ramdisk of its own.

echo -n "ext2 test "

ramdev=/dev/ram5
# Its own mount point: /mnt may hold the test suite itself.
mp=$(pwd)/ext2mnt
src=$(pwd)/ext2src

bomb() {
	echo "$*"
	umount $ramdev >/dev/null 2>&1
	rmdir $mp 2>/dev/null
	rm -f $src
	exit 1
}

mkdir -p $mp || bomb "cannot make $mp"
ramdisk 16384 $ramdev >/dev/null || bomb "cannot set up $ramdev"

# 6 MB: past the 12 direct blocks and, at 4 KB, past the 1024 blocks of the
# single indirect block too.
dd if=/dev/urandom of=$src bs=65536 count=96 2>/dev/null ||
	bomb "cannot make the test file"
sum=`cksum <$src`

for bs in 4096
do
	newfs_ext2fs -b $bs $ramdev >/dev/null 2>&1 ||
		bomb "newfs_ext2fs failed at block size $bs"
	mount -t ext2 $ramdev $mp >/dev/null 2>&1 ||
		bomb "cannot mount at block size $bs"
	cp $src $mp/big || bomb "cannot write at block size $bs"
	head -c 100000 $src >$mp/small || bomb "cannot write at block size $bs"
	umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount at block size $bs"
	mount -t ext2 $ramdev $mp >/dev/null 2>&1 ||
		bomb "cannot remount at block size $bs"
	[ "`cksum <$mp/big`" = "$sum" ] ||
		bomb "the large file changed at block size $bs"
	[ "`cksum <$mp/small`" = "`head -c 100000 $src | cksum`" ] ||
		bomb "the small file changed at block size $bs"
	rm $mp/big || bomb "cannot remove at block size $bs"
	umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount at block size $bs"
	fsck_ext2fs -f -n $ramdev >/dev/null 2>&1 ||
		bomb "fsck_ext2fs found errors at block size $bs"
done

rm -f $src
rmdir $mp
echo ok
exit 0
