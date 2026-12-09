#define _SYSTEM 1

#include <minix/type.h>
#include <minix/const.h>
#include <minix/com.h>
#include <minix/syslib.h>
#include <sys/param.h>
#include <sys/mman.h>
#include <assert.h>
#include <unistd.h>
#include <errno.h>
#include <libexec.h>
#include <string.h>
#include <machine/elf.h>
#include <machine/vmparam.h>
#include <machine/memory.h>
#include <minix/syslib.h>

/* For verbose logging */
#define ELF_DEBUG 0

/* Support only 32-bit ELF objects */
#define __ELF_WORD_SIZE 32

static int check_header(Elf_Ehdr *hdr);

static int elf_sane(Elf_Ehdr *hdr, size_t hdr_len)
{
  if (check_header(hdr) != OK) {
     return 0;
  }

  if((hdr->e_type != ET_EXEC) && (hdr->e_type != ET_DYN)) {
     return 0;
  }

  /*
   * The whole program-header table must lie within the part of the
   * executable that the caller has already read into the header buffer,
   * so that the phdr[] accesses below stay in bounds.  This used to be an
   * artificial 512-byte (one sector) cap, which rejected any binary with
   * more than 8 program headers (64-byte Ehdr + 9 * 56-byte Phdr = 568 >
   * 512) -- e.g. clang and the other LLVM tools, which carry a PT_TLS in
   * addition to the usual segments.  Both callers (VFS and RS) read the
   * full header (up to 10 pages / the entire image) into the buffer, so
   * validate against the real hdr_len instead.
   */
  if ((size_t)hdr->e_phoff > hdr_len ||
      (size_t)hdr->e_phoff +
        (size_t)hdr->e_phentsize * (size_t)hdr->e_phnum > hdr_len) {
#if ELF_DEBUG
	printf("libexec: peculiar phoff\n");
#endif
     return 0;
  }

  return 1;
}

static int elf_ph_sane(Elf_Phdr *phdr)
{
  if (rounddown((uintptr_t)phdr, sizeof(Elf_Addr)) != (uintptr_t)phdr) {
     return 0;
  }
  return 1;
}

static int elf_unpack(char *exec_hdr,
	size_t hdr_len, Elf_Ehdr **hdr, Elf_Phdr **phdr)
{
  if(hdr_len < sizeof(Elf_Ehdr))
	return ENOEXEC;

  *hdr = (Elf_Ehdr *) exec_hdr;
  if(!elf_sane(*hdr, hdr_len)) {
  	return ENOEXEC;
  }
  /* The program header table must lie within the header we were given:
   * every caller walks all e_phnum entries.
   */
  if((*hdr)->e_phoff > hdr_len ||
     (*hdr)->e_phnum > (hdr_len - (*hdr)->e_phoff) / sizeof(Elf_Phdr))
	return ENOEXEC;
  *phdr = (Elf_Phdr *)(exec_hdr + (*hdr)->e_phoff);
  if(!elf_ph_sane(*phdr)) {
  	return ENOEXEC;
  }
  return OK;
}

/* Is the entry point inside a loadable segment?  The kernel returns to it,
 * so an executable must not name an address it does not map (on x86-64 a
 * non-canonical one would fault in kernel mode).
 */
static int elf_entry_sane(const Elf_Ehdr *hdr, const Elf_Phdr *phdr)
{
  int i;

  for (i = 0; i < hdr->e_phnum; i++) {
	if (phdr[i].p_type != PT_LOAD)
		continue;
	if (hdr->e_entry >= phdr[i].p_vaddr &&
	    hdr->e_entry - phdr[i].p_vaddr < phdr[i].p_memsz)
		return 1;
  }
  return 0;
}

#define IS_ELF(ehdr)	((ehdr).e_ident[EI_MAG0] == ELFMAG0 && \
			 (ehdr).e_ident[EI_MAG1] == ELFMAG1 && \
			 (ehdr).e_ident[EI_MAG2] == ELFMAG2 && \
			 (ehdr).e_ident[EI_MAG3] == ELFMAG3)

static int check_header(Elf_Ehdr *hdr)
{
  if (!IS_ELF(*hdr) ||
      hdr->e_ident[EI_DATA] != ELF_TARG_DATA ||
      hdr->e_ident[EI_VERSION] != EV_CURRENT ||
      hdr->e_phentsize != sizeof(Elf_Phdr) ||
      hdr->e_version != ELF_TARG_VER)
      return ENOEXEC;

  return OK;
}

