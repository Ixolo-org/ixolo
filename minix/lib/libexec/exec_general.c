#define _SYSTEM 1

#include <minix/type.h>
#include <minix/const.h>
#include <sys/param.h>
#include <assert.h>
#include <unistd.h>
#include <errno.h>
#include <libexec.h>
#include <string.h>
#include <assert.h>
#include <minix/ipc.h>
#include <minix/com.h>
#include <minix/callnr.h>
#include <minix/vm.h>
#include <minix/ipc.h>
#include <minix/syslib.h>
#include <sys/exec.h>
#include <sys/mman.h>
#include <machine/elf.h>
#include <machine/vmparam.h>

int libexec_alloc_mmap_prealloc_junk(struct exec_info *execi, vir_bytes vaddr,
	size_t len, int protflags)
{
	int prot = PROT_READ | PROT_WRITE |
	    ((protflags & PROT_EXEC) ? PROT_EXEC : 0);

	if(minix_mmap_for(execi->proc_e, (void *) vaddr, len, prot,
		MAP_ANON|MAP_PREALLOC|MAP_UNINITIALIZED|MAP_FIXED, -1, 0) == MAP_FAILED) {
		return ENOMEM;
	}

	return OK;
}

int libexec_alloc_mmap_prealloc_cleared(struct exec_info *execi, vir_bytes vaddr,
	size_t len, int protflags)
{
	int prot = PROT_READ | PROT_WRITE |
	    ((protflags & PROT_EXEC) ? PROT_EXEC : 0);

	if(minix_mmap_for(execi->proc_e, (void *) vaddr, len, prot,
		MAP_ANON|MAP_PREALLOC|MAP_FIXED, -1, 0) == MAP_FAILED) {
		return ENOMEM;
	}

	return OK;
}

/* A preallocated segment is mapped writable so that it can be filled; once
 * it is, give it the protection its program header asks for (W^X: text and
 * read-only data lose write access, as they have when mapped from a file). */
int libexec_protect_vm(struct exec_info *execi, vir_bytes vaddr, size_t len,
	int protflags)
{
	return minix_mprotect_for(execi->proc_e, (void *) vaddr, len,
	    protflags & (PROT_READ | PROT_WRITE | PROT_EXEC));
}

/* Demand-zero memory: the bss past a segment's file data, and the stack.
 * No code runs there, so it is always mapped without execute permission
 * (NX), even when it extends an executable segment; protflags is taken only
 * so all allocators share the libexec_allocfunc_t signature. */
int libexec_alloc_mmap_ondemand(struct exec_info *execi, vir_bytes vaddr,
	size_t len, int protflags)
{
	(void)protflags;

	if(minix_mmap_for(execi->proc_e, (void *) vaddr, len,
		PROT_READ|PROT_WRITE,
		MAP_ANON|MAP_FIXED, -1, 0) == MAP_FAILED) {
		return ENOMEM;
	}

	return OK;
}

int libexec_clearproc_vm_procctl(struct exec_info *execi)
{
	return vm_procctl_clear_stack(execi->proc_e, execi->stack_high);
}

int libexec_clear_sys_memset(struct exec_info *execi, vir_bytes vaddr, size_t len)
{
	return sys_memset(execi->proc_e, 0, vaddr, len);
}

int libexec_copy_memcpy(struct exec_info *execi,
	off_t off, vir_bytes vaddr, size_t len)
{
	assert(off + len <= execi->hdr_len);
	memcpy((char *) vaddr, (char *) execi->hdr + off, len);
	return OK;
}

int libexec_clear_memset(struct exec_info *execi, vir_bytes vaddr, size_t len)
{
	memset((char *) vaddr, 0, len);
	return OK;
}

int libexec_pm_newexec(endpoint_t proc_e, struct exec_info *e)
{
  int r;
  message m;

  memset(&m, 0, sizeof(m));
  m.m_type = PM_EXEC_NEW;
  m.m_lexec_pm_exec_new.endpt = proc_e;
  m.m_lexec_pm_exec_new.ptr = (vir_bytes)e;
  if ((r = ipc_sendrec(PM_PROC_NR, &m)) != OK) return(r);

  e->allow_setuid = !!m.m_pm_lexec_exec_new.suid;

  return(m.m_type);
}

int libexec_fill_auxv(const struct exec_info *execi, char *frame,
	size_t frame_len, vir_bytes vsp)
{
	const Elf_Ehdr *ehdr = (const Elf_Ehdr *)execi->hdr;
	const struct ps_strings *psp;
	AuxInfo *aux;
	vir_bytes vap;

	if (execi->hdr_len < sizeof(*ehdr) ||
	    frame_len < sizeof(*psp) + sizeof(AuxInfo) * PMEF_AUXVECTORS)
		return ENOEXEC;

	psp = (const struct ps_strings *)(frame + frame_len - sizeof(*psp));
	if (psp->ps_nenvstr < 0)
		return ENOEXEC;
	vap = (vir_bytes)psp->ps_envstr +
	    ((vir_bytes)(unsigned int)psp->ps_nenvstr + 1) * sizeof(char *);
	if (vap < (vir_bytes)psp->ps_envstr || vap < vsp ||
	    vap - vsp > frame_len - sizeof(*psp) -
	    sizeof(AuxInfo) * PMEF_AUXVECTORS)
		return ENOEXEC;

	aux = (AuxInfo *)(frame + (vap - vsp));
	__CTASSERT(PMEF_AUXVECTORS >= 7);
	aux[0].a_type = AT_BASE;   aux[0].a_v = 0;
	aux[1].a_type = AT_ENTRY;  aux[1].a_v = execi->pc;
	aux[2].a_type = AT_PHDR;   aux[2].a_v = execi->phdr;
	aux[3].a_type = AT_PHENT;  aux[3].a_v = ehdr->e_phentsize;
	aux[4].a_type = AT_PHNUM;  aux[4].a_v = ehdr->e_phnum;
	aux[5].a_type = AT_PAGESZ; aux[5].a_v = PAGE_SIZE;
	aux[6].a_type = AT_NULL;   aux[6].a_v = 0;

	return OK;
}
