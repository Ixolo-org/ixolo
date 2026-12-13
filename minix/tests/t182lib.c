/*
 * The shared library of test182, linked as lld links by default (see the
 * Makefile): read-only data, text, RELRO data and data in four PT_LOAD
 * segments, with a PT_GNU_RELRO.  Its first address is not 0 (bsd.sys.mk's
 * image base), and it has initialised TLS: the TLS image is found
 * relative to where the library was loaded, not to its first page.
 */
#include <stddef.h>

int t182_func(int);
const void *t182_relro_addr(void);

/* Pointers that need relocations: in .data.rel.ro, under RELRO. */
const char *const t182_names[] = { "zero", "one", "two" };
int (*const t182_fptr)(int) = t182_func;

/* Writable data and bss: the last segment, its bss partly in the page
 * the file part ends in. */
int t182_data = 182;
__thread int t182_libtls = 1820;
char t182_bss[3 * 4096 + 100];

int
t182_func(int x)
{

	return x + t182_data;
}

/* The address of something under RELRO, for the test to write to. */
const void *
t182_relro_addr(void)
{

	return &t182_names[1];
}
