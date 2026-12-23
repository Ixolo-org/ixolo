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
# reads a block as a run of pages: only powers of two from 4 KB to 32 KB
# (MFS does not mount a block smaller than a page).
for bs in 1024 2048 12288 20480 65536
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

# 3. Large files (MFS_INCOMPAT_LARGE): mkfs.mfs sets the feature, which adds
# triple indirect blocks.  At 4 KB blocks a file may then end at
# (7 + 1024 + 1024^2 + 1024^3) * 4096 bytes, just over 4 TiB; it used to end
# at (7 + 1024 + 1024^2) * 4096, just over 4 GiB.
mkfs.mfs -B 4096 $ramdev >/dev/null 2>&1 || bomb "mkfs.mfs failed"
set -- `dd if=$ramdev bs=1 skip=1064 count=1 2>/dev/null | od -An -tx1`
[ $(( 0x$1 & 8 )) -ne 0 ] || bomb "mkfs.mfs did not set the large-file feature (incompat 0x$1)"
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount"
used0=`df -k $mp | tail -1 | awk '{ print $3 }'`
max=4402345701376
offsets="0 4299190271 4299190272 5368709120 107374182400 1099511627776 $((max - 1))"
for off in $offsets
do
	printf X | dd of=$mp/big bs=1 seek=$off conv=notrunc >/dev/null 2>&1 ||
		bomb "cannot write at offset $off"
done
if printf X | dd of=$mp/big bs=1 seek=$max conv=notrunc >/dev/null 2>&1
then bomb "wrote past the largest file size"
fi
[ "`ls -l $mp/big | awk '{ print $5 }'`" = "$max" ] || bomb "wrong size `ls -l $mp/big`"
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"
/sbin/fsck_mfs $ramdev </dev/null >$mp.fsck 2>&1 || {
	cat $mp.fsck
	bomb "fsck_mfs failed"
}
if grep -i -E "zone in|in use in|error|missing|wrong|bad |duplicate|out-of-range" $mp.fsck >/dev/null
then cat $mp.fsck; bomb "fsck_mfs found problems"
fi
rm -f $mp.fsck
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot remount"
for off in $offsets
do
	[ "`dd if=$mp/big bs=1 skip=$off count=1 2>/dev/null`" = X ] ||
		bomb "lost the byte at offset $off"
done
# A hole reads as zeroes, also through all three levels.
[ "`dd if=$mp/big bs=1 skip=2199023255552 count=1 2>/dev/null | od -An -tx1 | tr -d ' \n'`" = 00 ] ||
	bomb "a hole did not read as zero"
# Truncating frees every block (and skips the holes rather than visiting
# a billion zones).
: >$mp/big || bomb "cannot truncate"
rm -f $mp/big
used1=`df -k $mp | tail -1 | awk '{ print $3 }'`
[ "$used0" = "$used1" ] || bomb "blocks in use: $used0 before, $used1 after"
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"

# 4. Running out of space part way down a new path of indirect blocks must
# not leave the ones made on the way allocated.  Leave exactly three blocks
# free, then write where a data block and three new indirect blocks are
# needed: the data block and two indirect blocks fit, the third does not.
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot remount for ENOSPC"
# A file of one block uses one zone and no indirect block: make three,
# fill the rest, then delete the three.
for i in 1 2 3
do
	dd if=/dev/zero of=$mp/pad$i bs=4096 count=1 >/dev/null 2>&1 ||
		bomb "cannot write pad$i"
done
dd if=/dev/zero of=$mp/fill bs=4096 >/dev/null 2>&1
rm -f $mp/pad1 $mp/pad2 $mp/pad3
free=`df -k $mp | tail -1 | awk '{ print int($4 / 4) }'`
[ "$free" = 3 ] || bomb "cannot leave three blocks free ($free)"
used0=`df -k $mp | tail -1 | awk '{ print $3 }'`
if printf X | dd of=$mp/big bs=1 seek=1099511627776 conv=notrunc >/dev/null 2>&1
then bomb "wrote with no room for the indirect blocks"
fi
rm -f $mp/big
used1=`df -k $mp | tail -1 | awk '{ print $3 }'`
[ "$used0" = "$used1" ] || bomb "ENOSPC leaked blocks: $used0 before, $used1 after"
rm -f $mp/fill
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount after ENOSPC"
/sbin/fsck_mfs $ramdev </dev/null >$mp.fsck 2>&1 || {
	cat $mp.fsck
	bomb "fsck_mfs failed after ENOSPC"
}
if grep -i -E "zone in|in use in|error|missing|wrong|bad |duplicate|out-of-range" $mp.fsck >/dev/null
then cat $mp.fsck; bomb "fsck_mfs found problems after ENOSPC"
fi
rm -f $mp.fsck

