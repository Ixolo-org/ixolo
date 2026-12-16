# Makefile for arch-dependent TTY code (x86-64)
.include <bsd.own.mk>

HERE=${.CURDIR}/arch/x86_64
.PATH:  ${HERE}

SRCS +=	console.c keyboard.c rs232.c
