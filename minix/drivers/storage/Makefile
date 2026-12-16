.include <bsd.own.mk>

.if ${MKIMAGEONLY} == "no"
.  if ${MACHINE_ARCH} == "x86_64"
SUBDIR+=	ahci
SUBDIR+=	fbd
SUBDIR+=	filter
.  endif # x86_64

.  if ${MACHINE_ARCH} == "x86_64"
SUBDIR+=	virtio_blk
.  endif # x86_64

.  if ${MACHINE_ARCH} == "x86_64"
SUBDIR+=	nvme
.  endif # x86_64

.  if ${MACHINE_ARCH} == "earm"
SUBDIR+=	mmc
.  endif # ${MACHINE_ARCH} == "earm"

SUBDIR+=	vnd
.endif # ${MKIMAGEONLY} == "no"

.if ${MACHINE_ARCH} == "x86_64"
SUBDIR+=	at_wini
.endif


# memory driver must be last for ramdisk image.
# Everything else must be done before ramdisk as it needs
# executables from other targets.
SUBDIR+=	.WAIT ramdisk .WAIT memory

.include <bsd.subdir.mk>