# 5. MFS_INCOMPAT_LARGE keeps 32-bit bit map counts in s_v4_reserved[2..3]
# (bytes 1024 + 56 and + 60).  A zone map count of 0xffffffff is corrupt:
# it must not mount (it used to make mount count four billion blocks).
printf '\377\377\377\377' | dd of=$ramdev bs=1 seek=1084 count=4 conv=notrunc \
	>/dev/null 2>&1 || bomb "cannot patch the zone map count"
if mount -r $ramdev $mp >/dev/null 2>&1
then
	umount $ramdev >/dev/null 2>&1
	bomb "mounted a file system with a zone map of 0xffffffff blocks"
fi

# 6. Nanosecond times (MFS_COMPAT_NSEC): kept in the inode, across a
# remount, and copied by touch -r.  touch sets the current time; without a
# TSC the clock moves in ticks, so the fraction may be zero now and then:
# try a few times.
mkfs.mfs -B 4096 $ramdev >/dev/null 2>&1 || bomb "mkfs.mfs failed"
set -- `dd if=$ramdev bs=1 skip=1060 count=1 2>/dev/null | od -An -tx1`
[ $(( 0x$1 & 2 )) -ne 0 ] || bomb "mkfs.mfs did not set the nanosecond feature (compat 0x$1)"
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount"
tries=0
while :
do
	# A new file each time: the birth time is set only when it is made.
	rm -f $mp/t
	touch $mp/t || bomb "cannot touch"
	m1=`stat -f '%.9Fm' $mp/t`
	case "$m1" in
	*.000000000) ;;
	*.?????????) break ;;
	*) bomb "stat printed no nanoseconds: $m1" ;;
	esac
	tries=$((tries + 1))
	[ $tries -lt 10 ] || bomb "mtime always has whole seconds: $m1"
	sleep 1
done
b1=`stat -f '%.9FB' $mp/t`
case "$b1" in
*.000000000) bomb "birth time has whole seconds: $b1" ;;
esac
touch -r $mp/t $mp/u || bomb "touch -r failed"
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot remount"
[ "`stat -f '%.9Fm' $mp/t`" = "$m1" ] || bomb "mtime $m1 became `stat -f '%.9Fm' $mp/t`"
[ "`stat -f '%.9FB' $mp/t`" = "$b1" ] || bomb "birth time $b1 became `stat -f '%.9FB' $mp/t`"
[ "`stat -f '%.9Fm' $mp/u`" = "$m1" ] || bomb "touch -r gave `stat -f '%.9Fm' $mp/u`, not $m1"
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"

# 7. Superblock extension (MFS_RO_COMPAT_SBX): a UUID, a backup superblock
# and a CRC-32C.  The superblock fields are at byte 1024 of the device:
# ro_compat at +44, the UUID at +68, the backup block number at +84.
sbbyte() {	# offset count: the bytes as hex, run together
	dd if=$ramdev bs=1 skip=$1 count=$2 2>/dev/null | od -An -tx1 | tr -d ' \n'
}
mkfs.mfs -B 4096 $ramdev >/dev/null 2>&1 || bomb "mkfs.mfs failed"
f=`sbbyte 1068 1`
[ $(( 0x$f & 2 )) -ne 0 ] || bomb "mkfs.mfs did not set the superblock extension (ro_compat 0x$f)"
uuid1=`sbbyte 1092 16`
[ "$uuid1" != 00000000000000000000000000000000 ] || bomb "no UUID"
mkfs.mfs -B 4096 $ramdev >/dev/null 2>&1 || bomb "mkfs.mfs failed"
uuid2=`sbbyte 1092 16`
[ "$uuid1" != "$uuid2" ] || bomb "two file systems got the same UUID $uuid1"
set -- `dd if=$ramdev bs=1 skip=1108 count=4 2>/dev/null | od -An -tu4`
backup=`expr "$1" + 0`	# od pads with zeros: not octal
[ "$backup" -gt 0 ] || bomb "no backup superblock"
# MFS rewrites the superblock at mount and unmount: the checksum must follow.
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount"
echo data >$mp/d || bomb "cannot write"
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount after a clean unmount"
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"
# Damage a byte that no other check looks at (s_max_size, +16): MFS must
# refuse the volume, and fsck_mfs -b must bring the backup back.
printf '\001' | dd of=$ramdev bs=1 seek=1040 count=1 conv=notrunc >/dev/null 2>&1 ||
	bomb "cannot damage the superblock"
