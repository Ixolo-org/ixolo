.include <bsd.own.mk>

.if ${MKIMAGEONLY} == "no"
.  if ${MACHINE_ARCH} == "x86_64"
SUBDIR+=	ti1225
.  endif # x86_64
.endif # ${MKIMAGEONLY} == "no"

.if ${MACHINE_ARCH} == "x86_64"
SUBDIR+=	pci
.endif # ${MACHINE_ARCH} == "x86_64"

.include <bsd.subdir.mk>
