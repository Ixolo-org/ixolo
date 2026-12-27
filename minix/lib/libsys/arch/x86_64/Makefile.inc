# Makefile for arch-dependent libsys code (amd64)
.include <bsd.own.mk>

HERE=${.CURDIR}/arch/x86_64
.PATH:  ${HERE}

SRCS+=  \
        get_randomness.c \
        ser_putc.c \
        spin.c \
        sys_eniop.c \
        sys_in.c \
        sys_out.c \
        sys_readbios.c \
        sys_sdevio.c \
        sys_umap_remote.c \
        sys_vinb.c \
        sys_vinl.c \
        sys_vinw.c \
        sys_voutb.c \
        sys_voutl.c \
        sys_voutw.c \
        tsc_util.c \
        vbox.c

CPPFLAGS+=        -I${HERE}/../../