if mount $ramdev $mp >/dev/null 2>&1
then
	umount $ramdev >/dev/null 2>&1
	bomb "mounted a superblock with a bad checksum"
fi
/sbin/fsck_mfs -b $backup $ramdev </dev/null >$mp.fsck 2>&1
grep "restored the super block" $mp.fsck >/dev/null ||
	{ cat $mp.fsck; bomb "fsck_mfs -b $backup did not restore the superblock"; }
rm -f $mp.fsck
# The backup says clean (as mkfs.mfs made it); the restored copy must not,
# or fsck_mfs -p would skip the check it needs.  s_flags is at +14.
f=`sbbyte 1038 1`
[ $(( 0x$f & 1 )) -eq 0 ] || bomb "the restored superblock is marked clean"
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount the restored superblock"
[ "`cat $mp/d`" = data ] || bomb "lost data after the restore"
[ "`sbbyte 1092 16`" = "$uuid2" ] || bomb "the restore changed the UUID"
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"

# 8. Orphan list (MFS_RO_COMPAT_ORPHAN): a file deleted while open stays on
# the list (head at superblock +64) until its last close.  A copy of the
# device taken at that moment is what a crash would leave: fsck_mfs must
# accept it, and mounting it must free the file.
sbhead() { set -- `dd if=$ramdev bs=1 skip=1088 count=4 2>/dev/null | od -An -tu4`; expr "$1" + 0; }	# od pads with zeros
mkfs.mfs -B 4096 $ramdev >/dev/null 2>&1 || bomb "mkfs.mfs failed"
f=`sbbyte 1068 1`
[ $(( 0x$f & 4 )) -ne 0 ] || bomb "mkfs.mfs did not set the orphan list (ro_compat 0x$f)"
[ "`sbhead`" = 0 ] || bomb "a new file system has orphans"
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount"
used0=`df -k $mp | tail -1 | awk '{ print $3 }'`
dd if=/dev/zero of=$mp/o bs=65536 count=32 >/dev/null 2>&1 || bomb "cannot write"
sleep 1000 <$mp/o &
holder=$!
sleep 1
rm $mp/o || bomb "cannot remove"
sync
[ "`sbhead`" != 0 ] || bomb "a file deleted while open is not on the orphan list"
dd if=$ramdev of=mfs4crash.img bs=65536 >/dev/null 2>&1 || bomb "cannot copy the device"
kill $holder; wait $holder 2>/dev/null
sync
[ "`sbhead`" = 0 ] || bomb "the last close left the file on the orphan list"
[ "`df -k $mp | tail -1 | awk '{ print $3 }'`" = "$used0" ] || bomb "the last close did not free the file"
# A truncate puts the inode on the list while it frees, then takes it off.
dd if=/dev/zero of=$mp/t bs=65536 count=32 >/dev/null 2>&1 || bomb "cannot write"
: >$mp/t || bomb "cannot truncate"
rm $mp/t
sync
[ "`sbhead`" = 0 ] || bomb "a truncate left the file on the orphan list"
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"
# The "crash": put the copy back.
dd if=mfs4crash.img of=$ramdev bs=65536 >/dev/null 2>&1 || bomb "cannot restore the copy"
/sbin/fsck_mfs $ramdev </dev/null >$mp.fsck 2>&1
grep "orphaned inode" $mp.fsck >/dev/null || { cat $mp.fsck; bomb "fsck_mfs did not see the orphan"; }
if grep -i -E "zone in|in use in|error|missing|wrong|bad |duplicate|out-of-range" $mp.fsck >/dev/null
then cat $mp.fsck; bomb "fsck_mfs found problems with an orphan pending"
fi
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount the crashed copy"
[ "`df -k $mp | tail -1 | awk '{ print $3 }'`" = "$used0" ] || bomb "mounting did not free the orphan"
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"
[ "`sbhead`" = 0 ] || bomb "the orphan list is not empty after recovery"
/sbin/fsck_mfs $ramdev </dev/null >$mp.fsck 2>&1 ||
    { cat $mp.fsck; bomb "fsck_mfs failed after recovery"; }
