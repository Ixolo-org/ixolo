/*	$NetBSD: tls.c,v 1.8 2014/12/14 23:49:17 chs Exp $	*/

/*-
 * Copyright (c) 2011 The NetBSD Foundation, Inc.
 * All rights reserved.
 *
 * This code is derived from software contributed to The NetBSD Foundation
 * by Joerg Sonnenberger.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE NETBSD FOUNDATION, INC. AND CONTRIBUTORS
 * ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
 * TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE FOUNDATION OR CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

#include <sys/cdefs.h>
__RCSID("$NetBSD: tls.c,v 1.8 2014/12/14 23:49:17 chs Exp $");

#include "namespace.h"

#define	_rtld_tls_allocate	__libc_rtld_tls_allocate
#define	_rtld_tls_free		__libc_rtld_tls_free

#include <sys/tls.h>

#if defined(__HAVE_TLS_VARIANT_I) || defined(__HAVE_TLS_VARIANT_II)

#include <sys/param.h>
#include <sys/mman.h>
#include <link_elf.h>
#include <lwp.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

__dso_hidden void	__libc_static_tls_setup(void);
#ifdef __minix
ssize_t	_sys_write(int, const void *, size_t);
#endif

static const void *tls_initaddr;
static size_t tls_initsize;
static size_t tls_size;
static size_t tls_align = sizeof(void *);
static size_t tls_allocation;
#ifdef __HAVE_TLS_VARIANT_II
static size_t tls_offset;	/* of the initialization image, below the TCB */
#endif
static void *initial_thread_tcb;
static bool is_dynamic;		/* the program has an interpreter */

void * __libc_tls_get_addr(void);

__weak_alias(__tls_get_addr, __libc_tls_get_addr)
#ifdef __i386__
__weak_alias(___tls_get_addr, __libc_tls_get_addr)
#endif

void *
__libc_tls_get_addr(void)
{

	abort();
	/* NOTREACHED */
}

__weak_alias(_rtld_tls_allocate, __libc_rtld_tls_allocate)

struct tls_tcb *
_rtld_tls_allocate(void)
{
	struct tls_tcb *tcb;
	uint8_t *p;
	void *mem;

	if (initial_thread_tcb == NULL) {
#ifdef __HAVE_TLS_VARIANT_II
		/*
		 * For Variant II the static linker gives each variable the
		 * thread-pointer offset (its offset in the PT_TLS segment) -
		 * roundup2(p_memsz, p_align), so that is where the
		 * initialization image starts, below the TCB.  The block is
		 * rounded further up to the pointer size, for the TCB above
		 * it, but the image does not move with it: a 4-byte segment
		 * sits at tcb - 4, not at the start of an 8-byte block.  Both
		 * roundings must use p_align, not merely the pointer size, or
		 * a thread-local needing more alignment (BIND's libisc has a
		 * 16-byte-aligned one) is off by the alignment gap.
		 */
		if (tls_align == 0)
			tls_align = 1;
		tls_offset = roundup2(tls_size, tls_align);
		if (tls_align < sizeof(void *))
			tls_align = sizeof(void *);
		tls_size = roundup2(tls_offset, tls_align);
#endif
		tls_allocation = tls_size + sizeof(*tcb);

		p = mmap(NULL, tls_allocation,
		    PROT_READ | PROT_WRITE, MAP_ANON, -1, 0);
		if (p == MAP_FAILED)
			p = NULL;
		initial_thread_tcb = p;
	} else if (tls_align > sizeof(void *)) {
		if (posix_memalign(&mem, tls_align, tls_allocation) != 0)
			p = NULL;
		else {
			p = mem;
			memset(p, 0, tls_allocation);
		}
	} else {
		p = calloc(1, tls_allocation);
	}
	if (p == NULL) {
		static const char msg[] =  "TLS allocation failed, terminating\n";
#ifdef __minix
		_sys_write(STDERR_FILENO, msg, sizeof(msg) - 1);
#else
		write(STDERR_FILENO, msg, sizeof(msg));
#endif
		_exit(127);
	}
#ifdef __HAVE_TLS_VARIANT_I
	/* LINTED */
	tcb = (struct tls_tcb *)p;
	p += sizeof(struct tls_tcb);
#else
	/* LINTED tls_size is rounded above */
	tcb = (struct tls_tcb *)(p + tls_size);
	tcb->tcb_self = tcb;
	p = (uint8_t *)tcb - tls_offset;
#endif
	if (tls_initsize > 0)
		memcpy(p, tls_initaddr, tls_initsize);

	return tcb;
}

__weak_alias(_rtld_tls_free, __libc_rtld_tls_free)

void
_rtld_tls_free(struct tls_tcb *tcb)
{
	uint8_t *p;

#ifdef __HAVE_TLS_VARIANT_I
	/* LINTED */
	p = (uint8_t *)tcb;
#else
	/* LINTED */
	p = (uint8_t *)tcb - tls_size;
#endif
	if (p == initial_thread_tcb)
		munmap(p, tls_allocation);
	else
		free(p);
}

static int __section(".text.startup")
__libc_static_tls_setup_cb(struct dl_phdr_info *data, size_t len, void *cookie)
{
	const Elf_Phdr *phdr = data->dlpi_phdr;
	const Elf_Phdr *phlimit;

	if (phdr == NULL)
		return 0;
	phlimit = phdr + data->dlpi_phnum;

	for (; phdr < phlimit; ++phdr) {
		if (phdr->p_type == PT_INTERP) {
			is_dynamic = true;
			return -1;
		}
		if (phdr->p_type != PT_TLS)
			continue;
		tls_initaddr = (void *)(phdr->p_vaddr + data->dlpi_addr);
		tls_initsize = phdr->p_filesz;
		tls_size = phdr->p_memsz;
		tls_align = phdr->p_align;
	}
	return 0;
}

void
__libc_static_tls_setup(void)
{
	struct tls_tcb *tcb;

	/*
	 * ld.elf_so sets up TLS for a dynamically linked program.  Tell
	 * one by its interpreter (from NetBSD-current), not by _DYNAMIC:
	 * a static PIE has a _DYNAMIC too.
	 */
	dl_iterate_phdr(__libc_static_tls_setup_cb, NULL);
	if (is_dynamic)
		return;

	tcb = _rtld_tls_allocate();
#ifdef __HAVE___LWP_SETTCB
	__lwp_settcb(tcb);
#else
	_lwp_setprivate(tcb);
#endif
}

#endif /* __HAVE_TLS_VARIANT_I || __HAVE_TLS_VARIANT_II */
