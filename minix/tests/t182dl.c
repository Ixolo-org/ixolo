/*
 * test182's dlopen()ed library: full RELRO (-z relro -z now: its .got.plt is
 * under RELRO too), linked at address 0, as libraries usually are.
 */
#include <string.h>

int t182dl_func(int);
const void *t182dl_relro_addr(void);

/* Pointers under RELRO, relocated before it is made read-only. */
static int t182dl_add(int x) { return x + 1000; }
int (*const t182dl_fptr)(int) = t182dl_add;
const char *const t182dl_name = "t182dl";

int
t182dl_func(int x)
{

	/* strlen() is a PLT call, bound at load time (-z now). */
	return t182dl_fptr(x) + (int)strlen(t182dl_name);
}

/* The address of something under RELRO, for the test to write to. */
const void *
t182dl_relro_addr(void)
{

	return &t182dl_fptr;
}