if grep -i -E "orphan|zone in|in use in|error|missing|wrong|bad |duplicate|out-of-range" $mp.fsck >/dev/null
then cat $mp.fsck; bomb "fsck_mfs found problems after recovery"
fi
rm -f $mp.fsck
# A crash part way through freeing it: freeing sets the size to 0 first and
# commits on the way, so the inode can reach the disk with size 0 and zones
# still mapped.  Make that from the copy (d4_size is the first 8 bytes of the
# inode; the inode table follows the bit maps, whose 32-bit block counts are
# at +56 and +60): mounting must still free every zone.
dd if=mfs4crash.img of=$ramdev bs=65536 >/dev/null 2>&1 || bomb "cannot restore the copy"
rm -f mfs4crash.img
ino=`sbhead`
set -- `dd if=$ramdev bs=1 skip=1080 count=8 2>/dev/null | od -An -tu4`
nimap=`expr "$1" + 0`; nzmap=`expr "$2" + 0`
off=$(( (2 + nimap + nzmap) * 4096 + (ino - 1) * 128 ))
dd if=/dev/zero of=$ramdev bs=1 seek=$off count=8 conv=notrunc >/dev/null 2>&1 ||
	bomb "cannot clear the orphan's size"
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount the copy with size 0"
[ "`df -k $mp | tail -1 | awk '{ print $3 }'`" = "$used0" ] ||
	bomb "an orphan with size 0 kept its zones (`df -k $mp | tail -1 | awk '{ print $3 }'` in use, not $used0)"
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"
[ "`sbhead`" = 0 ] || bomb "the orphan list is not empty after recovery with size 0"
/sbin/fsck_mfs $ramdev </dev/null >$mp.fsck 2>&1 ||
    { cat $mp.fsck; bomb "fsck_mfs failed after recovery with size 0"; }
if grep -i -E "orphan|zone in|in use in|error|missing|wrong|bad |duplicate|out-of-range" $mp.fsck >/dev/null
then cat $mp.fsck; bomb "fsck_mfs found problems after recovery with size 0"
fi
rm -f $mp.fsck

# 9. A damaged orphan list must not take MFS down.  The superblock extension
# is turned off first (its checksum would refuse the edited superblock), then
# the head is pointed at an inode that is not an orphan: a free one (freeing
# it again panicked), a device (its zone 0 is the device number, not a
# block), and the root.  Each mount must finish, leave the list empty and
# the file system clean.
sethead() {	# inode number (< 65536): the new list head
	# The backup superblock keeps its zone, which fsck_mfs no longer knows
	# about once the extension is off: badlist() lets that one through.
	set -- $1 `dd if=$ramdev bs=1 skip=1108 count=4 2>/dev/null | od -An -tu4`
	backup=`expr "$2" + 0`
	f=`sbbyte 1068 1`
	printf "\\`printf %03o $(( 0x$f & ~2 ))`" |
	    dd of=$ramdev bs=1 seek=1068 count=1 conv=notrunc >/dev/null 2>&1 ||
	    bomb "cannot clear the superblock extension"
	printf "\\`printf %03o $(( $1 & 255 ))`\\`printf %03o $(( $1 >> 8 ))`\\000\\000" |
	    dd of=$ramdev bs=1 seek=1088 count=4 conv=notrunc >/dev/null 2>&1 ||
	    bomb "cannot set the orphan list head"
	[ "`sbhead`" = $1 ] || bomb "the orphan list head is `sbhead`, not $1"
}
badlist() {	# what: mount, check the list is gone and fsck is clean
	mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount with $1 on the orphan list"
	[ -d $mp ] && ls $mp >/dev/null || bomb "unusable after $1 on the orphan list"
	umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"
	[ "`sbhead`" = 0 ] || bomb "$1 left on the orphan list (head `sbhead`)"
	/sbin/fsck_mfs $ramdev </dev/null >$mp.fsck 2>&1 ||
	    { cat $mp.fsck; bomb "fsck_mfs failed after $1 on the orphan list"; }
	if grep -v "^zone $backup is missing\$" $mp.fsck |
	    grep -i -E "orphan|zone in|in use in|error|missing|wrong|bad |duplicate|out-of-range" >/dev/null
	then cat $mp.fsck; bomb "fsck_mfs found problems after $1 on the orphan list"
	fi
}
mkfs.mfs -B 4096 $ramdev >/dev/null 2>&1 || bomb "mkfs.mfs failed"
sethead 5
badlist "a free inode"
mkfs.mfs -B 4096 $ramdev >/dev/null 2>&1 || bomb "mkfs.mfs failed"
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount"
# Data around the zone the device number would name, should it be freed.
dd if=/dev/zero of=$mp/f bs=65536 count=32 >/dev/null 2>&1 || bomb "cannot write"
mknod $mp/c c 1 3 || bomb "cannot make a device"
c0=`ls -l $mp/c | awk '{ print $5 $6 }'`
set -- `ls -i $mp/c`; cino=$1
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"
sethead $cino
badlist "a device"
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount"
[ "`ls -l $mp/c | awk '{ print $5 $6 }'`" = "$c0" ] || bomb "recovery changed the device number"
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"
mkfs.mfs -B 4096 $ramdev >/dev/null 2>&1 || bomb "mkfs.mfs failed"
sethead 1
badlist "the root"
rm -f $mp.fsck

