/*
 * The C-locale pieces that lib/libc/regex needs and libminc does not get
 * from libc's locale code.  regcomp.c, built without NLS as here, keeps
 * pointers to the is*() functions, so they have to be functions.  libminc
 * only ever runs in the C locale: the ctype table is ctype_.c's, there are
 * no multibyte characters, and collation is strcmp.
 */

#include <sys/cdefs.h>
#include <sys/types.h>
#include <ctype.h>
#include <limits.h>
#include <string.h>

size_t __mb_cur_max = 1;

#define	ISCTYPE(name, bits) \
int \
(name)(int c) \
{ \
	if (c < -1 || c > UCHAR_MAX) \
		return 0; \
	return (int)((_ctype_tab_ + 1)[c] & (bits)); \
}

ISCTYPE(isalnum, _CTYPE_A|_CTYPE_D)
ISCTYPE(isalpha, _CTYPE_A)
ISCTYPE(isblank, _CTYPE_BL)
ISCTYPE(iscntrl, _CTYPE_C)
ISCTYPE(isdigit, _CTYPE_D)
ISCTYPE(isgraph, _CTYPE_G)
ISCTYPE(islower, _CTYPE_L)
ISCTYPE(isprint, _CTYPE_R)
ISCTYPE(ispunct, _CTYPE_P)
ISCTYPE(isspace, _CTYPE_S)
ISCTYPE(isupper, _CTYPE_U)
ISCTYPE(isxdigit, _CTYPE_X)

int
strcoll(const char *s1, const char *s2)
{

	return strcmp(s1, s2);
}
