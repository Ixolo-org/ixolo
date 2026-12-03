/* $NetBSD: crt0-common.c,v 1.13 2013/01/31 22:24:25 matt Exp $ */

/*
 * Copyright (c) 1998 Christos Zoulas
 * Copyright (c) 1995 Christopher G. Demetriou
 * All rights reserved.
 * 
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. All advertising materials mentioning features or use of this software
 *    must display the following acknowledgement:
 *          This product includes software developed for the
 *          NetBSD Project.  See http://www.NetBSD.org/ for
 *          information about NetBSD.
 * 4. The name of the author may not be used to endorse or promote products
 *    derived from this software without specific prior written permission.
 * 
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 * 
 * <<Id: LICENSE,v 1.2 2000/06/14 15:57:33 cgd Exp>>
 */

#include <sys/cdefs.h>
__RCSID("$NetBSD: crt0-common.c,v 1.13 2013/01/31 22:24:25 matt Exp $");

#include <sys/types.h>
#include <sys/exec.h>
#if !defined(__minix)
#include <sys/syscall.h>
#else
#include <string.h>
#endif /* !defined(__minix) */
#include <machine/profile.h>
#include <stdlib.h>
#include <unistd.h>

#include "rtld.h"

extern int main(int, char **, char **);

#ifndef HAVE_INITFINI_ARRAY
extern void	_init(void);
extern void	_fini(void);
#endif
extern void	_libc_init(void);

/*
 * Arrange for _DYNAMIC to be weak and undefined (and therefore to show up
 * as being at address zero, unless something else defines it).  That way,
 * if we happen to be compiling without -static but with without any
 * shared libs present, things will still work.
 */

__weakref_visible int rtld_DYNAMIC __weak_reference(_DYNAMIC);

#ifdef MCRT0
extern void	monstartup(u_long, u_long);
extern void	_mcleanup(void);
extern unsigned char __etext, __eprol;
#endif /* MCRT0 */

char		**environ;
struct ps_strings *__ps_strings = 0;

static char	 empty_string[] = "";
char		*__progname = empty_string;

__dead __dso_hidden void ___start(void (*)(void), const Obj_Entry *,
			 struct ps_strings *);

#if !defined(__minix)
#define	write(fd, s, n)	__syscall(SYS_write, (fd), (s), (n))
#else
#define	write(fd, s, n) /* NO write() from here on minix */
#endif /* !defined(__minix) */

#define	_FATAL(str)				\
do {						\
	write(2, str, sizeof(str)-1);		\
	_exit(1);				\
} while (0)

#ifdef HAVE_INITFINI_ARRAY
/*
 * If we are using INIT_ARRAY/FINI_ARRAY and we are linked statically,
 * we have to process these instead of relying on RTLD to do it for us.
 *
 * Since we don't need .init or .fini sections, just code them in C
 * to make life easier.
 */
/*
 * Reference the {pre,}init/fini-array bracket symbols *strongly*.  The linker
 * script defines them with PROVIDE_HIDDEN, which only fires for a strong
 * reference; a weak reference leaves them undefined (0) so the loops below
 * become no-ops and static binaries never run their .init_array constructors
 * (e.g. libc's __minix_init, which sets _minix_kerninfo).  This used to be
 * masked by -fno-use-init-array (constructors went to .ctors, run by
 * crtbegin), but clang >= 16 ignores that flag and always emits .init_array.
 */
extern const fptr_t __preinit_array_start[] __dso_hidden;
extern const fptr_t __preinit_array_end[] __dso_hidden;
extern const fptr_t __init_array_start[] __dso_hidden;
extern const fptr_t __init_array_end[] __dso_hidden;
extern const fptr_t __fini_array_start[] __dso_hidden;
extern const fptr_t __fini_array_end[] __dso_hidden;

static inline void
_preinit(void)
{
	for (const fptr_t *f = __preinit_array_start; f < __preinit_array_end; f++) {
		(*f)();
	}
}

static inline void
_init(void)
{
	for (const fptr_t *f = __init_array_start; f < __init_array_end; f++) {
		(*f)();
	}
}

static void
_fini(void)
{
	for (const fptr_t *f = __fini_array_start; f < __fini_array_end; f++) {
		(*f)();
	}
}
#endif /* HAVE_INITFINI_ARRAY */

#if defined(__minix) && defined(__x86_64__)
/*
 * Static PIE (from NetBSD-current): a program linked with -static -pie has
 * no ld.elf_so to apply its relocations, so it applies its own, before it
 * touches anything that needs them: every pointer in its data is a
 * R_X86_64_RELATIVE relocation against the bias it was loaded at.  The bias
 * is where VFS put the program headers (AT_PHDR) less their link-time
 * address (PT_PHDR).  Nothing to do for a program loaded where it was
 * linked (no PT_DYNAMIC), or for one that ld.elf_so loaded (AT_BASE is
 * ld.elf_so's base then, and ld.elf_so relocated the program).
 *
 * This runs before relocation: it may use only local variables, the stack
 * and position-independent references, and must not call into libc.
 */
#include <sys/exec_elf.h>
#include <minix/com.h>		/* PMEF_AUXVECTORS */