# fsck_mfs -a clears a damaged list itself; the inodes it named are then
# reached by nothing, and the inode and zone checks free them.
mkfs.mfs -B 4096 $ramdev >/dev/null 2>&1 || bomb "mkfs.mfs failed"
sethead 5
/sbin/fsck_mfs $ramdev </dev/null >$mp.fsck 2>&1
grep "orphan list names a free inode" $mp.fsck >/dev/null ||
	{ cat $mp.fsck; bomb "fsck_mfs did not report a list naming a free inode"; }
/sbin/fsck_mfs -a $ramdev </dev/null >$mp.fsck 2>&1 ||
	{ cat $mp.fsck; bomb "fsck_mfs -a failed on a damaged orphan list"; }
grep "clear the orphan list" $mp.fsck >/dev/null ||
	{ cat $mp.fsck; bomb "fsck_mfs -a did not clear the damaged orphan list"; }
[ "`sbhead`" = 0 ] || bomb "fsck_mfs -a left the orphan list head at `sbhead`"
/sbin/fsck_mfs $ramdev </dev/null >$mp.fsck 2>&1 ||
	{ cat $mp.fsck; bomb "fsck_mfs failed after clearing the list"; }
if grep -i -E "orphan|zone in|in use in|error|missing|wrong|bad |duplicate|out-of-range" $mp.fsck >/dev/null
then cat $mp.fsck; bomb "fsck_mfs found problems after clearing the list"
fi
rm -f $mp.fsck

