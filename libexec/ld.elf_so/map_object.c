/*	$NetBSD: map_object.c,v 1.53 2014/10/30 07:53:41 martin Exp $	 */

/*
 * Copyright 1996 John D. Polstra.
 * Copyright 1996 Matt Thomas <matt@3am-software.com>
 * Copyright 2002 Charles M. Hannum <root@ihack.net>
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
 *      This product includes software developed by John Polstra.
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
 */

#include <sys/cdefs.h>
#ifndef lint
__RCSID("$NetBSD: map_object.c,v 1.53 2014/10/30 07:53:41 martin Exp $");
#endif /* not lint */

#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/mman.h>

#include "debug.h"
#include "rtld.h"

static int protflags(int);	/* Elf flags -> mmap protection */

#define EA_UNDEF		(~(Elf_Addr)0)

/*
 * Map a shared object into memory.  The argument is a file descriptor,
 * which must be open on the object and positioned at its beginning.
 *
 * The return value is a pointer to a newly-allocated Obj_Entry structure
 * for the shared object.  Returns NULL on failure.
 */
Obj_Entry *
_rtld_map_object(const char *path, int fd, const struct stat *sb)
{
	Obj_Entry	*obj;
	Elf_Ehdr	*ehdr;
	Elf_Phdr	*phdr;
#if defined(__HAVE_TLS_VARIANT_I) || defined(__HAVE_TLS_VARIANT_II)
	Elf_Phdr	*phtls;
#endif
	size_t		 phsize;
	Elf_Phdr	*phlimit;
	Elf_Phdr	 segs[MAX_LOAD_SEGS];	/* copies: the header page goes */
	int		 nsegs;
	Elf_Addr	 relro_vaddr = 0;
	size_t		 relro_memsz = 0;
	caddr_t		 mapbase = MAP_FAILED;
	size_t		 mapsize = 0;
	int		 mapflags;
	Elf_Off		 base_offset;
#ifdef MAP_ALIGNED
	Elf_Addr	 base_alignment;
#endif
	Elf_Addr	 base_vaddr;
	Elf_Addr	 base_vlimit;
	Elf_Addr	 text_vlimit;
	int		 text_flags;
	caddr_t		 base_addr;
	Elf_Off		 seg_offset;
	Elf_Addr	 seg_vaddr;
	Elf_Addr	 seg_vfile;
	Elf_Addr	 seg_vlimit;
	Elf_Addr	 prev_vlimit;
	int		 seg_flags;
	caddr_t		 seg_addr;
#if defined(__HAVE_TLS_VARIANT_I) || defined(__HAVE_TLS_VARIANT_II)
	Elf_Addr	 tls_vaddr = 0; /* Noise GCC */
#endif
	Elf_Addr	 phdr_vaddr;
	size_t		 phdr_memsz;
	int i;
#ifdef RTLD_LOADER
	Elf_Addr	 clear_vaddr;
	size_t		 nclear;
#endif

	if (sb != NULL && sb->st_size < (off_t)sizeof (Elf_Ehdr)) {
		_rtld_error("%s: not ELF file (too short)", path);
		return NULL;
	}

	obj = _rtld_obj_new();
	obj->path = xstrdup(path);
	obj->pathlen = strlen(path);
	if (sb != NULL) {
		obj->dev = sb->st_dev;
		obj->ino = sb->st_ino;
	}

	ehdr = mmap(NULL, _rtld_pagesz, PROT_READ, MAP_FILE | MAP_SHARED, fd,
	    (off_t)0);
	obj->ehdr = ehdr;
	if (ehdr == MAP_FAILED) {
		_rtld_error("%s: read error: %s", path, xstrerror(errno));
		goto bad;
	}
	/* Make sure the file is valid */
	if (memcmp(ELFMAG, ehdr->e_ident, SELFMAG) != 0) {
		_rtld_error("%s: not ELF file (magic number bad)", path);
		goto bad;
	}
	if (ehdr->e_ident[EI_CLASS] != ELFCLASS) {
		_rtld_error("%s: invalid ELF class %x; expected %x", path,
		    ehdr->e_ident[EI_CLASS], ELFCLASS);
		goto bad;
	}
	/* Elf_e_ident includes class */
	if (ehdr->e_ident[EI_VERSION] != EV_CURRENT ||
	    ehdr->e_version != EV_CURRENT ||
	    ehdr->e_ident[EI_DATA] != ELFDEFNNAME(MACHDEP_ENDIANNESS)) {
		_rtld_error("%s: unsupported file version", path);
		goto bad;
	}
	if (ehdr->e_type != ET_EXEC && ehdr->e_type != ET_DYN) {
		_rtld_error("%s: unsupported file type", path);
		goto bad;
	}
	switch (ehdr->e_machine) {
		ELFDEFNNAME(MACHDEP_ID_CASES)
	default:
		_rtld_error("%s: unsupported machine", path);
		goto bad;
	}

	/*
         * We rely on the program header being in the first page.  This is
         * not strictly required by the ABI specification, but it seems to
         * always true in practice.  And, it simplifies things considerably.
         */
	assert(ehdr->e_phentsize == sizeof(Elf_Phdr));
	assert(ehdr->e_phoff + ehdr->e_phnum * sizeof(Elf_Phdr) <=
	    _rtld_pagesz);

	/*
         * Scan the program header entries, and save key information.
         *
         * The load segments come in ascending address order, as the ELF
         * specification has it: two (text, data) from a classic link, up to
         * four (read-only, text, RELRO data, data) from lld's default one.
         */
	phdr = (Elf_Phdr *) ((caddr_t)ehdr + ehdr->e_phoff);
#if defined(__HAVE_TLS_VARIANT_I) || defined(__HAVE_TLS_VARIANT_II)
	phtls = NULL;
#endif
	phsize = ehdr->e_phnum * sizeof(phdr[0]);
	obj->phdr = NULL;
	phdr_vaddr = EA_UNDEF;
	phdr_memsz = 0;
	phlimit = phdr + ehdr->e_phnum;
	nsegs = 0;
	while (phdr < phlimit) {
		switch (phdr->p_type) {
		case PT_INTERP:
			obj->interp = (void *)(uintptr_t)phdr->p_vaddr;
 			dbg(("%s: PT_INTERP %p", obj->path, obj->interp));
			break;

		case PT_LOAD:
			if (nsegs < MAX_LOAD_SEGS)
				segs[nsegs] = *phdr;
			++nsegs;

			dbg(("%s: %s %p phsize %" PRImemsz, obj->path, "PT_LOAD",
			    (void *)(uintptr_t)phdr->p_vaddr, phdr->p_memsz));
			break;

		case PT_PHDR:
			phdr_vaddr = phdr->p_vaddr;
			phdr_memsz = phdr->p_memsz;
			dbg(("%s: %s %p phsize %" PRImemsz, obj->path, "PT_PHDR",
			    (void *)(uintptr_t)phdr->p_vaddr, phdr->p_memsz));
			break;

		case PT_DYNAMIC:
			obj->dynamic = (void *)(uintptr_t)phdr->p_vaddr;
			dbg(("%s: %s %p phsize %" PRImemsz, obj->path, "PT_DYNAMIC",
			    (void *)(uintptr_t)phdr->p_vaddr, phdr->p_memsz));
			break;

#if defined(__HAVE_TLS_VARIANT_I) || defined(__HAVE_TLS_VARIANT_II)
		case PT_TLS:
			phtls = phdr;
			dbg(("%s: %s %p phsize %" PRImemsz, obj->path, "PT_TLS",
			    (void *)(uintptr_t)phdr->p_vaddr, phdr->p_memsz));
			break;
#endif
#ifdef __ARM_EABI__
		case PT_ARM_EXIDX:
			obj->exidx_start = (void *)(uintptr_t)phdr->p_vaddr;
			obj->exidx_sz = phdr->p_memsz;
			break;
#endif
		case PT_GNU_RELRO:
			relro_vaddr = phdr->p_vaddr;
			relro_memsz = phdr->p_memsz;
			break;
		}

		++phdr;
	}
	phdr = (Elf_Phdr *) ((caddr_t)ehdr + ehdr->e_phoff);
	obj->entry = (void *)(uintptr_t)ehdr->e_entry;
	if (!obj->dynamic) {
		_rtld_error("%s: not dynamically linked", path);
		goto bad;
	}
	if (nsegs < 1 || nsegs > MAX_LOAD_SEGS) {
		_rtld_error("%s: wrong number of segments (%d, 1 to %d)", path,
		    nsegs, MAX_LOAD_SEGS);
		goto bad;
	}
	/*
	 * Sane segments, each in pages of its own, above the one before:
	 * nothing below may then map or protect outside the reservation.
	 */
	for (i = 0; i < nsegs; i++) {
		if (segs[i].p_filesz > segs[i].p_memsz) {
			_rtld_error("%s: segment %d filesz > memsz", path, i);
			goto bad;
		}
		if (segs[i].p_vaddr > ~(Elf_Addr)0 - segs[i].p_memsz ||
		    segs[i].p_vaddr + segs[i].p_memsz >
		    ~(Elf_Addr)0 - (_rtld_pagesz - 1)) {
			_rtld_error("%s: segment %d address overflow", path,
			    i);
			goto bad;
		}
		if (segs[i].p_filesz != 0 &&
		    (segs[i].p_vaddr & (_rtld_pagesz - 1)) !=
		    (segs[i].p_offset & (_rtld_pagesz - 1))) {
			_rtld_error("%s: segment %d offset and address not "
			    "congruent", path, i);
			goto bad;
		}
		if (i > 0 && round_down(segs[i].p_vaddr) <
		    round_up(segs[i - 1].p_vaddr + segs[i - 1].p_memsz)) {
			_rtld_error("%s: overlapping or unordered segments",
			    path);
			goto bad;
		}
	}

	/*
	 * Map the entire address space of the object as a file
	 * region to stake out our contiguous region and establish a
	 * base for relocation.  We use a file mapping so that
	 * the kernel will give us whatever alignment is appropriate
	 * for the platform we're running on.
	 *
	 * We map it using the first segment's protection, map each
	 * further segment into the right place, then map an anon
	 * segment for each one's bss and make the gaps left by padding
	 * to alignment inaccessible.
	 *
	 * "Text" (textsize, for text relocations) is the read-only
	 * segments up to the first writable one.
	 */

#ifdef MAP_ALIGNED
	base_alignment = segs[0].p_align;
#endif
	base_offset = round_down(segs[0].p_offset);
	base_vaddr = round_down(segs[0].p_vaddr);
	base_vlimit = round_up(segs[nsegs - 1].p_vaddr +
	    segs[nsegs - 1].p_memsz);
	text_vlimit = round_up(segs[0].p_vaddr + segs[0].p_memsz);
	for (i = 1; i < nsegs && !(segs[i].p_flags & PF_W); i++)
		text_vlimit = round_up(segs[i].p_vaddr + segs[i].p_memsz);
	text_flags = protflags(segs[0].p_flags);

	obj->textsize = text_vlimit - base_vaddr;
	obj->vaddrbase = base_vaddr;
	obj->isdynamic = ehdr->e_type == ET_DYN;

#if defined(__HAVE_TLS_VARIANT_I) || defined(__HAVE_TLS_VARIANT_II)
	if (phtls != NULL) {
		++_rtld_tls_dtv_generation;
		obj->tlsindex = ++_rtld_tls_max_index;
		obj->tlssize = phtls->p_memsz;
		obj->tlsalign = phtls->p_align;
		obj->tlsinitsize = phtls->p_filesz;
		tls_vaddr = phtls->p_vaddr;
	}
#endif

	obj->phdr_loaded = false;
	for (i = 0; i < nsegs; i++) {
		if (phdr_vaddr != EA_UNDEF &&
		    segs[i].p_vaddr <= phdr_vaddr &&
		    segs[i].p_memsz >= phdr_memsz) {
			obj->phdr_loaded = true;
			break;
		}
		if (segs[i].p_offset <= ehdr->e_phoff &&
		    segs[i].p_memsz >= phsize) {
			phdr_vaddr = segs[i].p_vaddr + ehdr->e_phoff;
			phdr_memsz = phsize;
			obj->phdr_loaded = true;
			break;
		}
	}
	if (obj->phdr_loaded) {
		obj->phdr = (void *)(uintptr_t)phdr_vaddr;
		obj->phsize = phdr_memsz;
	} else {
		Elf_Phdr *buf;
		buf = xmalloc(phsize);
		if (buf == NULL) {
			_rtld_error("%s: cannot allocate program header", path);
			goto bad;
		}
		memcpy(buf, phdr, phsize);
		obj->phdr = buf;
		obj->phsize = phsize;
	}
	dbg(("%s: phdr %p phsize %zu (%s)", obj->path, obj->phdr, obj->phsize,
	     obj->phdr_loaded ? "loaded" : "allocated"));

	/* Unmap header if it overlaps the first load section. */
	if (base_offset < _rtld_pagesz) {
		munmap(ehdr, _rtld_pagesz);
		obj->ehdr = MAP_FAILED;
	}

	/*
	 * Calculate log2 of the base section alignment.
	 */
	mapflags = 0;
#ifdef MAP_ALIGNED
	if (base_alignment > _rtld_pagesz) {
		unsigned int log2 = 0;
		for (; base_alignment > 1; base_alignment >>= 1)
			log2++;
		mapflags = MAP_ALIGNED(log2);
	}
#endif

#ifdef RTLD_LOADER
	base_addr = obj->isdynamic ? NULL : (caddr_t)base_vaddr;
#else
	base_addr = NULL;
#endif
	mapsize = base_vlimit - base_vaddr;
	mapbase = mmap(base_addr, mapsize, text_flags,
	    mapflags | MAP_FILE | MAP_PRIVATE, fd, base_offset);
	if (mapbase == MAP_FAILED) {
		_rtld_error("mmap of entire address space failed: %s",
		    xstrerror(errno));
		goto bad;
	}

	/*
	 * Each segment: its file part where it belongs (the first one is
	 * there already), its last partial page past the file part
	 * cleared, and anonymous memory for the rest of its bss.  The
	 * gaps between segments are made inaccessible.
	 */
	prev_vlimit = round_up(segs[0].p_vaddr + segs[0].p_memsz);
	for (i = 0; i < nsegs; i++) {
		seg_offset = round_down(segs[i].p_offset);
		seg_vaddr = round_down(segs[i].p_vaddr);
		/* All bss (no file part): no page of the file either. */
		seg_vfile = segs[i].p_filesz != 0 ?
		    round_up(segs[i].p_vaddr + segs[i].p_filesz) : seg_vaddr;
		seg_vlimit = round_up(segs[i].p_vaddr + segs[i].p_memsz);
		seg_flags = protflags(segs[i].p_flags);
		seg_addr = mapbase + (seg_vaddr - base_vaddr);

		if (i > 0) {
			if (seg_vaddr > prev_vlimit &&
			    mprotect(mapbase + (prev_vlimit - base_vaddr),
			    seg_vaddr - prev_vlimit, PROT_NONE) == -1) {
				_rtld_error("mprotect of segment gap failed: "
				    "%s", xstrerror(errno));
				goto bad;
			}
			/* MINIX's mmap is strict and refuses 0-bytes
			 * mappings. */
			if (seg_vfile > seg_vaddr &&
			    mmap(seg_addr, seg_vfile - seg_vaddr, seg_flags,
			    MAP_FILE | MAP_PRIVATE | MAP_FIXED, fd,
			    seg_offset) == MAP_FAILED) {
				_rtld_error("mmap of segment %d failed: %s", i,
				    xstrerror(errno));
				goto bad;
			}
		}

#ifdef RTLD_LOADER
		/* Clear any BSS in the last page of the file part. */
		clear_vaddr = segs[i].p_vaddr + segs[i].p_filesz;
		if (segs[i].p_filesz != 0 &&
		    segs[i].p_memsz > segs[i].p_filesz &&
		    (nclear = seg_vfile - clear_vaddr) > 0) {
			if (!(seg_flags & PROT_WRITE)) {
				_rtld_error("%s: bss in a read-only segment",
				    path);
				goto bad;
			}
			memset(mapbase + (clear_vaddr - base_vaddr), 0,
			    nclear);
		}
#endif

		/* The non-file portion of its BSS. */
		if (seg_vlimit > seg_vfile &&
		    mmap(mapbase + (seg_vfile - base_vaddr),
		    seg_vlimit - seg_vfile, seg_flags,
		    MAP_ANON | MAP_PRIVATE | MAP_FIXED, -1, 0) == MAP_FAILED) {
			_rtld_error("mmap of bss failed: %s",
			    xstrerror(errno));
			goto bad;
		}
		prev_vlimit = seg_vlimit;
	}

	obj->mapbase = mapbase;
	obj->mapsize = mapsize;
	obj->relocbase = mapbase - base_vaddr;

#if defined(__HAVE_TLS_VARIANT_I) || defined(__HAVE_TLS_VARIANT_II)
	if (phtls != NULL)
		obj->tlsinit = obj->relocbase + tls_vaddr;
#endif

	/*
	 * Read-only once relocated (_rtld_relro()): whole pages only, as
	 * linkers align its end to a page so the data after it is not.
	 * Only inside one non-executable segment: never protect anything
	 * of another object, a gap or text.
	 */
	if (relro_memsz != 0 && relro_vaddr <= ~(Elf_Addr)0 - relro_memsz &&
	    round_down(relro_vaddr + relro_memsz) > round_down(relro_vaddr)) {
		Elf_Addr relro_start = round_down(relro_vaddr);
		Elf_Addr relro_end = round_down(relro_vaddr + relro_memsz);

		for (i = 0; i < nsegs; i++) {
			if (relro_start >= round_down(segs[i].p_vaddr) &&
			    relro_end <= round_up(segs[i].p_vaddr +
			    segs[i].p_memsz) && !(segs[i].p_flags & PF_X)) {
				obj->relro_page = obj->relocbase + relro_start;
				obj->relro_size = relro_end - relro_start;
				break;
			}
		}
		if (obj->relro_size == 0)
			dbg(("%s: PT_GNU_RELRO outside a data segment, "
			    "ignored", obj->path));
	}

	if (obj->dynamic)
		obj->dynamic = (void *)(obj->relocbase + (Elf_Addr)(uintptr_t)obj->dynamic);
	if (obj->entry)
		obj->entry = (void *)(obj->relocbase + (Elf_Addr)(uintptr_t)obj->entry);
	if (obj->interp)
		obj->interp = (void *)(obj->relocbase + (Elf_Addr)(uintptr_t)obj->interp);
	if (obj->phdr_loaded)
		obj->phdr =  (void *)(obj->relocbase + (Elf_Addr)(uintptr_t)obj->phdr);
#ifdef __ARM_EABI__
	if (obj->exidx_start)
		obj->exidx_start = (void *)(obj->relocbase + (Elf_Addr)(uintptr_t)obj->exidx_start);
#endif

	return obj;

bad:
	if (obj->ehdr != MAP_FAILED)
		munmap(obj->ehdr, _rtld_pagesz);
	if (mapbase != MAP_FAILED)
		munmap(mapbase, mapsize);
	_rtld_obj_free(obj);
	return NULL;
}

