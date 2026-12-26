#!/bin/sh

# Tests of the ext2 file system server on file systems newfs_ext2fs makes,
# with 1 KB blocks (smaller than a page: VM's cache is off, and VM gets the
# pages of mmap()ed files one at a time) and 4 KB blocks: files large enough
# to go through single and double indirect blocks are written, read back
# after a remount (a cold cache), copied by cp (which mmap()s its source),
# a program is run from the file system, and fsck_ext2fs must find nothing
# wrong.  Then inodes are created on a file system with an inode count per
# group that is not a multiple of 32.  Runs as root, on a ramdisk of its own.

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

# 6 MB: past the 12 direct blocks and the blocks of the single indirect
# block (256 at 1 KB, 512 at 2 KB, 1024 at 4 KB).
dd if=/dev/urandom of=$src bs=65536 count=96 2>/dev/null ||
	bomb "cannot make the test file"
sum=`cksum <$src`

for bs in 1024 2048 4096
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
	cp $mp/big $mp/copy || bomb "cp failed at block size $bs"
	[ "`cksum <$mp/copy`" = "$sum" ] ||
		bomb "the copy differs at block size $bs"
	cp /bin/ls $mp/ls || bomb "cannot copy ls at block size $bs"
	$mp/ls $mp >/dev/null 2>&1 || bomb "cannot run ls at block size $bs"
	rm $mp/big $mp/copy || bomb "cannot remove at block size $bs"
	umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount at block size $bs"
	fsck_ext2fs -f -n $ramdev >/dev/null 2>&1 ||
		bomb "fsck_ext2fs found errors at block size $bs"
done

# 48 inodes per group (96 inodes, two groups at 1 KB blocks): an inode
# bitmap that does not fill its last 32-bit word must still give out the
# inodes in that word.
newfs_ext2fs -b 1024 -n 96 $ramdev >/dev/null 2>&1 ||
	bomb "newfs_ext2fs -n 96 failed"
mount -t ext2 $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount with -n 96"
i=0
while [ $i -lt 80 ]
do
	: >$mp/f$i || bomb "cannot create inode $i of 80 with 48 per group"
	i=$((i + 1))
done
rm $mp/f31 || bomb "cannot remove inode at bit 31 with 48 per group"
: >$mp/f31 || bomb "cannot reallocate inode at bit 31 with 48 per group"
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount with -n 96"
fsck_ext2fs -f -n $ramdev >/dev/null 2>&1 ||
	bomb "fsck_ext2fs found errors with -n 96"

# 16 inodes per group (32 inodes, two groups at 1 KB blocks): fewer than one
# full 32-bit word per group.
newfs_ext2fs -b 1024 -n 32 $ramdev >/dev/null 2>&1 ||
	bomb "newfs_ext2fs -n 32 failed"
mount -t ext2 $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount with -n 32"
i=0
while [ $i -lt 16 ]
do
	: >$mp/g$i || bomb "cannot create inode $i of 16 with 16 per group"
	i=$((i + 1))
done
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount with -n 32"
fsck_ext2fs -f -n $ramdev >/dev/null 2>&1 ||
	bomb "fsck_ext2fs found errors with -n 32"

rm -f $src
rmdir $mp
echo ok
exit 0
