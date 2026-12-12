/*	MINIX: getlocalename_l(3), POSIX.1-2024.	*/

#include <sys/cdefs.h>

#include "namespace.h"

#include <locale.h>
#include <stddef.h>

#include "setlocale_local.h"

/*
 * The name of the locale of 'category' (LC_CTYPE and co., not LC_ALL) in
 * 'loc', which may be LC_GLOBAL_LOCALE: the locale of the whole program, as
 * setlocale() made it.  NULL for an invalid category.  The name stays valid
 * until the locale is changed or freed.
 */
const char *
getlocalename_l(int category, locale_t loc)
{

	if (category <= LC_ALL || category >= _LC_LAST || loc == NULL)
		return NULL;
	return loc->part_name[category];
}