void
_rtld_obj_free(Obj_Entry *obj)
{
	Objlist_Entry *elm;
	Name_Entry *entry;

#if defined(__HAVE_TLS_VARIANT_I) || defined(__HAVE_TLS_VARIANT_II)
	if (obj->tls_done)
		_rtld_tls_offset_free(obj);
#endif
	xfree(obj->path);
	while (obj->needed != NULL) {
		Needed_Entry *needed = obj->needed;
		obj->needed = needed->next;
		xfree(needed);
	}
	while ((entry = SIMPLEQ_FIRST(&obj->names)) != NULL) {
		SIMPLEQ_REMOVE_HEAD(&obj->names, link);
		xfree(entry);
	}
	while ((elm = SIMPLEQ_FIRST(&obj->dldags)) != NULL) {
		SIMPLEQ_REMOVE_HEAD(&obj->dldags, link);
		xfree(elm);
	}
	while ((elm = SIMPLEQ_FIRST(&obj->dagmembers)) != NULL) {
		SIMPLEQ_REMOVE_HEAD(&obj->dagmembers, link);
		xfree(elm);
	}
	if (!obj->phdr_loaded)
		xfree((void *)(uintptr_t)obj->phdr);
#ifdef COMBRELOC
	_rtld_combreloc_reset(obj);
#endif
	xfree(obj);
}

Obj_Entry *
_rtld_obj_new(void)
{
	Obj_Entry *obj;

	obj = CNEW(Obj_Entry);
	SIMPLEQ_INIT(&obj->names);
	SIMPLEQ_INIT(&obj->dldags);
	SIMPLEQ_INIT(&obj->dagmembers);
	return obj;
}

/*
 * Given a set of ELF protection flags, return the corresponding protection
 * flags for MMAP.
 */
static int
protflags(int elfflags)
{
	int prot = 0;

	if (elfflags & PF_R)
		prot |= PROT_READ;
#ifdef RTLD_LOADER
	if (elfflags & PF_W)
		prot |= PROT_WRITE;
#endif
	if (elfflags & PF_X)
		prot |= PROT_EXEC;
	return prot;
}
