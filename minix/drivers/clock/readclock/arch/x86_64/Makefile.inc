# Makefile for arch-dependent readclock code (x86-64)
.include <bsd.own.mk>

HERE=${.CURDIR}/arch/x86_64
.PATH:  ${HERE}

SRCS += arch_readclock.c