/* Return >0 if there is an ELF interpreter (i.e. it is a dynamically linked
 * executable) and we could extract it successfully.
 * Return 0 if there isn't one.
 * Return <0 on error.
 */
int elf_has_interpreter(char *exec_hdr,		/* executable header */
		size_t hdr_len, char *interp, size_t maxsz)
{
  Elf_Ehdr *hdr = NULL;
  Elf_Phdr *phdr = NULL;
  int e, i;

  if((e=elf_unpack(exec_hdr, hdr_len, &hdr, &phdr)) != OK) return 0;

  for (i = 0; i < hdr->e_phnum; i++) {
      switch (phdr[i].p_type) {
      case PT_INTERP:
      	  if(!interp) return 1;
      	  if(phdr[i].p_filesz >= maxsz)
	  	return -1;
	  if(phdr[i].p_offset + phdr[i].p_filesz >= hdr_len)
	  	return -1;
	  memcpy(interp, exec_hdr + phdr[i].p_offset, phdr[i].p_filesz);
	  interp[phdr[i].p_filesz] = '\0';
	  return 1;
      default:
	  continue;
      }
  }
  return 0;
}

/* Cap static PIE segment alignment so ASLR rounding cannot collapse
 * load_offset down onto page 0 or erase the random window. */
#define MAX_PIE_ALIGN	(2UL * 1024 * 1024)

#ifdef __x86_64__
/* Cap the extent of a static PIE, from its aligned lowest address to the
 * end of its highest segment.  VFS puts it in [4 GB, 4 GB + 1 TB); with at
 * most 1 TB more it stays well below the mmap() area of the high layout
 * (the upper half of the address space under the stack). */
#define MAX_PIE_SPAN	((vir_bytes) 1 << 40)

/* Kernel mappings and page-directory windows occupy [896 MB, 1 GB)
 * (VM_HOLE_START..VM_HOLE_END in servers/vm/vm.h); VM refuses MAP_FIXED
 * there after clearproc, so reject it upfront with ENOEXEC. */
#define EXEC_X86_64_HOLE_START	((vir_bytes) 0x38000000UL)
#define EXEC_X86_64_HOLE_END	((vir_bytes) 0x40000000UL)
#endif

static int elf_range_in_load(const Elf_Ehdr *hdr, const Elf_Phdr *phdr,
	vir_bytes vaddr, vir_bytes len)
{
  int i;

  if (len == 0 || vaddr > ~(vir_bytes)0 - len)
	return 0;
  for (i = 0; i < hdr->e_phnum; i++) {
	if (phdr[i].p_type != PT_LOAD)
		continue;
	if (vaddr >= (vir_bytes)phdr[i].p_vaddr &&
	    vaddr - (vir_bytes)phdr[i].p_vaddr <= (vir_bytes)phdr[i].p_filesz &&
	    len <= (vir_bytes)phdr[i].p_filesz -
	    (vaddr - (vir_bytes)phdr[i].p_vaddr))
		return 1;
  }
  return 0;
}

/* Is this a position-independent executable without an interpreter (a
 * static PIE), which may be loaded at any suitably aligned base?  If so,
 * return 1, store in 'alignp' the largest alignment its loadable segments
 * ask for (at least a page), and store in 'basep' its aligned lowest link
 * address.  Return 0 for any other executable, or ENOEXEC (< 0) if the
 * interpreterless ET_DYN image is malformed.
 * A PIE with an interpreter is ld.elf_so's to place.
 */