static void relocate_self(struct ps_strings *) __noinline;

static void
relocate_self(struct ps_strings *ps_strings)
{
	/* VFS puts the aux vector right after the environment's NULL. */
	const AuxInfo *aux;
	uintptr_t relocbase = (uintptr_t)~0UL;
	const Elf_Phdr *phdr = NULL, *ph, *phlimit, *dynphdr = NULL;
	Elf_Half phnum = (Elf_Half)~0;
	const Elf_Dyn *dynp;
	const Elf_Rela *rela = NULL, *relalim;
	Elf_Addr relasz = 0;
	Elf_Addr *where;
	int n = 0;

	/* Prevent GOT loads or TBAA-reordered globals in ___start from moving
	 * ahead of self-relocation. */
	__insn_barrier();

	aux = (const AuxInfo *)(ps_strings->ps_envstr +
	    ps_strings->ps_nenvstr + 1);

	/* At most the entries there is room for. */
	for (; n < PMEF_AUXVECTORS && aux->a_type != AT_NULL; ++aux, ++n) {
		switch (aux->a_type) {
		case AT_BASE:
			if (aux->a_v)
				return;
			break;
		case AT_PHDR:
			phdr = (const Elf_Phdr *)aux->a_v;
			break;
		case AT_PHNUM:
			phnum = (Elf_Half)aux->a_v;
			break;
		}
	}
	if (phdr == NULL || phnum == (Elf_Half)~0)
		return;

	for (ph = phdr, phlimit = phdr + phnum; ph < phlimit; ++ph) {
		if (ph->p_type == PT_DYNAMIC)
			dynphdr = ph;
		if (ph->p_type == PT_PHDR)
			relocbase = (uintptr_t)phdr - ph->p_vaddr;
	}
	if (dynphdr == NULL || relocbase == (uintptr_t)~0UL)
		return;

	for (dynp = (const Elf_Dyn *)(relocbase + dynphdr->p_vaddr);
	    dynp->d_tag != DT_NULL; dynp++) {
		switch (dynp->d_tag) {
		case DT_RELA:
			rela = (const Elf_Rela *)(relocbase +
			    dynp->d_un.d_ptr);
			break;
		case DT_RELASZ:
			relasz = dynp->d_un.d_val;
			break;
		case DT_RELAENT:
			if (dynp->d_un.d_val != sizeof(Elf_Rela))
				__builtin_trap();
			break;
		case DT_JMPREL:
		case DT_REL:
			/*
			 * PLT or REL relocations do not belong in an x86-64
			 * static PIE: trap here rather than jumping through an
			 * unrelocated slot later.
			 */
			__builtin_trap();
		}
	}
	if (rela == NULL)
		return;

	relalim = (const Elf_Rela *)((const uint8_t *)rela + relasz);
	for (; rela < relalim; ++rela) {
		where = (Elf_Addr *)(relocbase + rela->r_offset);
		switch (ELF_R_TYPE(rela->r_info)) {
		case R_TYPE(NONE):
			break;
		case R_TYPE(RELATIVE):		/* B + A */
			*where = (Elf_Addr)(relocbase + rela->r_addend);
			break;
		default:
			/*
			 * Anything else needs a symbol: not a static
			 * PIE.  libc is not usable yet, so stop here.
			 */
			__builtin_trap();
		}
	}

	__insn_barrier();
}
#endif /* __minix && __x86_64__ */

void
___start(void (*cleanup)(void),			/* from shared loader */
    const Obj_Entry *obj,			/* from shared loader */
    struct ps_strings *ps_strings)
{

	if (ps_strings == NULL)
		_FATAL("ps_strings missing\n");
#if defined(__minix) && defined(__x86_64__)
	relocate_self(ps_strings);
#endif
	__ps_strings = ps_strings;

	environ = ps_strings->ps_envstr;

	if (ps_strings->ps_argvstr[0] != NULL) {
		char *c;
		__progname = ps_strings->ps_argvstr[0];
		for (c = ps_strings->ps_argvstr[0]; *c; ++c) {
			if (*c == '/')
				__progname = c + 1;
		}
	} else {
		__progname = empty_string;
	}

	/*
	 * Started by ld.elf_so.  A static PIE has a _DYNAMIC too, but no
	 * loader: it gets no Obj_Entry.
	 */
	if (&rtld_DYNAMIC != NULL && (obj != NULL || cleanup != NULL)) {
		if (obj == NULL)
			_FATAL("NULL Obj_Entry pointer in GOT\n");
		if (obj->magic != RTLD_MAGIC)
			_FATAL("Corrupt Obj_Entry pointer in GOT\n");
		if (obj->version != RTLD_VERSION)
			_FATAL("Dynamic linker version mismatch\n");
		atexit(cleanup);
	}

	_libc_init();

#ifdef HAVE_INITFINI_ARRAY
	_preinit();
#endif

#ifdef MCRT0
	atexit(_mcleanup);
	monstartup((u_long)&__eprol, (u_long)&__etext);
#endif

	atexit(_fini);
	_init();

	exit(main(ps_strings->ps_nargvstr, ps_strings->ps_argvstr, environ));
}
