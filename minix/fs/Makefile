.include <bsd.own.mk>

SUBDIR+=	mfs
SUBDIR+=	pfs

.if ${MKIMAGEONLY} == "no"
SUBDIR+=	ext2
SUBDIR+=	isofs
SUBDIR+=	vfat
SUBDIR+=	exfat
SUBDIR+=	procfs
SUBDIR+=	ptyfs
SUBDIR+=	tmpfs

.endif # ${MKIMAGEONLY} == "no"

.include <bsd.subdir.mk>
