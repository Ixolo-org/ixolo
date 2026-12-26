# $NetBSD: Makefile,v 1.15.4.1 2026/10/24 11:24:30 martin Exp $

.include <bsd.own.mk>

TESTSDIR=	${TESTSBASE}/lib/libc/string
DBG=-g

COPTS.t_strcat.c+= ${CC_WNO_STRINGOP_TRUNCATION}

TESTS_C+=	t_bm
TESTS_C+=	t_index
TESTS_C+=	t_memchr
TESTS_C+=	t_memcpy
TESTS_C+=	t_memmem
TESTS_C+=	t_memset
TESTS_C+=	t_popcount
TESTS_C+=	t_strcat
TESTS_C+=	t_strchr
TESTS_C+=	t_strchrnul
TESTS_C+=	t_strcmp
TESTS_C+=	t_strcoll
TESTS_C+=	t_stpcpy
TESTS_C+=	t_strcpy
TESTS_C+=	t_strcspn
TESTS_C+=	t_strerror
TESTS_C+=	t_stresep
TESTS_C+=	t_strlen
TESTS_C+=	t_strndup
TESTS_C+=	t_strpbrk
TESTS_C+=	t_strrchr
TESTS_C+=	t_rindex
TESTS_C+=	t_strspn
TESTS_C+=	t_strtok
TESTS_C+=	t_swab
TESTS_C+=	t_wcsncat
TESTS_C+=	t_wcslen

WARNS=		4

TESTS_C+=	t_wcschr

# Explicitly tries to test this case
COPTS.t_memchr.c+=	${CC_WNO_STRINGOP_OVERREAD}
COPTS.t_strlen.c+=	${CC_WNO_STRINGOP_OVERREAD}

.include <bsd.test.mk>