int elf_is_static_pie(char *exec_hdr, size_t hdr_len, vir_bytes *alignp,
	vir_bytes *basep)
{
  Elf_Ehdr *hdr = NULL;
  Elf_Phdr *phdr = NULL;
  vir_bytes align = PAGE_SIZE;
  vir_bytes min_vaddr = ~(vir_bytes)0, max_end = 0;
  int i, has_load = 0, has_phdr = 0, has_dyn = 0;

  if (elf_unpack(exec_hdr, hdr_len, &hdr, &phdr) != OK)
	return 0;
  if (hdr->e_type != ET_DYN)
	return 0;

  /* Check PT_INTERP before validating PT_LOAD so a dynamically linked PIE
   * always returns 0 regardless of program-header order. */
  for (i = 0; i < hdr->e_phnum; i++) {
	if (phdr[i].p_type == PT_INTERP)
		return 0;
  }

  for (i = 0; i < hdr->e_phnum; i++) {
	if (phdr[i].p_type == PT_PHDR) {
		size_t phsz = (size_t)hdr->e_phnum * sizeof(Elf_Phdr);

		if (phdr[i].p_filesz < phsz ||
		    !elf_range_in_load(hdr, phdr, (vir_bytes)phdr[i].p_vaddr,
		    phsz))
			return ENOEXEC;
		has_phdr = 1;
	}
	if (phdr[i].p_type == PT_DYNAMIC) {
		if (phdr[i].p_filesz < sizeof(Elf_Dyn) ||
		    !elf_range_in_load(hdr, phdr, (vir_bytes)phdr[i].p_vaddr,
		    (vir_bytes)phdr[i].p_filesz))
			return ENOEXEC;
		has_dyn = 1;
	}
	if (phdr[i].p_type != PT_LOAD)
		continue;
	/* p_align is 0 or 1 (none), or a power of two up to MAX_PIE_ALIGN. */
	if ((phdr[i].p_align > 1 &&
	    (phdr[i].p_align & (phdr[i].p_align - 1)) != 0) ||
	    phdr[i].p_align > MAX_PIE_ALIGN)
		return ENOEXEC;
	if (phdr[i].p_align > align)
		align = phdr[i].p_align;
	if (phdr[i].p_filesz > phdr[i].p_memsz)
		return ENOEXEC;
	if (phdr[i].p_memsz == 0)
		continue;
	if ((vir_bytes)phdr[i].p_vaddr > ~(vir_bytes)0 - (vir_bytes)phdr[i].p_memsz)
		return ENOEXEC;
	if (!has_load || (vir_bytes)phdr[i].p_vaddr < min_vaddr)
		min_vaddr = (vir_bytes)phdr[i].p_vaddr;
	if ((vir_bytes)phdr[i].p_vaddr + (vir_bytes)phdr[i].p_memsz > max_end)
		max_end = (vir_bytes)phdr[i].p_vaddr +
		    (vir_bytes)phdr[i].p_memsz;
	has_load = 1;
  }

  if (!has_load || (has_dyn && !has_phdr))
	return ENOEXEC;
#ifdef __x86_64__
  if (max_end - (min_vaddr & ~(align - 1)) > MAX_PIE_SPAN)
	return ENOEXEC;
#endif

  *alignp = align;
  *basep = min_vaddr & ~(align - 1);
  return 1;
}

