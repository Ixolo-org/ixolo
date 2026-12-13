/*	MINIX: getlocalename_l(3), POSIX.1-2024.	*/

#include <sys/cdefs.h>

#include "namespace.h"

#include <locale.h>
#include <stddef.h>

#include "setlocale_local.h"

/*
 * The name of the locale of 'category' (LC_CTYPE and co.) in 'loc', which
 * may be LC_GLOBAL_LOCALE: the locale of the whole program, as setlocale()
 * made it.  For LC_ALL, a name for all of them, which newlocale() and
 * setlocale() take back: one name if they all have it, else theirs
 * separated by slashes (newlocale() and setlocale() keep it up to date, so
 * this writes nothing, and works on LC_C_LOCALE, which is read-only).  NULL
 * for an invalid category.  The name stays valid until the locale is
 * changed or freed.
 */
const char *
getlocalename_l(int category, locale_t loc)
{

	if (category < LC_ALL || category >= _LC_LAST || loc == NULL)
		return NULL;
	if (category == LC_ALL)
		return loc->query;
	return loc->part_name[category];
}
