#!/bin/sh

# This script can be used to install packages from the
# the installation CD-ROM.

RC=/usr/etc/rc.package
# The packages' ABI version (ixolo-0.1) and uname -p (x86_64; uname -m is
# amd64), as setup(8) and pkgin use.
ABI=$(sed -n 's/^IXOLO_PKG_ABI=//p' /etc/os-release)
CDPATH=packages/$ABI/$(uname -p)/All
PACKSUM=pkg_summary.bz2

# Run user rc script
if [ -f "$RC" ]
then
	. "$RC"
fi

# Mount the CD: first the device that setup(8) recorded, then the one
# cdprobe(8) finds.  The recorded name can belong to another disk by now:
# after installing onto NVMe or virtio, the disks are numbered differently
# from when the CD was booted.
if ! mount | grep -q ' on /mnt '
then
	for dev in $cddrive $(cdprobe 2>/dev/null)
	do
		mount $dev /mnt >/dev/null 2>&1 || continue
		if [ -f /mnt/$CDPATH/$PACKSUM ]
		then
			echo "Mounted $dev on /mnt."
			break
		fi
		umount /mnt
	done
fi

# Find package summary
for i in / /mnt
do
	if [ -f $i/$CDPATH/$PACKSUM ]
	then
		(>&2 echo "Found package summary at $i/$CDPATH/$PACKSUM.")

		# Set package repo to CD and populate package db
		export PKG_REPOS=$i/$CDPATH/
		pkgin update

		# Run pkgin
		exec pkgin $@
	fi
done

echo "Can't find package summary. Please mount CD first at /mnt and make sure"
echo "that $CDPATH/$PACKSUM exists on the CD."
exit 1