int libexec_load_elf(struct exec_info *execi)
{
	Elf_Ehdr *hdr = NULL;
	Elf_Phdr *phdr = NULL;
	int e, i = 0;
	int first = 1;
	vir_bytes startv = 0, stacklow;
	vir_bytes saved_entry;

	assert(execi != NULL);
	assert(execi->hdr != NULL);

	if((e=elf_unpack(execi->hdr, execi->hdr_len, &hdr, &phdr)) != OK) {
		return e;
	 }

	/* Before anything of the old image is torn down. */
	if (!elf_entry_sane(hdr, phdr))
		return ENOEXEC;

	/* Save the entry point now, before any pg_map calls that may replace
	 * the identity mapping covering hdr's physical address, making hdr
	 * unreadable after TLB flush. */
	saved_entry = hdr->e_entry;

	/* this function can load the dynamic linker, but that
	 * shouldn't require an interpreter itself.
	 */
	i = elf_has_interpreter(execi->hdr, execi->hdr_len, NULL, 0);
	if(i > 0) {
	      return ENOEXEC;
	}

	execi->stack_size = roundup(execi->stack_size, PAGE_SIZE);
	execi->stack_high = rounddown(execi->stack_high, PAGE_SIZE);
	stacklow = execi->stack_high - execi->stack_size;

	assert(execi->copymem);
	assert(execi->clearmem);
	assert(execi->allocmem_prealloc_cleared);
	assert(execi->allocmem_prealloc_junk);
	assert(execi->allocmem_ondemand);

	for (i = 0; i < hdr->e_phnum; i++) {
		Elf_Phdr *ph = &phdr[i];
		vir_bytes start, end;
		/* sanity check binary before wiping out the target process */
		if (execi->filesize < 0 ||
		    ph->p_offset > (uint64_t)execi->filesize ||
		    ph->p_filesz > (uint64_t)execi->filesize - ph->p_offset) {
			return ENOEXEC;
		}
		if (ph->p_type != PT_LOAD)
			continue;
		if (ph->p_filesz > ph->p_memsz)
			return ENOEXEC;
		if (ph->p_memsz == 0)
			continue;
		/* Every segment, where it will be loaded, must end below the
		 * stack (and stay out of the x86-64 kernel hole): otherwise
		 * the loader fails below, after the old image is gone, and the
		 * process dies instead of getting ENOEXEC. */
		start = (vir_bytes)ph->p_vaddr + execi->load_offset;
		end = start + (vir_bytes)ph->p_memsz;
		if (end < start || end > stacklow)
			return ENOEXEC;
#ifdef __x86_64__
		if (rounddown(start, PAGE_SIZE) < EXEC_X86_64_HOLE_END &&
		    end > EXEC_X86_64_HOLE_START)
			return ENOEXEC;
#endif
	}

	if(execi->clearproc) execi->clearproc(execi);

	for (i = 0; i < hdr->e_phnum; i++) {
		vir_bytes seg_membytes, page_offset, p_vaddr, vaddr;
		vir_bytes chunk, vfileend, vmemend;
		off_t foffset, fbytes;
		Elf_Phdr *ph = &phdr[i];
		int try_mmap = 1;
		u16_t clearend = 0;
		int pagechunk;
		int mmap_prot = PROT_READ;

#if ELF_DEBUG
			printf("libexec: -------------------\n");
			printf("libexec: phdr %x (%d)\n", (uint32_t)ph, i);
#endif
		if(!(ph->p_flags & PF_R)) {
			printf("libexec: warning: unreadable segment\n");
		}

		if(ph->p_flags & PF_X)
			mmap_prot |= PROT_EXEC;
		if(ph->p_flags & PF_W) {
			mmap_prot |= PROT_WRITE;
#if ELF_DEBUG
			printf("libexec: adding PROT_WRITE\n");
#endif
		} else {
#if ELF_DEBUG
			printf("libexec: not adding PROT_WRITE\n");
#endif
		}

		if (ph->p_type != PT_LOAD || ph->p_memsz == 0) continue;

		if((ph->p_vaddr % PAGE_SIZE) != (ph->p_offset % PAGE_SIZE)) {
			printf("libexec: unaligned ELF program?\n");
			try_mmap = 0;
		}

		if(!execi->memmap) {
			try_mmap = 0;
		}

		foffset = ph->p_offset;
		fbytes = ph->p_filesz;
		vaddr = p_vaddr = ph->p_vaddr + execi->load_offset;
		seg_membytes = ph->p_memsz;

		page_offset = vaddr % PAGE_SIZE;
		vaddr -= page_offset;
		foffset -= page_offset;
		seg_membytes += page_offset;
		fbytes += page_offset;
		vfileend  = p_vaddr + ph->p_filesz;

		/* if there's usable memory after the file end, we have
		 * to tell VM to clear the memory part of the page when it's
		 * mapped in
		 */
		if((pagechunk = (vfileend % PAGE_SIZE))
			&& ph->p_filesz < ph->p_memsz) {
			clearend = PAGE_SIZE - pagechunk;
		}

		seg_membytes = roundup(seg_membytes, PAGE_SIZE);
		fbytes = roundup(fbytes, PAGE_SIZE);

		if(first || startv > vaddr) startv = vaddr;
		first = 0;

		if ((ph->p_flags & PF_X) != 0 && execi->text_size < seg_membytes)
			execi->text_size = seg_membytes;
		else
			execi->data_size = seg_membytes;

		if(try_mmap && execi->memmap(execi, vaddr, fbytes, foffset, clearend, mmap_prot) == OK) {
#if ELF_DEBUG
			printf("libexec: mmap 0x%lx-0x%lx done, clearend 0x%x\n",
				vaddr, vaddr+fbytes, clearend);
#endif

			if(seg_membytes > (vir_bytes)fbytes) {
				size_t rem_mem = seg_membytes - (vir_bytes)fbytes;
				vir_bytes remstart = vaddr + (vir_bytes)fbytes;
				if(execi->allocmem_ondemand(execi,
					remstart, rem_mem, mmap_prot) != OK) {
					printf("libexec: mmap extra mem failed\n");
					if(execi->clearproc) execi->clearproc(execi);
					return ENOMEM;
				}
				/* Demand-zero memory comes writable: a
				 * segment that is not PF_W gets its
				 * protection on its tail too. */
				if(!(mmap_prot & PROT_WRITE) &&
				    execi->protectmem &&
				    execi->protectmem(execi, remstart,
				    rem_mem, mmap_prot) != OK) {
					if(execi->clearproc) execi->clearproc(execi);
					return ENOMEM;
				}
#if ELF_DEBUG
				else printf("libexec: allocated 0x%lx-0x%lx\n",

					remstart, remstart+rem_mem);
#endif
			}
		} else {
			/* make us some memory */
			if(execi->allocmem_prealloc_junk(execi, vaddr,
			    seg_membytes, mmap_prot) != OK) {
				if(execi->clearproc) execi->clearproc(execi);
				return ENOMEM;
			}

#if ELF_DEBUG
			printf("libexec: mmapped 0x%lx-0x%lx\n", vaddr, vaddr+seg_membytes);
#endif

			/* Copy executable section into it */
			if(execi->copymem(execi, ph->p_offset, p_vaddr, ph->p_filesz) != OK) {
				if(execi->clearproc) execi->clearproc(execi);
				return ENOMEM;
			}

#if ELF_DEBUG
			printf("libexec: copied 0x%lx-0x%lx\n", p_vaddr, p_vaddr+ph->p_filesz);
#endif

			/* Clear remaining bits */
			vmemend = vaddr + seg_membytes;
			if((chunk = p_vaddr - vaddr) > 0) {
#if ELF_DEBUG
				printf("libexec: start clearing 0x%lx-0x%lx\n", vaddr, vaddr+chunk);
#endif
				if(execi->clearmem(execi, vaddr, chunk) != OK) {
					if(execi->clearproc) execi->clearproc(execi);
					return ENOMEM;
				}
			}
	
			if((chunk = vmemend - vfileend) > 0) {
#if ELF_DEBUG
				printf("libexec: end clearing 0x%lx-0x%lx\n", vfileend, vfileend+chunk);
#endif
				if(execi->clearmem(execi, vfileend, chunk) != OK) {
					if(execi->clearproc) execi->clearproc(execi);
					return ENOMEM;
				}
			}

			/* The memory had to be writable to be filled in; a
			 * segment that is not PF_W gets its protection now
			 * (W^X: no writable code, no writable rodata).  The
			 * mapped case above has it from the start. */
			if(!(mmap_prot & PROT_WRITE) && execi->protectmem &&
			    execi->protectmem(execi, vaddr, seg_membytes,
			    mmap_prot) != OK) {
				printf("libexec: protecting 0x%lx-0x%lx failed\n",
				    (unsigned long)vaddr,
				    (unsigned long)(vaddr + seg_membytes));
				if(execi->clearproc) execi->clearproc(execi);
				return ENOMEM;
			}
		}
	}

	/* Make it a stack */
	if(execi->allocmem_ondemand(execi, stacklow, execi->stack_size,
	    PROT_READ | PROT_WRITE) != OK) {
		if(execi->clearproc) execi->clearproc(execi);
		return ENOMEM;
	}

#if ELF_DEBUG
	printf("libexec: stack mmapped 0x%lx-0x%lx\n", stacklow, stacklow+execi->stack_size);
#endif

	/* record entry point and lowest load vaddr for caller */
	execi->pc = saved_entry + execi->load_offset;
	execi->load_base = startv;
	execi->phdr = 0;
	for (i = 0; i < hdr->e_phnum; i++) {
		if (phdr[i].p_type == PT_PHDR) {
			execi->phdr = phdr[i].p_vaddr + execi->load_offset;
			break;
		}
	}
	if (execi->phdr == 0) {
		size_t phsz = (size_t)hdr->e_phnum * sizeof(Elf_Phdr);
		for (i = 0; i < hdr->e_phnum; i++) {
			if (phdr[i].p_type == PT_LOAD &&
			    phdr[i].p_offset == 0 &&
			    hdr->e_phoff <= phdr[i].p_filesz &&
			    phsz <= phdr[i].p_filesz - hdr->e_phoff) {
				execi->phdr = phdr[i].p_vaddr +
				    execi->load_offset + hdr->e_phoff;
				break;
			}
		}
	}

	return OK;
}

