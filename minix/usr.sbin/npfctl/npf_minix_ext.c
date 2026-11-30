/*
 * MINIX: npfctl(8)'s halves of the NPF extensions, built into npfctl.
 *
 * On NetBSD, npfctl loads /lib/npf/ext_<name>.so with dlopen() when a
 * configuration names an extension, and looks up its npfext_<name>_*
 * functions with dlsym().  MINIX builds npfctl statically, so npf_extmod.c
 * calls the functions below instead, which look the extensions up in a
 * table.  The table has the extensions that the LWIP service's NPF has:
 * normalize, ratelimit and rndblock, but not log (no npflog interface).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <npf.h>

int	npfext_normalize_param(nl_ext_t *, const char *, const char *);
int	npfext_ratelimit_param(nl_ext_t *, const char *, const char *);
int	npfext_rndblock_param(nl_ext_t *, const char *, const char *);

void *		npf_minix_ext_open(const char *);
void *		npf_minix_ext_sym(void *, const char *);
const char *	npf_minix_ext_error(void);

static const struct npf_minix_ext {
	const char *	name;		/* as in /lib/npf/ext_<name>.so */
	const char *	sym;		/* the one function it has */
	void *		func;
} npf_minix_exts[] = {
	{ "normalize",	"npfext_normalize_param",
	    (void *)npfext_normalize_param },
	{ "ratelimit",	"npfext_ratelimit_param",
	    (void *)npfext_ratelimit_param },
	{ "rndblock",	"npfext_rndblock_param",
	    (void *)npfext_rndblock_param },
};

static char npf_minix_ext_errbuf[128];

#define	NEXTS	(sizeof(npf_minix_exts) / sizeof(npf_minix_exts[0]))

/*
 * dlopen(): given the path npf_extmod.c makes, /lib/npf/ext_<name>.so,
 * return the extension's table entry, or NULL if there is none.
 */
void *
npf_minix_ext_open(const char *path)
{
	static const char prefix[] = "/lib/npf/ext_", suffix[] = ".so";
	const char *name;
	size_t len, i;

	len = strlen(path);
	if (strncmp(path, prefix, sizeof(prefix) - 1) == 0 &&
	    len > sizeof(prefix) - 1 + sizeof(suffix) - 1 &&
	    strcmp(path + len - (sizeof(suffix) - 1), suffix) == 0) {
		name = path + sizeof(prefix) - 1;
		len -= sizeof(prefix) - 1 + sizeof(suffix) - 1;
		for (i = 0; i < NEXTS; i++) {
			if (strlen(npf_minix_exts[i].name) == len &&
			    strncmp(npf_minix_exts[i].name, name, len) == 0)
				return (void *)&npf_minix_exts[i];
		}
	}

	snprintf(npf_minix_ext_errbuf, sizeof(npf_minix_ext_errbuf),
	    "%s: no such NPF extension on MINIX", path);
	return NULL;
}

/*
 * dlsym(): the extension's function, if that is the one asked for.  The
 * optional init and construct functions are never there.
 */
void *
npf_minix_ext_sym(void *handle, const char *sym)
{
	const struct npf_minix_ext *ext = handle;

	if (ext != NULL && strcmp(ext->sym, sym) == 0)
		return ext->func;

	snprintf(npf_minix_ext_errbuf, sizeof(npf_minix_ext_errbuf),
	    "%s: undefined symbol", sym);
	return NULL;
}

const char *
npf_minix_ext_error(void)
{

	return npf_minix_ext_errbuf;
}