# A dropped list leaves its other inodes with a next-pointer (d4_orphan_next,
# at +120 in the inode) but no place on the list.  fsck_mfs reports it, and
# MFS must still list such an inode when it is deleted while open: trusting
# the pointer used to leave it off, and a crash then leaked it.
inoff() {	# inode number: its byte offset on the device (4 KB blocks)
	set -- $1 `dd if=$ramdev bs=1 skip=1080 count=8 2>/dev/null | od -An -tu4`
	echo $(( (2 + `expr "$2" + 0` + `expr "$3" + 0`) * 4096 + ($1 - 1) * 128 ))
}
stale() {	# inode number: give it a next-pointer with an empty list
	printf '\377\377\377\377' | dd of=$ramdev bs=1 seek=$(( `inoff $1` + 120 )) \
	    count=4 conv=notrunc >/dev/null 2>&1 || bomb "cannot set a stale link"
}
mkfs.mfs -B 4096 $ramdev >/dev/null 2>&1 || bomb "mkfs.mfs failed"
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount"
used0=`df -k $mp | tail -1 | awk '{ print $3 }'`
dd if=/dev/zero of=$mp/s bs=65536 count=8 >/dev/null 2>&1 || bomb "cannot write"
dd if=/dev/zero of=$mp/s2 bs=4096 count=1 >/dev/null 2>&1 || bomb "cannot write"
set -- `ls -i $mp/s`; sino=$1
set -- `ls -i $mp/s2`; s2ino=$1
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"
stale $sino
stale $s2ino
/sbin/fsck_mfs $ramdev </dev/null >$mp.fsck 2>&1
grep "inode $sino has a stale orphan link" $mp.fsck >/dev/null ||
	{ cat $mp.fsck; bomb "fsck_mfs did not report a stale orphan link"; }
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount with a stale link"
sleep 1000 <$mp/s &
holder=$!
sleep 1
rm $mp/s || bomb "cannot remove"
sync
[ "`sbhead`" = $sino ] || bomb "a file with a stale orphan link was not listed (head `sbhead`)"
kill $holder; wait $holder 2>/dev/null
sync
[ "`sbhead`" = 0 ] || bomb "the last close left the file on the orphan list"
rm $mp/s2 || bomb "cannot remove"
[ "`df -k $mp | tail -1 | awk '{ print $3 }'`" = "$used0" ] || bomb "the files with stale links were not freed"
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"
# fsck_mfs -a clears a stale link.
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount"
dd if=/dev/zero of=$mp/s3 bs=4096 count=1 >/dev/null 2>&1 || bomb "cannot write"
set -- `ls -i $mp/s3`; s3ino=$1
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"
stale $s3ino
/sbin/fsck_mfs -a $ramdev </dev/null >$mp.fsck 2>&1 ||
	{ cat $mp.fsck; bomb "fsck_mfs -a failed on a stale orphan link"; }
off=`inoff $s3ino`
set -- `dd if=$ramdev bs=1 skip=$(( off + 120 )) count=4 2>/dev/null | od -An -tu4`
[ "`expr "$1" + 0`" = 0 ] || { cat $mp.fsck; bomb "fsck_mfs -a left the stale orphan link"; }
/sbin/fsck_mfs $ramdev </dev/null >$mp.fsck 2>&1 ||
	{ cat $mp.fsck; bomb "fsck_mfs failed after clearing a stale link"; }
if grep -i -E "orphan|zone in|in use in|error|missing|wrong|bad |duplicate|out-of-range" $mp.fsck >/dev/null
then cat $mp.fsck; bomb "fsck_mfs found problems after clearing a stale link"
fi
rm -f $mp.fsck

# 10. An interrupted truncate leaves zones mapped past the size (it lowers the
# size first; make it so by clearing the size of a file).  fsck_mfs stopped at
# the size after the first 128 entries of an indirect block and took the rest
# for free: they would be handed out twice.  MFS frees them all when the file
# goes.
clean() {	# what: fsck_mfs must find nothing wrong
	/sbin/fsck_mfs $ramdev </dev/null >$mp.fsck 2>&1
	if grep -i -E "orphan|zone in|in use in|error|missing|wrong|bad |duplicate|out-of-range|not free|nlink|link count|not updated|instead of|not cleared" $mp.fsck >/dev/null
	then cat $mp.fsck; bomb "fsck_mfs found problems $1"
	fi
	rm -f $mp.fsck
}
mkfs.mfs -B 4096 $ramdev >/dev/null 2>&1 || bomb "mkfs.mfs failed"
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount"
used0=`df -k $mp | tail -1 | awk '{ print $3 }'`
dd if=/dev/zero of=$mp/p bs=65536 count=32 >/dev/null 2>&1 || bomb "cannot write"
set -- `ls -i $mp/p`; pino=$1
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"
dd if=/dev/zero of=$ramdev bs=1 seek=`inoff $pino` count=8 conv=notrunc >/dev/null 2>&1 ||
	bomb "cannot clear the size"
clean "with zones mapped past the size"
mount $ramdev $mp >/dev/null 2>&1 || bomb "cannot mount"
rm $mp/p || bomb "cannot remove"
[ "`df -k $mp | tail -1 | awk '{ print $3 }'`" = "$used0" ] || bomb "the zones past the size were not freed"
umount $ramdev >/dev/null 2>&1 || bomb "cannot unmount"
clean "after removing a file with zones past its size"

rmdir $mp
echo ok
exit 0
