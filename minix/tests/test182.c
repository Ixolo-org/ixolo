/*
 * test182: dynamic programs and libraries linked as lld links by default.
 *
 * This program and its library, libt182.so.0, are linked without the base
 * system's -z norelro and --no-rosegment, and with --enable-new-dtags (see
 * the Makefile), as third-party software is: their read-only data, text,
 * RELRO data and data come in four PT_LOAD segments, with a PT_GNU_RELRO, and
 * the program finds the library through a DT_RUNPATH, in a directory that is
 * not in the default search path.  The test checks that ld.elf_so:
 *
 * - loads both (the program does not run otherwise), and they really are
 *   such objects: more than two PT_LOAD segments, a PT_GNU_RELRO each, and
 *   DT_RUNPATH without DT_RPATH in the program, which is a dynamic PIE
 *   (ET_DYN: ld.elf_so relocates it too, so it runs away from its link-time
 *   address);
 * - relocates pointers under RELRO, and keeps data writable and bss zeroed,
 *   also the part of bss in the page where the data's file part ends;
 * - makes RELRO read-only once relocated: a write there faults with SIGSEGV,
 *   in the library and in the program.
 */
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/exec_elf.h>
#include <link.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

extern const char *const t182_names[];
extern int (*const t182_fptr)(int);
extern int t182_data;
extern char t182_bss[3 * 4096 + 100];
int t182_func(int);
const void *t182_relro_addr(void);

struct objinfo {
	int		found;
	uintptr_t	bias;		/* run-time less link-time address */
	int		nload;
	uintptr_t	relro;		/* run-time address, 0: none */
	int		runpath;
	int		rpath;
};

static struct objinfo prog, lib;

static void
scan_dynamic(struct objinfo *oi, const Elf_Dyn *dyn)
{

	for (; dyn->d_tag != DT_NULL; dyn++) {
		if (dyn->d_tag == DT_RUNPATH)
			oi->runpath = 1;
		if (dyn->d_tag == DT_RPATH)
			oi->rpath = 1;
	}
}

static int
phdr_cb(struct dl_phdr_info *info, size_t size, void *arg)
{
	struct objinfo *oi;
	int i, *nobj = arg;

	/* The program comes first. */
	if ((*nobj)++ == 0)
		oi = &prog;
	else if (info->dlpi_name != NULL &&
	    strstr(info->dlpi_name, "libt182.so") != NULL)
		oi = &lib;
	else
		return 0;
	oi->found = 1;
	oi->bias = info->dlpi_addr;
	for (i = 0; i < info->dlpi_phnum; i++) {
		const Elf_Phdr *ph = &info->dlpi_phdr[i];

		switch (ph->p_type) {
		case PT_LOAD:
			oi->nload++;
			break;
		case PT_GNU_RELRO:
			oi->relro = info->dlpi_addr + ph->p_vaddr;
			break;
		case PT_DYNAMIC:
			scan_dynamic(oi, (const Elf_Dyn *)(info->dlpi_addr +
			    ph->p_vaddr));
			break;
		}
	}
	return 0;
}

/* Write to 'addr' in a child: it must die of SIGSEGV. */
static void
expect_segv(volatile const void *addr, int err)
{
	pid_t pid;
	int status;

	if ((pid = fork()) == -1) {
		e(err);
		return;
	}
	if (pid == 0) {
		volatile char *p = (volatile char *)(uintptr_t)addr;

		*p = *p;
		_exit(0);
	}
	if (waitpid(pid, &status, 0) != pid)
		e(err + 1);
	else if (!WIFSIGNALED(status) || WTERMSIG(status) != SIGSEGV)
		e(err + 2);
}

int
main(int argc, char **argv)
{
	int i, nobj = 0;

	start(182);

	subtest = 1;
	(void)dl_iterate_phdr(phdr_cb, &nobj);
	if (!prog.found) e(1);
	if (!lib.found) e(2);
	if (prog.nload <= 2) e(3);
	if (lib.nload <= 2) e(4);
	if (prog.relro == 0) e(5);
	if (lib.relro == 0) e(6);
	if (!prog.runpath) e(7);
	if (prog.rpath) e(8);
	if (prog.bias == 0) e(9);		/* not relocated: not a PIE */

	subtest = 2;
	if (t182_func(1) != 183) e(10);
	if (t182_fptr(2) != 184) e(11);
	if (strcmp(t182_names[0], "zero") != 0 ||
	    strcmp(t182_names[2], "two") != 0) e(12);
	for (i = 0; i < (int)sizeof(t182_bss); i++)
		if (t182_bss[i] != 0) {
			e(13);
			break;
		}
	t182_bss[0] = 1;
	t182_bss[sizeof(t182_bss) - 1] = 1;
	t182_data = 5;
	if (t182_func(1) != 6) e(14);

	subtest = 3;
	expect_segv(t182_relro_addr(), 20);
	if (lib.relro != 0)
		expect_segv((const void *)lib.relro, 23);
	if (prog.relro != 0)
		expect_segv((const void *)prog.relro, 26);

	quit();
	return 0;
}
